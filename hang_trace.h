#pragma once

// Finding where the firmware stops, on RP2040/RP2350 builds with
// HAS_HANG_TRACE. loop() records which step it's in, in watchdog scratch
// registers, which survive a watchdog reset. If loop() stops for
// HANG_TRACE_TIMEOUT_MS the watchdog restarts the chip, and the next start
// reports on the serial port where the last run was stuck, once the port
// is opened. A CPU fault is
// caught the same way, with the address it happened at.
//
// On other builds these calls compile to nothing.

#include <Arduino.h>
#include "config.h"

enum {
  STAGE_BOOT = 1,
  STAGE_BETWEEN_LOOPS,      // the core's own work, such as USB, between loop()s
  STAGE_LOOP_START,
  STAGE_ADAPTER_TICK,
  STAGE_DAC_TASK,
  STAGE_SERIAL_UPDATE,
  STAGE_MIDI,
  STAGE_KEYS,
  STAGE_COUNT
};

#ifdef HAS_HANG_TRACE

#include <hardware/structs/watchdog.h>

// Long enough for the longest sound the sketch plays with delay()s
#define HANG_TRACE_TIMEOUT_MS 8000

// scratch[0]: stage, scratch[1]: loop() count. scratch[4..7] belong to the
// boot ROM.
//
// A CPU fault ends in the HardFault handler in hang_trace.cpp, which sets
// HANG_FAULT in scratch[0] and records the faulting PC (scratch[1]), its
// LR (scratch[2]) and, on the RP2350, the fault status CFSR (scratch[3]),
// then waits for the watchdog.
#define HANG_FAULT 0x80000000u

static inline void hangStage(uint32_t s) { watchdog_hw->scratch[0] = s; }
static inline void hangLoop() { watchdog_hw->scratch[1]++; }

// Reports the last run if it hung or faulted, then starts the watchdog.
// Call from setup(), after Serial is up and the slow startup is done.
void hangTraceBegin();
// Call at the start of every loop()
void hangTraceFeed();

#else

static inline void hangStage(uint32_t) {}
static inline void hangLoop() {}
static inline void hangTraceBegin() {}
static inline void hangTraceFeed() {}

#endif
