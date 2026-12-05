# Vail Audio Adapter updater

A web page that updates only the Vail Audio Adapter (RP2040-Zero and
RP2350-Zero), with firmware from this fork's releases. It's for
using the Vail Audio Adapter before its firmware reaches the Vail-CW
releases that update.vailadapter.com offers.

The page lists every release of this repository that has `z40_*.uf2` or
`z35_*.uf2` files, and shows the newest full release, or the newest
pre-release when there are only pre-releases. It updates the adapter
over its USB serial port in Chrome, Edge or Opera, and offers the files
to copy onto the boot drive in any browser.

GitHub's release downloads can't be read by a web page, so
`make_site.py` copies the firmware onto the site itself, and the page
reads it from there.

## Setting up the fork (once)

1. Push this branch, so `.github/workflows/audio-updater.yml` runs and
   creates the `gh-pages` branch. Or run "Deploy the Vail Audio Adapter
   updater" from the Actions tab.
2. In the repository's Settings → Pages, set Source to "Deploy from a
   branch", branch `gh-pages`, folder `/ (root)`.

The page is then at `https://<owner>.github.io/vail-adapter/`.

## Releasing firmware

Publish a release (a pre-release is fine) whose tag starts with the
version, such as `v5.3.0-audio-beta.1`. `build_uf2.yml` builds the
firmware, attaches it to the release, then runs `audio-updater.yml`,
which rebuilds the site with the new release's files.

Deleting a release takes its files off the page the next time the site
is rebuilt.

## Trying it locally

```
arduino-cli compile --fqbn rp2040:rp2040:waveshare_rp2350_zero:usbstack=tinyusb --output-dir build .
python3 audio-updater/make_site.py --out site --local rp2350zero=build/vail-adapter.ino.uf2
python3 -m http.server 8765 --directory site
```

Then open http://localhost:8765/ in Chrome. `--repo OWNER/vail-adapter`
adds that repository's releases too.
