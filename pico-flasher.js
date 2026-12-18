// Updates an RP2040-Zero or RP2350-Zero Vail adapter over its USB serial
// port (the firmware's serial_update.cpp), and reads UF2 files for those
// chips. Loaded as a plain script: everything is on window.PicoFlasher.
//
// No libraries; runs in Chromium-based browsers (Chrome, Edge, Opera) over
// HTTPS or from localhost.

(function () {
  'use strict';

  const FAMILY_NAMES = {
    0xe48bff56: 'RP2040',
    0xe48bff57: 'absolute',
    0xe48bff58: 'data',
    0xe48bff59: 'RP2350',
    0xe48bff5a: 'RP2350 RISC-V',
    0xe48bff5b: 'RP2350 Arm non-secure',
  };
  const FAMILY_ABSOLUTE = 0xe48bff57;

  const XIP_BASE = 0x10000000;
  const FLASH_MAX = 16 * 1024 * 1024;
  const SECTOR = 4096;
  const PAGE = 256;

  const UF2_MAGIC0 = 0x0a324655, UF2_MAGIC1 = 0x9e5d5157, UF2_MAGIC_END = 0x0ab16f30;
  const UF2_NOT_MAIN_FLASH = 0x1, UF2_FAMILY_PRESENT = 0x2000;

  // Checks a UF2 and returns { family, sectors: Map(address ->
  // Uint8Array(4096)), bytes, start, end }: which chip it's for and what it
  // puts in flash. Blocks of the absolute family are left out: RP2350 UF2s
  // carry one at 0x10ffff00 that works around a boot ROM erratum
  // (RP2350-E10) and isn't part of the program.
  function parseUF2(buf) {
    const u8 = new Uint8Array(buf);
    if (u8.length === 0 || u8.length % 512) throw new Error("not a UF2 file (its size isn't a multiple of 512 bytes)");
    const dv = new DataView(u8.buffer, u8.byteOffset, u8.byteLength);
    const sectors = new Map();
    let family = null, bytes = 0, start = Infinity, end = 0;
    for (let off = 0; off < u8.length; off += 512) {
      const w = (i) => dv.getUint32(off + i, true);
      if (w(0) !== UF2_MAGIC0 || w(4) !== UF2_MAGIC1 || w(508) !== UF2_MAGIC_END)
        throw new Error(`not a UF2 file (bad magic in block ${off / 512})`);
      const flags = w(8), addr = w(12), size = w(16), fam = w(28);
      if (flags & UF2_NOT_MAIN_FLASH) continue;
      const f = (flags & UF2_FAMILY_PRESENT) ? fam : null;
      if (f === FAMILY_ABSOLUTE) continue;
      if (family === null) family = f;
      else if (f !== family) throw new Error('the UF2 mixes images for different chips');
      if (size > 476 || addr % PAGE || addr < XIP_BASE || addr + size > XIP_BASE + FLASH_MAX)
        throw new Error(`block ${off / 512} isn't a flash page (address 0x${addr.toString(16)}, ${size} bytes)`);
      const sa = addr - (addr % SECTOR);
      let s = sectors.get(sa);
      if (!s) { s = new Uint8Array(SECTOR).fill(0xff); sectors.set(sa, s); }
      s.set(u8.subarray(off + 32, off + 32 + size), addr - sa);
      bytes += size; start = Math.min(start, addr); end = Math.max(end, addr + size);
    }
    if (!sectors.size) throw new Error('the UF2 has no data for flash');
    return { family, sectors: new Map([...sectors].sort((a, b) => a[0] - b[0])), bytes, start, end };
  }

  function familyName(f) {
    return f === null ? 'unknown chip' : (FAMILY_NAMES[f] || `family 0x${f.toString(16)}`);
  }

  // The flash image a parsed UF2 holds, from the start of flash
  function uf2FlashImage(uf2) {
    if (uf2.start !== XIP_BASE) throw new Error("the UF2 doesn't start at the beginning of flash");
    const img = new Uint8Array(uf2.end - XIP_BASE).fill(0xff);
    for (const [addr, data] of uf2.sectors) {
      const n = Math.min(data.length, img.length - (addr - XIP_BASE));
      img.set(data.subarray(0, n), addr - XIP_BASE);
    }
    return img;
  }

  // CRC-32 as zlib computes it
  function crc32(data) {
    let crc = 0xffffffff;
    for (let i = 0; i < data.length; i++) {
      crc ^= data[i];
      for (let k = 0; k < 8; k++) crc = (crc >>> 1) ^ (0xedb88320 & -(crc & 1));
    }
    return (crc ^ 0xffffffff) >>> 0;
  }

  // Thrown when the adapter doesn't answer: its firmware has no serial
  // updater
  class NoUpdaterError extends Error {}

  const hex8 = (n) => (n >>> 0).toString(16).padStart(8, '0');

  // Sends the image to a running adapter, which checks it, installs it and
  // restarts. onProgress(sent, total) follows the transfer. Opens the port
  // at 115200: 1200 would restart the adapter in its bootloader instead.
  async function serialUpdate(port, image, family, onProgress = () => {}) {
    try { await port.close(); } catch (_) { /* wasn't open */ }
    await port.open({ baudRate: 115200 });
    const writer = port.writable.getWriter();
    const reader = port.readable.getReader();
    const dec = new TextDecoder();
    let text = '', pending = null;

    // The next reply line, which starts with @; the debug output is skipped
    async function reply(ms) {
      const end = Date.now() + ms;
      for (;;) {
        let i;
        while ((i = text.indexOf('\n')) >= 0) {
          const line = text.slice(0, i).trim();
          text = text.slice(i + 1);
          if (line.startsWith('@')) return line;
        }
        const left = end - Date.now();
        if (left <= 0) return null;
        if (!pending) pending = reader.read();
        const r = await Promise.race([pending, new Promise((res) => setTimeout(() => res(null), left))]);
        if (r === null) return null;
        pending = null;
        if (r.done) return null;
        text += dec.decode(r.value, { stream: true });
      }
    }
    const send = (s) => writer.write(typeof s === 'string' ? new TextEncoder().encode(s) : s);

    try {
      await send('\nVAIL-INFO\n');
      let r;
      do r = await reply(2000); while (r !== null && !r.startsWith('@INFO'));
      if (r === null) throw new NoUpdaterError("the adapter didn't answer");
      const [, kfam, kmax, kblock] = r.split(/\s+/);
      if (parseInt(kfam, 16) !== family)
        throw new Error(`the adapter is an ${familyName(parseInt(kfam, 16))}, and this firmware is for the ${familyName(family)}`);
      if (image.length > Number(kmax))
        throw new Error(`the firmware is ${image.length} bytes, more than the adapter's ${kmax}`);
      const block = Number(kblock);

      await send(`VAIL-UPDATE ${image.length} ${hex8(crc32(image))} ${hex8(family)}\n`);
      r = await reply(3000);
      if (r !== '@READY') throw new Error('the adapter refused it: ' + (r || 'no answer'));
      for (let off = 0; off < image.length; off += block) {
        const sent = Math.min(off + block, image.length);
        await send(image.subarray(off, sent));
        r = await reply(5000);
        if (r !== `@ACK ${sent}`) throw new Error('the update stopped: ' + (r || 'no answer'));
        onProgress(sent, image.length);
      }
      r = await reply(5000);
      if (r !== '@DONE') throw new Error('the update stopped: ' + (r || 'no answer'));
    } finally {
      // After @DONE the adapter restarts and the port goes away
      try { await reader.cancel(); } catch (_) {}
      reader.releaseLock();
      writer.releaseLock();
      try { await port.close(); } catch (_) {}
    }
  }

  window.PicoFlasher = { parseUF2, familyName, uf2FlashImage, crc32, serialUpdate, NoUpdaterError };
})();
