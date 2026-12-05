// Updates a Vail Audio Adapter (RP2040-Zero or RP2350-Zero) with firmware
// from this site. manifest.json, written by make_site.py, lists the
// releases and their UF2 files, which sit on this same site: GitHub's
// release downloads can't be read from a web page.

(function () {
  'use strict';

  const P = window.PicoFlasher;

  // The arduino-pico core's USB IDs for the two boards, and the UF2 family
  // each one's firmware must have
  const RPI_VID = 0x2E8A;
  const BOARDS = {
    rp2040zero: { name: 'RP2040-Zero', pid: 0x0003, family: 0xe48bff56, drive: 'RPI-RP2' },
    rp2350zero: { name: 'RP2350-Zero', pid: 0x10B0, family: 0xe48bff59, drive: 'RP2350' },
  };

  const el = (id) => document.getElementById(id);
  const versionSel = el('version');
  const updateBtn = el('update');
  const progress = el('progress');

  let releases = [];
  let busy = false;

  function log(msg, cls) {
    const line = document.createElement('div');
    line.textContent = msg;
    if (cls) line.className = cls;
    el('log').appendChild(line);
    el('log').scrollTop = el('log').scrollHeight;
  }

  function selected() {
    return releases[versionSel.selectedIndex] || null;
  }

  function showRelease() {
    const r = selected();
    el('notes').textContent = '';
    el('downloads').textContent = '';
    if (!r) return;
    const date = r.published ? new Date(r.published).toLocaleDateString() : '';
    const head = document.createElement('div');
    head.append(`${r.name || r.tag}${date ? ', ' + date : ''}${r.prerelease ? ' (pre-release)' : ''}. `);
    if (r.url) {
      const a = document.createElement('a');
      a.href = r.url;
      a.target = '_blank';
      a.rel = 'noopener';
      a.textContent = 'Release notes';
      head.append(a);
    }
    el('notes').append(head);
    for (const [board, f] of Object.entries(r.files)) {
      if (!BOARDS[board]) continue;
      const a = document.createElement('a');
      a.href = f.path;
      a.download = f.path.split('/').pop();
      a.textContent = `${BOARDS[board].name} (${a.download})`;
      el('downloads').append(a);
    }
  }

  async function loadManifest() {
    try {
      const resp = await fetch('manifest.json', { cache: 'no-cache' });
      if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
      const m = await resp.json();
      releases = m.releases || [];
      if (m.repo) {
        el('source').textContent = 'Firmware from the releases of ';
        const a = document.createElement('a');
        a.href = `https://github.com/${m.repo}/releases`;
        a.textContent = m.repo;
        el('source').append(a, '.');
      }
    } catch (err) {
      versionSel.innerHTML = '<option>Unavailable</option>';
      log(`Couldn't load the list of firmware versions (${err.message}). Reload the page to try again.`, 'warn');
      return;
    }
    versionSel.textContent = '';
    if (!releases.length) {
      versionSel.innerHTML = '<option>No releases yet</option>';
      log('No release has Vail Audio Adapter firmware yet.', 'warn');
      return;
    }
    for (const r of releases) {
      const o = document.createElement('option');
      o.textContent = r.tag + (r.prerelease ? ' (pre-release)' : '');
      versionSel.append(o);
    }
    // The newest full release, or the newest pre-release if there are
    // only pre-releases. The list is newest first.
    const stable = releases.findIndex((r) => !r.prerelease);
    versionSel.selectedIndex = stable >= 0 ? stable : 0;
    versionSel.disabled = false;
    updateBtn.disabled = !('serial' in navigator);
    showRelease();
  }

  async function sha256Hex(buf) {
    const d = await crypto.subtle.digest('SHA-256', buf);
    return [...new Uint8Array(d)].map((b) => b.toString(16).padStart(2, '0')).join('');
  }

  // Downloads a board's firmware from the selected release and checks it
  async function getFirmware(r, board) {
    const f = r.files[board];
    if (!f) throw new Error(`${r.tag} has no firmware for the ${BOARDS[board].name}. Pick a different version.`);
    let resp;
    try {
      resp = await fetch(f.path, { cache: 'no-cache' });
    } catch (_) {
      throw new Error('The firmware download failed. Check your connection and try again.');
    }
    if (!resp.ok) throw new Error(`The firmware download failed (HTTP ${resp.status}).`);
    const buf = await resp.arrayBuffer();
    if (f.size && buf.byteLength !== f.size)
      throw new Error(`The firmware download was incomplete (${buf.byteLength} of ${f.size} bytes). Try again.`);
    if (f.sha256 && crypto.subtle && (await sha256Hex(buf)) !== f.sha256)
      throw new Error("The firmware download doesn't match the release's file. Try again.");
    const uf2 = P.parseUF2(buf);
    if (uf2.family !== BOARDS[board].family)
      throw new Error(`The file is for the ${P.familyName(uf2.family)}, not the ${BOARDS[board].name}.`);
    return uf2;
  }

  function boardOf(port) {
    const info = port.getInfo();
    if (info.usbVendorId !== RPI_VID) return null;
    return Object.keys(BOARDS).find((b) => BOARDS[b].pid === info.usbProductId) || null;
  }

  // Open at 1200 baud and close: the adapter restarts into the boot ROM's
  // drive, for firmware that predates the serial updater
  async function touch1200(port) {
    try { await port.close(); } catch (_) { /* wasn't open */ }
    await port.open({ baudRate: 1200 });
    await new Promise((res) => setTimeout(res, 100));
    await port.close();
  }

  async function update() {
    if (busy) return;
    const r = selected();
    if (!r) return;
    let port;
    try {
      port = await navigator.serial.requestPort({ filters: [{ usbVendorId: RPI_VID }] });
    } catch (_) {
      return; // the picker was closed without choosing
    }

    busy = true;
    updateBtn.disabled = versionSel.disabled = true;
    el('log').textContent = '';
    progress.hidden = false;
    progress.value = 0;
    try {
      const board = boardOf(port);
      if (!board) {
        const i = port.getInfo();
        const id = `${(i.usbVendorId || 0).toString(16).padStart(4, '0')}:${(i.usbProductId || 0).toString(16).padStart(4, '0')}`;
        throw new Error(`That port (USB ${id}) isn't a Vail Audio Adapter.`);
      }
      log(`Found a ${BOARDS[board].name}.`);
      log(`Downloading ${r.tag}…`);
      const uf2 = await getFirmware(r, board);
      const image = P.uf2FlashImage(uf2);
      log(`Sending ${image.length} bytes to the adapter…`);
      try {
        await P.serialUpdate(port, image, uf2.family, (sent, total) => { progress.value = sent / total; });
      } catch (err) {
        if (!(err instanceof P.NoUpdaterError)) throw err;
        await touch1200(port);
        throw new Error("The adapter didn't answer: its firmware is older than the USB updater. " +
          `It has been restarted, and a drive named ${BOARDS[board].drive} appears. ` +
          `Download the ${BOARDS[board].name} file below and copy it onto that drive. ` +
          'After that, updates work from this page.');
      }
      progress.value = 1;
      log(`Done. The adapter checked the firmware, installed ${r.tag} and is restarting.`, 'ok');
    } catch (err) {
      log(err.message || String(err), 'warn');
    } finally {
      busy = false;
      updateBtn.disabled = !('serial' in navigator);
      versionSel.disabled = !releases.length;
    }
  }

  el('noSerial').hidden = 'serial' in navigator;
  versionSel.addEventListener('change', showRelease);
  updateBtn.addEventListener('click', update);
  loadManifest();
})();
