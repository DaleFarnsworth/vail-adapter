#pragma once

// Where sounds go: the piezo on most boards, the TLV320DAC3100 on builds
// with HAS_DAC_SIDETONE, and nowhere on builds with neither (NO_PIEZO).
// HAS_SOUND is defined when there is somewhere for sound to go.

#include <Arduino.h>
#include "config.h"

// Macros rather than functions, so piezo builds compile to exactly the
// tone()/noTone() calls they always made.
#ifdef HAS_DAC_SIDETONE
  #include "dac_sidetone.h"
  #define HAS_SOUND
  #define soundTone(pin, frequency) dacSidetoneTone(frequency)
  #define soundOff(pin) dacSidetoneTone(0)
#elif !defined(NO_PIEZO)
  #define HAS_SOUND
  #define soundTone(pin, frequency) tone((pin), (frequency))
  #define soundOff(pin) noTone(pin)
#else
  #define soundTone(pin, frequency) ((void)0)
  #define soundOff(pin) ((void)0)
#endif
