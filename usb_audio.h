#pragma once

// USB sound card for RP2040/RP2350 builds with HAS_USB_AUDIO: a USB Audio
// Class 1 stereo speaker, 48 kHz 16-bit, for radio audio from the computer.
// It plays through the TLV320DAC3100, mixed with the sidetone.
//
// The core's TinyUSB is built without its audio class driver, so this
// supplies a small one of its own through TinyUSB's application driver
// hook. The endpoint is asynchronous: the DAC runs from the board's
// crystal, and a feedback endpoint tells the host how many samples to send
// each millisecond, from how full the buffer is, so the host follows the
// DAC's clock and no samples are dropped or repeated.

#include <Arduino.h>
#include "config.h"

#ifdef HAS_USB_AUDIO

// Adds the audio interfaces. Call before USB re-enumerates, alongside the
// other USB interfaces.
void usbAudioBegin();

// Next stereo frame of received audio, with the host's volume and mute
// applied. Returns silence when the host isn't streaming. Called from the
// sidetone generator on core 1, once per output sample.
void usbAudioNextFrame(int16_t &left, int16_t &right);

// The host's volume for this device without its mute, in Q15 (32768 is
// 0 dB), for scaling the sidetone to match the computer's audio
int32_t usbAudioVolumeQ15();

#endif
