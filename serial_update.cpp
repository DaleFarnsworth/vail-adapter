// Firmware updates over the USB serial port. See serial_update.h.

#include "serial_update.h"

#ifdef HAS_SERIAL_UPDATE

#include <hardware/flash.h>
#include <hardware/structs/psm.h>
#include <hardware/structs/watchdog.h>
#include <hardware/sync.h>
#include "dac_sidetone.h"

void dacSettingsFlush();   // settings_eeprom.cpp

// The UF2 family this build runs on
#if defined(PICO_RP2040)
#define OWN_FAMILY 0xe48bff56u
#else
#define OWN_FAMILY 0xe48bff59u   // RP2350, Arm secure
#endif

// Flash: the running image from the start, the new one staged in the upper
// half of what's below the filesystem and the emulated EEPROM, which the
// linker script places at the end of flash
extern uint8_t _FS_start;
extern char __flash_binary_end;
#define FREE_FLASH        ((uint32_t)(uintptr_t)&_FS_start - XIP_BASE)
#define STAGE_OFFSET      ((FREE_FLASH / 2) & ~(FLASH_SECTOR_SIZE - 1))
#define MAX_IMAGE         STAGE_OFFSET
#define BLOCK             FLASH_SECTOR_SIZE
#define STALL_MS          5000

enum { IDLE, RECEIVING, WRITING, RESTARTING };

static int state = IDLE;
static uint32_t imageLen, imageCrc, received, fill;
static unsigned long deadline;
static uint8_t block[BLOCK] __attribute__((aligned(4)));
static char line[96];
static size_t lineLen;
static bool held;             // the audio output, for the flash writes

static void reply(const char *fmt, ...) {
  char buf[96];
  buf[0] = '\n';      // the debug output may have stopped mid-line
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf + 1, sizeof(buf) - 2, fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if (n > (int)sizeof(buf) - 3) n = sizeof(buf) - 3;
  buf[1 + n] = '\n';
  Serial.write((const uint8_t *)buf, n + 2);
  Serial.flush();
}

static void holdAudio() {
#ifdef HAS_DAC_SIDETONE
  if (!held) dacSidetoneHold();
#endif
  held = true;
}

static void releaseAudio() {
#ifdef HAS_DAC_SIDETONE
  if (held) dacSidetoneRelease();
#endif
  held = false;
}

static void stop(const char *why) {
  if (why) {
    reply("@ERR %s", why);
    Serial.print("Update: stopped: ");
    Serial.println(why);
  }
  releaseAudio();
  state = IDLE;
  received = 0;
  fill = 0;
}

// CRC-32 as zlib computes it
static uint32_t crc32Update(uint32_t crc, const uint8_t *p, size_t n) {
  crc = ~crc;
  while (n--) {
    crc ^= *p++;
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xedb88320u & -(crc & 1));
  }
  return ~crc;
}

// Something the boot ROM will start: on an RP2040, a second-stage loader
// whose checksum is right; on an RP2350, an image definition block early on
static bool bootable(const uint8_t *img, uint32_t len) {
#if defined(PICO_RP2040)
  if (len < 256) return false;
  uint32_t crc = 0xffffffffu;   // MSB first, no final inversion
  for (int i = 0; i < 252; i++) {
    crc ^= (uint32_t)img[i] << 24;
    for (int k = 0; k < 8; k++) crc = (crc << 1) ^ (0x04c11db7u & -(crc >> 31));
  }
  uint32_t want;
  memcpy(&want, img + 252, 4);
  return crc == want;
#else
  for (uint32_t i = 0; i + 4 <= len && i < 4096; i += 4) {
    uint32_t w;
    memcpy(&w, img + i, 4);
    if (w == 0xffffded3u) return true;   // PICOBIN_BLOCK_MARKER_START
  }
  return false;
#endif
}

static void start(const char *args) {
  char *end;
  uint32_t len = strtoul(args, &end, 10);
  uint32_t crc = strtoul(end, &end, 16);
  uint32_t family = strtoul(end, &end, 16);
  if ((uint32_t)(uintptr_t)&__flash_binary_end - XIP_BASE > STAGE_OFFSET) {
    reply("@ERR this firmware is too big to update itself");
    return;
  }
  if (family != OWN_FAMILY) {
    reply("@ERR the image is for family %08lx, not %08lx", (unsigned long)family,
          (unsigned long)OWN_FAMILY);
    return;
  }
  if (len < 256 || len > MAX_IMAGE) {
    reply("@ERR the image is %lu bytes, not 256 to %lu", (unsigned long)len,
          (unsigned long)MAX_IMAGE);
    return;
  }
  imageLen = len;
  imageCrc = crc;
  received = 0;
  fill = 0;
  state = RECEIVING;
  deadline = millis() + STALL_MS;
  Serial.print("Update: receiving ");
  Serial.print(len);
  Serial.println(" bytes");
  reply("@READY");
}

