#pragma once

// Where sounds go: the piezo on most boards, and nowhere on builds without
// one (NO_PIEZO). HAS_SOUND is defined when there is somewhere for sound to
// go.

#include <Arduino.h>
#include "config.h"

// Macros rather than functions, so piezo builds compile to exactly the
// tone()/noTone() calls they always made.
#if !defined(NO_PIEZO)
  #define HAS_SOUND
  #define soundTone(pin, frequency) tone((pin), (frequency))
  #define soundOff(pin) noTone(pin)
#else
  #define soundTone(pin, frequency) ((void)0)
  #define soundOff(pin) ((void)0)
#endif
