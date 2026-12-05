#!/usr/bin/env python3
"""Builds the Vail Audio Adapter updater site.

Copies the page into OUT, downloads the RP2040-Zero and RP2350-Zero UF2s
(z40_*.uf2 and z35_*.uf2) from every release of REPO that has them, and
writes manifest.json listing them, newest first. The page reads the files
from the site itself: GitHub's release downloads don't allow a web page to
read them.

  make_site.py --repo OWNER/NAME --out site
  make_site.py --out site --local rp2350zero=build/vail-adapter.ino.uf2

--local adds a "local" release made of the given files instead of
downloading anything, for trying the page on localhost. GH_TOKEN, if set,
is used for the GitHub API.
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import sys
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
PAGE_FILES = [
    os.path.join(HERE, 'index.html'),
    os.path.join(HERE, 'audio-updater.js'),
    os.path.join(HERE, '..', 'online-updater', 'pico-flasher.js'),
    os.path.join(HERE, '..', 'online-updater', 'favicon.svg'),
]
ASSET_BOARDS = {'z40': 'rp2040zero', 'z35': 'rp2350zero'}
ASSET_RE = re.compile(r'^(z40|z35)_[0-9A-Za-z]+\.uf2$')


def get(url, accept='application/vnd.github+json'):
    req = urllib.request.Request(url, headers={
        'Accept': accept,
        'User-Agent': 'vail-audio-updater-site',
    })
    token = os.environ.get('GH_TOKEN')
    if token and url.startswith('https://api.github.com/'):
        req.add_header('Authorization', 'Bearer ' + token)
    with urllib.request.urlopen(req, timeout=60) as resp:
        return resp.read()


def releases(repo):
    out, page = [], 1
    while True:
        batch = json.loads(get(f'https://api.github.com/repos/{repo}/releases?per_page=100&page={page}'))
        out += [r for r in batch if not r.get('draft')]
        if len(batch) < 100:
            return out
        page += 1


def add_file(out, rel_dir, name, data):
    os.makedirs(os.path.join(out, rel_dir), exist_ok=True)
    path = f'{rel_dir}/{name}'
    with open(os.path.join(out, path), 'wb') as f:
        f.write(data)
    return {'path': path, 'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()}


def safe_dir(tag):
    return 'firmware/' + re.sub(r'[^0-9A-Za-z._-]', '_', tag)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--out', required=True)
    ap.add_argument('--repo')
    ap.add_argument('--local', action='append', default=[], metavar='BOARD=UF2')
    args = ap.parse_args()
    if not args.repo and not args.local:
        ap.error('give --repo, --local, or both')

    if os.path.exists(args.out):
        shutil.rmtree(args.out)
    os.makedirs(args.out)
    for f in PAGE_FILES:
        shutil.copy(f, args.out)
    # Serve the files as they are, without Jekyll
    open(os.path.join(args.out, '.nojekyll'), 'w').close()

    manifest = {'repo': args.repo, 'releases': []}

    if args.local:
        files = {}
        for spec in args.local:
            board, _, path = spec.partition('=')
            if board not in ASSET_BOARDS.values():
                sys.exit(f'unknown board {board!r}: use rp2040zero or rp2350zero')
            with open(path, 'rb') as f:
                files[board] = add_file(args.out, 'firmware/local', f'{board}.uf2', f.read())
        manifest['releases'].append({
            'tag': 'local', 'name': 'Local build', 'prerelease': True,
            'published': None, 'url': None, 'files': files,
        })

    if args.repo:
        for r in releases(args.repo):
            files = {}
            for a in r.get('assets', []):
                m = ASSET_RE.match(a['name'])
                if not m:
                    continue
                print(f"{r['tag_name']}: {a['name']}")
                data = get(a['url'], accept='application/octet-stream')
                if len(data) != a['size']:
                    sys.exit(f"{a['name']}: got {len(data)} bytes, expected {a['size']}")
                files[ASSET_BOARDS[m.group(1)]] = add_file(args.out, safe_dir(r['tag_name']), a['name'], data)
            if files:
                manifest['releases'].append({
                    'tag': r['tag_name'],
                    'name': r.get('name') or r['tag_name'],
                    'prerelease': r.get('prerelease', False),
                    'published': r.get('published_at'),
                    'url': r.get('html_url'),
                    'files': files,
                })

    with open(os.path.join(args.out, 'manifest.json'), 'w') as f:
        json.dump(manifest, f, indent=2)
        f.write('\n')
    print(f"{len(manifest['releases'])} release(s) with Vail Audio Adapter firmware")


if __name__ == '__main__':
    main()
