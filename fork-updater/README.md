# The Vail updater on a fork

`.github/workflows/fork-updater.yml` publishes `online-updater/`, the
standard Vail updater, to this fork's GitHub Pages, with one addition:
the fork's newest pre-release is offered as the test release. That's how
firmware that isn't in a Vail-CW release yet, such as the Vail Audio
Adapter's, can be installed from the page before it is.

The stable releases still come from Vail-CW, as on
update.vailadapter.com. The test release's firmware is copied onto the
site by `make_site.py`, along with `fork-release.json` describing it,
because GitHub's release downloads can't be read by a web page and
Vail-CW's proxy serves only Vail-CW's releases. Without
`fork-release.json`, as on Vail-CW's own site, the page is unchanged.

## Setting up the fork (once)

1. Push the `updater` branch, so the workflow runs and creates the
   `gh-pages` branch. Or run "Deploy the Vail updater to this fork's
   Pages" from the Actions tab, on the `updater` branch.
2. In the repository's Settings → Pages, set Source to "Deploy from a
   branch", branch `gh-pages`, folder `/ (root)`.

The page is then at `https://<owner>.github.io/vail-adapter/`.

## Releasing firmware

Publish a pre-release whose tag starts with the version, such as
`v5.2.0-audio-beta.5`. Once `build_uf2.yml` has attached its firmware,
rebuild the site from the `updater` branch:

```
gh workflow run fork-updater.yml --ref updater
```

On the page, tick "Test builds" to choose it. Deleting the pre-release
takes it off the page the next time the site is rebuilt, and the next
newest pre-release takes its place.

## Trying the page locally

```
python3 fork-updater/make_site.py --out site --local z40=build/z40/vail-adapter.ino.uf2
python3 -m http.server --directory site
```

`--local` makes the test release from the given files: each is
`CODE=FILE`, where `CODE` is the firmware's asset code, such as `z40`,
`z35` or `qb2`. Open http://localhost:8000 in Chrome, Edge or Opera.
