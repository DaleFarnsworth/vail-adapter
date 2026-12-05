#!/usr/bin/env python3
"""Update an RP2040-Zero or RP2350-Zero Vail adapter over its USB serial port.

    python3 tools/serial_update/serial_update.py z40.uf2
    python3 tools/serial_update/serial_update.py --port /dev/ttyACM0 z35.uf2

The adapter must be running firmware with the serial updater
(serial_update.cpp). Older firmware doesn't answer; update it once through
the bootloader's drive instead. Needs pyserial (pip install pyserial).
"""

import argparse
import struct
import sys
import time
import zlib

import serial
from serial.tools import list_ports

# The Raspberry Pi vendor ID, and the arduino-pico core's product IDs for
# the Waveshare RP2040 Zero and RP2350 Zero
ADAPTER_VID = 0x2E8A
ADAPTER_PIDS = (0x0003, 0x10B0)
FAMILIES = {0xe48bff56: "RP2040", 0xe48bff59: "RP2350"}
FAMILY_ABSOLUTE = 0xe48bff57
XIP_BASE = 0x10000000


def uf2_image(data):
    """The flash image a UF2 holds, from the start of flash, and its family."""
    if not data or len(data) % 512:
        sys.exit("not a UF2 file (its size isn't a multiple of 512 bytes)")
    blocks, family = {}, None
    for off in range(0, len(data), 512):
        m0, m1, flags, addr, size, _, _, fam = struct.unpack_from("<8I", data, off)
        if m0 != 0x0a324655 or m1 != 0x9e5d5157 or \
                struct.unpack_from("<I", data, off + 508)[0] != 0x0ab16f30:
            sys.exit(f"not a UF2 file (bad magic in block {off // 512})")
        if flags & 0x1:
            continue                  # not for main flash
        f = fam if flags & 0x2000 else None
        if f == FAMILY_ABSOLUTE:
            continue                  # the RP2350-E10 workaround block
        if family is None:
            family = f
        elif f != family:
            sys.exit("the UF2 mixes images for different chips")
        blocks[addr] = data[off + 32:off + 32 + size]
    if not blocks or min(blocks) != XIP_BASE:
        sys.exit("the UF2 doesn't start at the beginning of flash")
    end = max(a + len(b) for a, b in blocks.items())
    img = bytearray(b"\xff" * (end - XIP_BASE))
    for a, b in blocks.items():
        img[a - XIP_BASE:a - XIP_BASE + len(b)] = b
    return bytes(img), family


class Adapter:
    def __init__(self, port, verbose):
        # Any speed but 1200: that one restarts the adapter in its bootloader
        self.s = serial.Serial(port, 115200, timeout=0.1)
        self.buf = b""
        self.verbose = verbose

    def send(self, data):
        self.s.write(data)
        self.s.flush()

    def reply(self, timeout):
        """The next reply line (starting with @), skipping debug output."""
        end = time.monotonic() + timeout
        while True:
            while b"\n" in self.buf:
                line, self.buf = self.buf.split(b"\n", 1)
                text = line.decode("utf-8", "replace").strip()
                if text.startswith("@"):
                    return text
                if text and self.verbose:
                    print("  adapter:", text)
            if time.monotonic() > end:
                return None
            self.buf += self.s.read(256)


def find_port():
    ports = [p.device for p in list_ports.comports()
             if p.vid == ADAPTER_VID and p.pid in ADAPTER_PIDS]
    if not ports:
        sys.exit("no adapter found: plug it in, or give --port")
    if len(ports) > 1:
        sys.exit("more than one adapter: choose one with --port (" + ", ".join(ports) + ")")
    return ports[0]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("uf2")
    ap.add_argument("--port", help="the adapter's serial port (found by its USB ID if not given)")
    ap.add_argument("-v", "--verbose", action="store_true", help="show the adapter's debug output")
    a = ap.parse_args()

    img, family = uf2_image(open(a.uf2, "rb").read())
    name = FAMILIES.get(family, f"family {family:08x}" if family else "unknown chip")
    print(f"{a.uf2}: for the {name}, {len(img)} bytes")

    k = Adapter(a.port or find_port(), a.verbose)
    k.s.reset_input_buffer()
    k.send(b"\nVAIL-INFO\n")
    r = k.reply(2)
    while r is not None and not r.startswith("@INFO"):
        r = k.reply(2)
    if r is None:
        sys.exit("the adapter didn't answer: its firmware may be too old to update "
                 "this way. Update it once through the bootloader's drive.")
    _, kfam, kmax, kblock = r.split()
    kfam, kmax, kblock = int(kfam, 16), int(kmax), int(kblock)
    if kfam != family:
        sys.exit(f"the adapter is an {FAMILIES.get(kfam, hex(kfam))}, and this firmware "
                 f"is for the {name}")
    if len(img) > kmax:
        sys.exit(f"the image is {len(img)} bytes, more than the adapter's {kmax}")

    k.send(f"VAIL-UPDATE {len(img)} {zlib.crc32(img):08x} {family:08x}\n".encode())
    r = k.reply(3)
    if r != "@READY":
        sys.exit(f"the adapter refused the update: {r or 'no answer'}")
    for off in range(0, len(img), kblock):
        k.send(img[off:off + kblock])
        r = k.reply(5)
        sent = min(off + kblock, len(img))
        if r != f"@ACK {sent}":
            sys.exit(f"\nthe update stopped: {r or 'no answer'}")
        print(f"\r  sent {sent} of {len(img)} bytes", end="", flush=True)
    print()
    r = k.reply(5)
    if r != "@DONE":
        sys.exit(f"the update stopped: {r or 'no answer'}")
    print("Checked and installing. The adapter restarts with the new firmware in a few seconds.")


if __name__ == "__main__":
    main()
