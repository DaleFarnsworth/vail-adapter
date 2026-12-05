// RP2040/RP2350 implementation of the MIDIUSB and Keyboard calls the sketch
// uses, on the Adafruit TinyUSB stack. See usb_compat.h.

#include "usb_compat.h"

#if defined(ARDUINO_ARCH_RP2040)

#include <Adafruit_TinyUSB.h>
#include "usb_audio.h"

static Adafruit_USBD_MIDI usbMidi;

static const uint8_t hidReportDescriptor[] = {
  TUD_HID_REPORT_DESC_KEYBOARD()
};
static Adafruit_USBD_HID usbHid;

// ASCII to HID keycode, with a flag for whether Shift is needed
static const uint8_t asciiToKeycode[128][2] = { HID_ASCII_TO_KEYCODE };

MidiUSB_ MidiUSB;
Keyboard_ Keyboard;

#ifdef HAS_USB_AUDIO
// The library's own configuration descriptor buffer is 256 bytes; serial,
// MIDI, keyboard and the sound card together come to about 310
static uint8_t configDescriptor[512];
#endif

void usbCompatBegin() {
#ifdef HAS_USB_AUDIO
  TinyUSBDevice.setConfigurationBuffer(configDescriptor, sizeof(configDescriptor));
#endif
  // The core's own IDs for the board (Raspberry Pi's vendor ID), which the
  // online updater recognises. Without this the TinyUSB library uses
  // Adafruit's vendor ID, which the updater would take for a QT Py.
  TinyUSBDevice.setID(USBD_VID, USBD_PID);
  TinyUSBDevice.setManufacturerDescriptor("Vail");
  TinyUSBDevice.setProductDescriptor("Vail Audio Adapter");

  usbMidi.begin();

  usbHid.setBootProtocol(HID_ITF_PROTOCOL_KEYBOARD);
  usbHid.setPollInterval(2);
  usbHid.setReportDescriptor(hidReportDescriptor, sizeof(hidReportDescriptor));
  usbHid.begin();

#ifdef HAS_USB_AUDIO
  usbAudioBegin();
#endif

  // The core enumerates before setup() runs, so re-enumerate to make the
  // host see the interfaces added above.
  if (TinyUSBDevice.mounted()) {
    TinyUSBDevice.detach();
    delay(10);
    TinyUSBDevice.attach();
  }
}

midiEventPacket_t MidiUSB_::read() {
  midiEventPacket_t event = {0, 0, 0, 0};
  uint8_t packet[4];
  if (usbMidi.readPacket(packet)) {
    event.header = packet[0];
    event.byte1 = packet[1];
    event.byte2 = packet[2];
    event.byte3 = packet[3];
  }
  return event;
}

void MidiUSB_::sendMIDI(midiEventPacket_t event) {
  if (!TinyUSBDevice.mounted()) return;
  uint8_t packet[4] = { event.header, event.byte1, event.byte2, event.byte3 };
  usbMidi.writePacket(packet);
}

// Arduino Keyboard semantics: 0x80-0x87 are modifiers, 0x88 and up are raw
// HID keycodes plus 136, anything lower is ASCII.
static bool toKeycode(uint8_t k, uint8_t &keycode, uint8_t &modifier) {
  keycode = 0;
  modifier = 0;
  if (k >= 136) {
    keycode = k - 136;
  } else if (k >= 128) {
    modifier = 1 << (k - 128);
  } else {
    keycode = asciiToKeycode[k][1];
    if (asciiToKeycode[k][0]) modifier = KEYBOARD_MODIFIER_LEFTSHIFT;
    if (!keycode) return false;
  }
  return true;
}

void Keyboard_::sendReport() {
  if (!TinyUSBDevice.mounted()) return;
  if (TinyUSBDevice.suspended()) TinyUSBDevice.remoteWakeup();
  // Wait briefly for the previous report to go, so key changes aren't lost
  for (int i = 0; i < 20 && !usbHid.ready(); i++) delay(1);
  usbHid.keyboardReport(0, modifiers, keys);
}

size_t Keyboard_::press(uint8_t k) {
  uint8_t keycode, modifier;
  if (!toKeycode(k, keycode, modifier)) return 0;
  modifiers |= modifier;
  if (keycode) {
    bool present = false;
    for (uint8_t i = 0; i < 6; i++) present |= (keys[i] == keycode);
    if (!present) {
      uint8_t i = 0;
      while (i < 6 && keys[i] != 0) i++;
      if (i == 6) return 0;   // report full
      keys[i] = keycode;
    }
  }
  sendReport();
  return 1;
}

size_t Keyboard_::release(uint8_t k) {
  uint8_t keycode, modifier;
  if (!toKeycode(k, keycode, modifier)) return 0;
  // Like the Arduino library, this also lets go of the Shift a shifted
  // ASCII character added
  modifiers &= ~modifier;
  if (keycode) {
    for (uint8_t i = 0; i < 6; i++) {
      if (keys[i] == keycode) keys[i] = 0;
    }
  }
  sendReport();
  return 1;
}

void Keyboard_::releaseAll() {
  modifiers = 0;
  for (uint8_t i = 0; i < 6; i++) keys[i] = 0;
  sendReport();
}

size_t Keyboard_::write(uint8_t k) {
  size_t n = press(k);
  release(k);
  return n;
}

#endif