static void command(const char *s) {
  if (strcmp(s, "VAIL-INFO") == 0) {
    reply("@INFO %08lx %lu %u", (unsigned long)OWN_FAMILY, (unsigned long)MAX_IMAGE, BLOCK);
  } else if (strncmp(s, "VAIL-UPDATE ", 12) == 0) {
    start(s + 12);
  }
  // Anything else, such as a modem manager's probing, is ignored
}

// The second core runs from flash, so it's parked in RAM for the write,
// as the core's EEPROM library does
static void writeBlock(uint32_t offs) {
  rp2040.idleOtherCore();
  uint32_t irq = save_and_disable_interrupts();
  flash_range_erase(STAGE_OFFSET + offs, BLOCK);
  flash_range_program(STAGE_OFFSET + offs, block, BLOCK);
  restore_interrupts(irq);
  rp2040.resumeOtherCore();
}

// Copies the staged image over the running one and restarts. Runs from RAM
// with interrupts off and the second core parked, and calls nothing in
// flash: the code it would call is being replaced. If the power goes
// meanwhile, the BOOT button still starts the boot ROM's own bootloader.
static void __no_inline_not_in_flash_func(install)(uint32_t len) {
  static uint32_t page[FLASH_PAGE_SIZE / 4];
  hw_clear_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS);
  for (uint32_t offs = 0; offs < len; offs += FLASH_SECTOR_SIZE) {
    flash_range_erase(offs, FLASH_SECTOR_SIZE);
    for (uint32_t p = offs; p < offs + FLASH_SECTOR_SIZE && p < len; p += FLASH_PAGE_SIZE) {
      const volatile uint32_t *src = (const volatile uint32_t *)(XIP_BASE + STAGE_OFFSET + p);
      volatile uint32_t *dst = page;
      for (uint32_t i = 0; i < FLASH_PAGE_SIZE / 4; i++) dst[i] = src[i];
      flash_range_program(p, (const uint8_t *)page, FLASH_PAGE_SIZE);
    }
  }
  // A plain restart: no reboot request for the boot ROM, and nothing for
  // the hang trace to report
  watchdog_hw->scratch[4] = 0;
  psm_hw->wdsel = PSM_WDSEL_BITS & ~(PSM_WDSEL_ROSC_BITS | PSM_WDSEL_XOSC_BITS);
  watchdog_hw->ctrl = WATCHDOG_CTRL_TRIGGER_BITS;
  while (true) {
  }
}

void serialUpdateTask() {
  switch (state) {
  case IDLE:
    while (Serial.available()) {
      int c = Serial.read();
      if (c == '\n' || c == '\r') {
        line[lineLen] = 0;
        if (lineLen) command(line);
        lineLen = 0;
        if (state != IDLE) return;   // the image follows
      } else if (lineLen < sizeof(line) - 1) {
        line[lineLen++] = (char)c;
      }
    }
    break;

  case RECEIVING: {
    uint32_t want = imageLen - received;
    if (want > BLOCK - fill) want = BLOCK - fill;
    int avail = Serial.available();
    uint32_t n = 0;
    if (avail > 0) {
      if ((uint32_t)avail < want) want = avail;
      n = Serial.readBytes((char *)block + fill, want);
    }
    if (n) {
      fill += n;
      deadline = millis() + STALL_MS;
    } else if ((long)(millis() - deadline) >= 0) {
      stop("the transfer stalled");
      break;
    }
    if (fill == BLOCK || received + fill == imageLen) {
      memset(block + fill, 0xff, BLOCK - fill);
      state = WRITING;
    }
    break;
  }

  case WRITING: {
    if (received == 0 && !bootable(block, fill)) {
      stop("the image isn't one the boot ROM would start");
      break;
    }
    // The writes stop the second core, and the tone generator with it
    holdAudio();
    uint32_t offs = received;
    writeBlock(offs);
    if (memcmp((const void *)(XIP_BASE + STAGE_OFFSET + offs), block, BLOCK) != 0) {
      stop("writing the flash failed");
      break;
    }
    received += fill;
    fill = 0;
    deadline = millis() + STALL_MS;
    if (received < imageLen) {
      state = RECEIVING;
      reply("@ACK %lu", (unsigned long)received);
      break;
    }
    uint32_t crc = crc32Update(0, (const uint8_t *)(XIP_BASE + STAGE_OFFSET), imageLen);
    if (crc != imageCrc) {
      stop("the image's CRC doesn't match");
      break;
    }
    Serial.print("Update: ");
    Serial.print(imageLen);
    Serial.println(" bytes staged and checked, installing");
    reply("@ACK %lu", (unsigned long)received);
    reply("@DONE");
    state = RESTARTING;
    deadline = millis() + 200;   // for the reply to go out
    break;
  }

  case RESTARTING:
    if ((long)(millis() - deadline) >= 0) {
#ifdef HAS_DAC_SIDETONE
      dacSettingsFlush();      // a sidetone change from the last second
      dacSidetoneShutdown();   // so it doesn't play noise while the chip restarts
#endif
      rp2040.idleOtherCore();
      save_and_disable_interrupts();
      install(imageLen);
    }
    break;
  }
}

#endif
