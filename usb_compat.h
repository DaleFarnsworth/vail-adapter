#pragma once

// USB MIDI and keyboard for every supported board.
//
// SAMD21 and ATmega32U4 builds use the MIDIUSB and Keyboard libraries.
// RP2040/RP2350 builds (arduino-pico core) can't: those libraries need
// PluggableUSB, which that core doesn't have. There the same calls are
// provided on top of the Adafruit TinyUSB stack that ships with the core,
// so the rest of the sketch doesn't need to know the difference.
//
// RP2040/RP2350 builds must select the Adafruit TinyUSB USB stack
// (FQBN option usbstack=tinyusb).

#if defined(ARDUINO_ARCH_RP2040)

#include <Arduino.h>

#if !defined(USE_TINYUSB)
#error "Select Tools > USB Stack > Adafruit TinyUSB (usbstack=tinyusb) for RP2040/RP2350 boards"
#endif

// Same layout as MIDIUSB's event packet: USB-MIDI header, then 3 MIDI bytes
typedef struct {
  uint8_t header;
  uint8_t byte1;
  uint8_t byte2;
  uint8_t byte3;
} midiEventPacket_t;

class MidiUSB_ {
public:
  midiEventPacket_t read();               // header is 0 when nothing is waiting
  void sendMIDI(midiEventPacket_t event);
  void flush() {}                         // TinyUSB sends from its own task
};
extern MidiUSB_ MidiUSB;

// Key codes from the Arduino Keyboard library, so the same values work here
#define KEY_LEFT_CTRL   0x80
#define KEY_LEFT_SHIFT  0x81
#define KEY_LEFT_ALT    0x82
#define KEY_LEFT_GUI    0x83
#define KEY_RIGHT_CTRL  0x84
#define KEY_RIGHT_SHIFT 0x85
#define KEY_RIGHT_ALT   0x86
#define KEY_RIGHT_GUI   0x87
#define KEY_RETURN      0xB0
#define KEY_ESC         0xB1
#define KEY_BACKSPACE   0xB2
#define KEY_TAB         0xB3

class Keyboard_ {
public:
  void begin() {}
  void end() { releaseAll(); }
  size_t press(uint8_t k);
  size_t release(uint8_t k);
  void releaseAll();
  size_t write(uint8_t k);

private:
  uint8_t modifiers = 0;
  uint8_t keys[6] = {0};
  void sendReport();
};
extern Keyboard_ Keyboard;

// Registers the MIDI, HID and (with HAS_USB_AUDIO) audio interfaces and
// re-enumerates. Call first thing in setup().
void usbCompatBegin();

#else

#include <MIDIUSB.h>
#include <Keyboard.h>

static inline void usbCompatBegin() {}

#endif
