// Watchdog hang and fault trace. See hang_trace.h.

#include "hang_trace.h"

#ifdef HAS_HANG_TRACE

#include <hardware/watchdog.h>

static const char *const stageNames[STAGE_COUNT] = {
  "none",
  "startup",
  "between loop()s (the core's USB and other work)",
  "start of loop()",
  "adapter.Tick",
  "dacSidetoneTask",
  "serialUpdateTask",
  "MIDI",
  "key inputs",
};

// The last run's report, printed when the serial port is opened
static char report[160];
static bool reportPending = false;

static const char *stageName(uint32_t s) {
  return s < STAGE_COUNT ? stageNames[s] : "?";
}

// Hard fault: find the stacked exception frame (MSP or PSP, from bit 2 of
// EXC_RETURN in LR), then record where the fault happened.
extern "C" void __attribute__((naked)) isr_hardfault(void) {
  __asm volatile(
    "movs r0, #4\n"
    "mov r1, lr\n"
    "tst r0, r1\n"
    "beq 1f\n"
    "mrs r0, psp\n"
    "b hangTraceFault\n"
    "1:\n"
    "mrs r0, msp\n"
    "b hangTraceFault\n");
}

extern "C" void __attribute__((used, noreturn)) hangTraceFault(uint32_t *frame) {
  // frame: r0 r1 r2 r3 r12 lr pc xpsr
  watchdog_hw->scratch[0] |= HANG_FAULT;
  watchdog_hw->scratch[1] = frame[6];
  watchdog_hw->scratch[2] = frame[5];
#if defined(PICO_RP2040)
  watchdog_hw->scratch[3] = 0;    // the M0+ has no fault status register
#else
  watchdog_hw->scratch[3] = *(volatile uint32_t *)0xe000ed28;   // CFSR
#endif
  while (true) {
    // Wait for the watchdog, which is no longer being fed
  }
}

void hangTraceBegin() {
  uint32_t s0 = watchdog_hw->scratch[0];
  if (watchdog_enable_caused_reboot()) {
    if (s0 & HANG_FAULT) {
      uint32_t s = s0 & ~HANG_FAULT;
      snprintf(report, sizeof(report),
               "*** Last run crashed (CPU fault) in %s: PC 0x%08lx, LR 0x%08lx, CFSR 0x%08lx",
               stageName(s), (unsigned long)watchdog_hw->scratch[1],
               (unsigned long)watchdog_hw->scratch[2], (unsigned long)watchdog_hw->scratch[3]);
    } else {
      snprintf(report, sizeof(report),
               "*** Last run stopped and the watchdog restarted it: stuck in %s, after %lu loops",
               stageName(s0), (unsigned long)watchdog_hw->scratch[1]);
    }
    Serial.println(report);
    reportPending = true;
  }
  watchdog_hw->scratch[0] = STAGE_BOOT;
  watchdog_hw->scratch[1] = 0;
  watchdog_hw->scratch[2] = 0;
  watchdog_hw->scratch[3] = 0;
  watchdog_enable(HANG_TRACE_TIMEOUT_MS, true);
}

void hangTraceFeed() {
  watchdog_update();
  hangLoop();
  // The port is seldom open this early in a run: say it again when it is
  if (reportPending && Serial) {
    Serial.println(report);
    reportPending = false;
  }
}

#endif
