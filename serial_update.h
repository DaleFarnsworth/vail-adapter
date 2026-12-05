#pragma once

// Firmware updates over the USB serial port, without the bootloader's
// drive, on RP2040/RP2350 builds with HAS_SERIAL_UPDATE. The host sends
// the new image, which is written to the upper half of flash and checked
// there, then copied over the running one, and the adapter restarts with
// it. The settings (the emulated EEPROM) are left alone.
//
// The protocol is lines of text, and the image as raw bytes. Replies start
// a line with "@", so a host can pick them out from the debug output.
//
//   VAIL-INFO
//     @INFO <family> <max image bytes> <block bytes>
//   VAIL-UPDATE <image bytes> <crc32> <family>
//     @READY, or @ERR <reason>. Then for each block of <block bytes> (the
//     last may be short) the host sends it and waits for @ACK <bytes so
//     far>. After the last one, @DONE when the image is staged and checked,
//     and the adapter restarts with it, or @ERR <reason>.
//
// Numbers are decimal, except the CRC-32 (as zlib computes it) and the UF2
// family ID, which are hex. A transfer that stalls for 5 s is dropped.
// Opening the port at 1200 baud still restarts the adapter in its USB
// bootloader, as the core always does.

#include <Arduino.h>
#include "config.h"

#ifdef HAS_SERIAL_UPDATE

// Call from loop()
void serialUpdateTask();

#endif
