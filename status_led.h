#pragma once

// The adapter's status light: LED_BUILTIN on most boards, or a WS2812 RGB
// LED on boards that define STATUS_LED_WS2812 (the RP2040-Zero and
// RP2350-Zero).
// Boards with NO_LED don't call these.

#include <Arduino.h>
#include "config.h"

#ifdef STATUS_LED_WS2812

void statusLedBegin();
void statusLedSet(bool on);

#else

// Macros, so these boards compile to the same digitalWrite() calls as before
#define statusLedBegin() do { pinMode(LED_BUILTIN, OUTPUT); digitalWrite(LED_BUILTIN, LED_OFF); } while (0)
#define statusLedSet(on) digitalWrite(LED_BUILTIN, (on) ? LED_ON : LED_OFF)

#endif
