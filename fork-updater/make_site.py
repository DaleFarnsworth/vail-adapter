#!/usr/bin/env python3
"""Builds a fork's copy of the Vail updater site.

Copies online-updater/ into OUT, then downloads the firmware of REPO's
newest pre-release into the site and describes it in fork-release.json.
The page offers that release as its test release, read from the site
itself, as GitHub's release downloads don't allow a web page to read them.
Its stable releases still come from Vail-CW, through Vail-CW's proxy.

  make_site.py --repo OWNER/NAME --out site
  make_site.py --out site --local z40=build/z40/vail-adapter.ino.uf2

--local makes the test release from the given files instead, for trying
the page on localhost: each is CODE=FILE, CODE being the firmware's asset
code, such as z40 or z35. GH_TOKEN, if set, is used for the GitHub API.
"""

import argparse
import datetime
import json
import os
import re
import shutil
import sys
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
PAGE_DIR = os.path.join(HERE, '..', 'online-updater')
# The custom domain is Vail-CW's: a fork's site has none
SKIP = {'CNAME'}
FIRMWARE_RE = re.compile(r'\.(uf2|hex)$', re.I)


def get(url, accept='application/vnd.github+json'):
    req = urllib.request.Request(url, headers={
        'Accept': accept,
        'User-Agent': 'vail-fork-updater-site',
    })
    token = os.environ.get('GH_TOKEN')
    if token and url.startswith('https://api.github.com/'):
        req.add_header('Authorization', 'Bearer ' + token)
    with urllib.request.urlopen(req, timeout=60) as resp:
        return resp.read()


def newest_prerelease(repo):
    """The newest published pre-release with firmware, or None."""
    batch = json.loads(get(f'https://api.github.com/repos/{repo}/releases?per_page=100'))
    pre = [r for r in batch if r.get('prerelease') and not r.get('draft')
           and any(FIRMWARE_RE.search(a['name']) for a in r.get('assets', []))]
    pre.sort(key=lambda r: r.get('published_at') or '', reverse=True)
    return pre[0] if pre else None


def safe_dir(tag):
    return 'firmware/' + re.sub(r'[^0-9A-Za-z._-]', '_', tag)


def add_file(out, rel_dir, name, data):
    os.makedirs(os.path.join(out, rel_dir), exist_ok=True)
    path = f'{rel_dir}/{name}'
    with open(os.path.join(out, path), 'wb') as f:
        f.write(data)
    return path


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--out', required=True)
    ap.add_argument('--repo')
    ap.add_argument('--local', action='append', default=[], metavar='CODE=FILE')
    args = ap.parse_args()
    if bool(args.repo) == bool(args.local):
        ap.error('give --repo or --local')

    if os.path.exists(args.out):
        shutil.rmtree(args.out)
    shutil.copytree(PAGE_DIR, args.out, ignore=lambda d, names: SKIP & set(names))
    # Serve the files as they are, without Jekyll
    open(os.path.join(args.out, '.nojekyll'), 'w').close()

    if args.local:
        assets = []
        for spec in args.local:
            code, _, path = spec.partition('=')
            if not code or not path:
                sys.exit(f'--local {spec!r}: use CODE=FILE')
            with open(path, 'rb') as f:
                data = f.read()
            name = f'{code}_local{os.path.splitext(path)[1]}'
            assets.append({'name': name, 'size': len(data), 'browser_download_url': '',
                           'local_url': add_file(args.out, 'firmware/local', name, data)})
        release = {
            'tag_name': 'v9.9.9-local', 'name': 'Local build', 'prerelease': True,
            'draft': False, 'body': 'A local build, for testing the page.',
            'published_at': datetime.datetime.now(datetime.timezone.utc).isoformat(),
            'html_url': '', 'assets': assets,
        }
    else:
        r = newest_prerelease(args.repo)
        if not r:
            print(f'{args.repo} has no pre-release with firmware: no test release')
            return
        assets = []
        for a in r['assets']:
            if not FIRMWARE_RE.search(a['name']):
                continue
            print(f"{r['tag_name']}: {a['name']}")
            data = get(a['url'], accept='application/octet-stream')
            if len(data) != a['size']:
                sys.exit(f"{a['name']}: got {len(data)} bytes, expected {a['size']}")
            assets.append({'name': a['name'], 'size': a['size'],
                           'browser_download_url': a['browser_download_url'],
                           'local_url': add_file(args.out, safe_dir(r['tag_name']), a['name'], data)})
        release = {k: r.get(k) for k in
                   ('tag_name', 'name', 'prerelease', 'draft', 'body', 'published_at', 'html_url')}
        release['assets'] = assets

    with open(os.path.join(args.out, 'fork-release.json'), 'w') as f:
        json.dump(release, f, indent=2)
        f.write('\n')
    print(f"test release {release['tag_name']}: {len(release['assets'])} firmware file(s)")


if __name__ == '__main__':
    main()
