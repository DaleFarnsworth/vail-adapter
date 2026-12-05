#pragma once

// Sidetone through an Adafruit TLV320DAC3100 I2S DAC (product 6309), for
// RP2040/RP2350 builds that define HAS_DAC_SIDETONE. The second core
// generates a sine wave and keeps the I2S stream fed, so tones keep
// playing through the delay() calls in the sound code. With HAS_USB_AUDIO
// it also mixes in radio audio from the USB sound card (usb_audio.h).

#include <Arduino.h>
#include "config.h"

#ifdef HAS_DAC_SIDETONE

// Starts I2S, then configures the DAC over I2C. Returns false if the DAC
// doesn't answer: sound is then silent, but everything else still works,
// and dacSidetoneTask() keeps trying.
bool dacSidetoneBegin();

// Call from loop(). Until the DAC has answered, retries its setup once a
// second, logging the first failure and then once a minute.
void dacSidetoneTask(unsigned long now);

// Sidetone volume in CC64 units: 127 is 0 dBFS, each step below is
// -0.5 dB, 0 is off
void dacSidetoneSetVolume(uint8_t volume);
uint8_t dacSidetoneGetVolume();

// Plays a tone at this frequency, or stops it with 0. Safe to call at any
// time, including before dacSidetoneBegin().
void dacSidetoneTone(unsigned int frequency);

// For a flash write, which stops the second core and holds off the
// interrupt that feeds I2S: fades the output out, then sets the I2S DMA to
// play silence until dacSidetoneRelease(), rather than run on through
// whatever RAM follows its buffers. Call dacSidetoneRelease() after the
// write.
void dacSidetoneHold();
void dacSidetoneRelease();

// Before a restart: fades out, powers the headphone drivers down and holds
// the DAC in reset, so it doesn't play noise while the chip restarts and
// its clock stops. Done by itself when the serial port is opened at 1200
// baud, before the core restarts into the bootloader.
void dacSidetoneShutdown();

#endif
