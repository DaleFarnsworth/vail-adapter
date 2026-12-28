#ifndef CONFIG_H
#define CONFIG_H

// --- SELECT YOUR HARDWARE CONFIGURATION ---
// Uncomment only one of the following lines based on your build:
// #define V1_Basic_PCB
// #define V2_Basic_PCB
// #define Advanced_PCB
#define NO_PCB_GITHUB_SPECS
// #define TRRS_TRINKEY
// #define ARDUINO_MICRO_BOARD

// RP2040 and RP2350 builds (the arduino-pico core) select their own
// configuration from the board being built for, whatever is chosen above.
#if defined(ARDUINO_ARCH_RP2040)
  #undef V1_Basic_PCB
  #undef V2_Basic_PCB
  #undef Advanced_PCB
  #undef NO_PCB_GITHUB_SPECS
  #undef TRRS_TRINKEY
  #undef ARDUINO_MICRO_BOARD
  #if defined(ARDUINO_WAVESHARE_RP2350_ZERO)
    #define RP2350_ZERO_BASIC
  #elif defined(ARDUINO_WAVESHARE_RP2040_ZERO)
    #define RP2040_ZERO_BASIC
  #else
    #error "The RP2040/RP2350 builds are for the Waveshare RP2040 Zero and RP2350 Zero boards"
  #endif
#endif

// --- PIN DEFINITIONS BASED ON SELECTION ---

#ifdef V1_Basic_PCB
  #define DIT_PIN 1
  #define DAH_PIN 0
  #define KEY_PIN 9
  #define QT_DIT_PIN A6
  #define QT_DAH_PIN A7
  #define QT_KEY_PIN A8
  #define PIEZO_PIN 10
  #define BUTTON_PIN 3  // R2R button ladder input (pin 3 on QT Py)
  #define LED_ON true
  #define LED_OFF (!LED_ON)
  #define BOARD_NAME "V1 Basic PCB"
  // Radio pins not defined, so HAS_RADIO_OUTPUT will not be defined
#endif

#ifdef V2_Basic_PCB
  #define DIT_PIN 2
  #define DAH_PIN 1
  #define KEY_PIN 0
  #define QT_DIT_PIN A6
  #define QT_DAH_PIN A7
  // #define QT_KEY_PIN A8  // Not used on V2 Basic PCB with button hat
  #define PIEZO_PIN 10
  #define BUTTON_PIN 8  // R2R button ladder input (A8, requires button hat wire mod from A4)
  #define LED_ON true
  #define LED_OFF (!LED_ON)
  #define BOARD_NAME "V2 Basic PCB"
  // Radio pins not defined, so HAS_RADIO_OUTPUT will not be defined
#endif

#ifdef Advanced_PCB
  #define DIT_PIN 1
  #define DAH_PIN 0
  #define KEY_PIN 9
  #define QT_DIT_PIN A7
  #define QT_DAH_PIN A6
  // #define QT_KEY_PIN A8  // Not used on Advanced PCB
  #define PIEZO_PIN 10
  #define BUTTON_PIN 8  // R2R button ladder input (A8 to avoid conflict with radio pins A2/A3)
  #define LED_ON true
  #define LED_OFF (!LED_ON)
  #define BOARD_NAME "Advanced PCB"
  // Radio Output Pins for Advanced PCB
  #define RADIO_DIT_PIN A3
  #define RADIO_DAH_PIN A2
  #define HAS_RADIO_OUTPUT // Signal that radio output pins are configured
#endif

#ifdef NO_PCB_GITHUB_SPECS
  #define DIT_PIN 2
  #define DAH_PIN 1
  #define KEY_PIN 0
  #define QT_DIT_PIN A6
  #define QT_DAH_PIN A7
  #define QT_KEY_PIN A8
  #define PIEZO_PIN 10
  #define BUTTON_PIN 3  // R2R button ladder input (pin 3 on QT Py)
  #define LED_ON false // Xiao inverts this logic
  #define LED_OFF (!LED_ON)
  #define BOARD_NAME "No PCB (GitHub Specs)"
  // Radio pins not defined, so HAS_RADIO_OUTPUT will not be defined
#endif

#ifdef ARDUINO_MICRO_BOARD
  // Arduino Micro (ATmega32U4) — AVR/5V board.
  // This target is memory-constrained and plug-and-play only:
  //   - No capacitive touch hardware (ATmega32U4 lacks FreeTouch)
  //   - No button menu (no resistor ladder supported in current design)
  //   - No built-in LED state changes
  //   - 1024 bytes EEPROM (vs 16KB Flash-emulated on SAMD21)
  #define DIT_PIN 2
  #define DAH_PIN 1
  #define KEY_PIN 0
  #define PIEZO_PIN 10
  // BUTTON_PIN intentionally not defined — no menu on Micro
  #define NO_CAPACITIVE_TOUCH
  #define NO_LED
  #define LED_ON true
  #define LED_OFF (!LED_ON)
  #define BOARD_NAME "Arduino Micro"
  // Optional radio outputs on Micro (A2/A3 are 5V — verify radio tolerance):
  // #define RADIO_DIT_PIN A3
  // #define RADIO_DAH_PIN A2
  // #define HAS_RADIO_OUTPUT

  // EEPROM/RAM-constrained: ATmega32U4 has 1024 bytes EEPROM (vs 16KB on SAMD21)
  // and only 2560 bytes RAM. Shrink CW memory slot dimensions to fit.
  //   3 slots × (100 transitions × 2 bytes + 2 length bytes) = 606 bytes EEPROM
  //   Plus 6 bytes settings = 612 bytes EEPROM used / 1024 available.
  //   Each in-RAM CWMemory is 202 bytes; 3 slots + RecordingState ≈ ~800 bytes RAM.
  #define MAX_MEMORY_SLOTS 3
  #define MAX_TRANSITIONS_PER_MEMORY 100
  #define MAX_RECORDING_DURATION_MS 12000
#endif

#if defined(RP2040_ZERO_BASIC) || defined(RP2350_ZERO_BASIC)
  // Waveshare RP2040-Zero or RP2350-Zero, hand-wired or on the keyer
  // carrier: paddle and straight key inputs, with sidetone through an
  // Adafruit TLV320DAC3100 I2S DAC instead of a piezo. No button menu,
  // capacitive touch or radio output. Both boards have the same pins.
  // Physical pads:
  //
  //   GPIO   Use                 Pad
  //   GP2    dit (tip)           21
  //   GP1    dah (ring)          22
  //   GP0    straight key        23
  //   GP14   key jack ring       9 (carrier v6 or later; not used yet)
  //   GND    keys (sleeve)       2
  //
  //   GP4    DAC SDA             19
  //   GP5    DAC SCL             18
  //   GP7    DAC RST             16
  //   GP9    DAC DIN             14
  //   GP10   DAC BCK             13
  //   GP11   DAC WSEL            12
  //   3V3    DAC VIN             3
  //   GND    DAC GND             2 (the only one)
  //
  // Leave the DAC's MCLK unconnected. The key inputs match the "No PCB"
  // build. Build with the arduino-pico core, selecting its Waveshare RP2040
  // Zero or RP2350 Zero board and the Adafruit TinyUSB USB stack (FQBN
  // rp2040:rp2040:waveshare_rp2040_zero:usbstack=tinyusb, or
  // waveshare_rp2350_zero).
  #define DIT_PIN 2
  #define DAH_PIN 1
  #define KEY_PIN 0
  // Only pulled up, not read. A mono plug shorts it to ground, so never
  // drive it high.
  #define KEY_RING_PIN 14
  // No piezo: the buzzer never drives a pin. PIEZO_PIN is -1 ("none") only
  // so shared code compiles.
  #define NO_PIEZO
  #define PIEZO_PIN -1

  // Sidetone and the other sounds go to a TLV320DAC3100 (Adafruit 6309),
  // headphone output only. Comment out HAS_DAC_SIDETONE for a silent build.
  // If the DAC doesn't answer, the adapter runs silently and keeps trying.
  #define HAS_DAC_SIDETONE
  #define DAC_I2C_SDA_PIN    4
  #define DAC_I2C_SCL_PIN    5
  #define DAC_RESET_PIN      7
  #define DAC_I2S_DATA_PIN   9
  #define DAC_I2S_BCLK_PIN   10   // WSEL is always the next pin, GP11
  // Sidetone volume until CC7 sets one, in CC7 units: 127 is 0 dBFS, each
  // step below is -0.5 dB
  #define DEFAULT_SIDETONE_VOLUME 103   // -12 dBFS
  #define DAC_HP_ANALOG_ATTEN    12     // headphone attenuation, 0 = 0 dB

  // USB sound card: radio audio from the computer (48 kHz stereo) plays
  // through the DAC's headphones, with the sidetone mixed on top. Needs
  // the DAC.
  #define HAS_USB_AUDIO
  #if defined(HAS_USB_AUDIO) && !defined(HAS_DAC_SIDETONE)
    #error "HAS_USB_AUDIO needs HAS_DAC_SIDETONE"
  #endif
  // Mute the computer's audio while the sidetone sounds, fading it out and
  // back in over 5 ms. RX_MUTE_HANG_MS keeps it muted that much longer
  // after each tone, so it doesn't come back between elements; 0 brings it
  // back as soon as each tone has faded out.
  #define RX_MUTE_DURING_SIDETONE 1
  #define RX_MUTE_HANG_MS         0
  // Scale the sidetone by the computer's volume for this device, as the
  // computer's audio is, so the two keep the same balance. The computer's
  // mute doesn't silence the sidetone.
  #define SIDETONE_FOLLOWS_HOST_VOLUME 1

  // A watchdog restarts the adapter if loop() stops for 8 s, and the next
  // start reports where it was stuck, or where a CPU fault happened, on
  // the serial port (hang_trace.h)
  #define HAS_HANG_TRACE

  // Firmware updates over the USB serial port, as well as through the
  // bootloader's drive (serial_update.h)
  #define HAS_SERIAL_UPDATE
  // BUTTON_PIN intentionally not defined — no menu
  #define NO_CAPACITIVE_TOUCH
  // No plain LED: the status light is the WS2812 RGB LED on GP16, lit dim
  // green for "on"
  #define STATUS_LED_WS2812
  #define STATUS_LED_PIN 16
  #define LED_ON true
  #define LED_OFF (!LED_ON)
  #undef BOARD_NAME  // the arduino-pico core predefines it
  #ifdef RP2350_ZERO_BASIC
    #define BOARD_NAME "RP2350-Zero"
  #else
    #define BOARD_NAME "RP2040-Zero"
  #endif
#endif

#ifdef TRRS_TRINKEY
  // TRRS Jack Pins (using TIP and RING1 for dit/dah)
  #define DIT_PIN 0       // PIN_TIP - connected to tip of TRRS jack
  #define DAH_PIN 2       // PIN_RING1 - connected to ring 1 of TRRS jack
  #define KEY_PIN 0       // Same as DIT_PIN for straight key mode (TRS cable uses tip only)
  // TRRS Jack ground pins - must be driven LOW for proper operation
  #define SLEEVE_PIN 5    // PIN_SLEEVE - ground for TRS/TRRS cable
  #define RING2_PIN 4     // PIN_RING2 - additional ground (optional)
  // Trinkey doesn't have capacitive touch hardware - disable it
  #define NO_CAPACITIVE_TOUCH
  #define PIEZO_PIN 7     // SDA/PA08 on STEMMA QT connector (D7) - wire buzzer here
  // Trinkey uses NeoPixel (requires special library) - disable LED control
  #define NO_LED
  #define LED_BUILTIN 1   // Define but don't use - Trinkey has NeoPixel on pin 1
  #define LED_ON true
  #define LED_OFF (!LED_ON)
  #define BOARD_NAME "TRRS Trinkey"
  // No button ladder on Trinkey - menu functionality not available
  // BUTTON_PIN intentionally not defined
  // Radio pins not defined, so HAS_RADIO_OUTPUT will not be defined
#endif

// --- RADIO KEYING POLARITY ---
// Set to true if your radio PTT/KEY line activates when pulled LOW.
// Set to false if your radio PTT/KEY line activates when pulled HIGH.
#define RADIO_KEYING_ACTIVE_LOW false // <<<< ADJUST THIS FOR YOUR RADIO

#ifdef HAS_RADIO_OUTPUT
  #if RADIO_KEYING_ACTIVE_LOW
    #define RADIO_ACTIVE_LEVEL LOW
    #define RADIO_INACTIVE_LEVEL HIGH
  #else
    #define RADIO_ACTIVE_LEVEL HIGH
    #define RADIO_INACTIVE_LEVEL LOW
  #endif
#endif


// --- COMMON DEFINITIONS ---
#define DIT_KEYBOARD_KEY KEY_LEFT_CTRL
#define DAH_KEYBOARD_KEY KEY_RIGHT_CTRL
#define DEFAULT_TONE_NOTE 69
#define DEFAULT_ADAPTER_DIT_DURATION_MS 100

// --- KEYBOARD SIM MODE (KSKS activation) ---
// Keyboard Sim mode decodes keyed Morse into characters and types them to the
// host over USB. It is armed by keying the prosign sequence "KSKS" as its own
// word: a word-gap must precede the first K (leading guard) and follow the last
// S (trailing guard) so it cannot trigger from elements buried inside other
// words (e.g. the OLECU run inside "molecule").
#define KSKS_TIMEOUT 5000          // Max ms to complete the K-S-K-S sequence
#define KSKS_TRAILING_GAP_DITS 5   // Silence after final S (in dit-units) that
                                   // confirms KSKS stood alone before activating

#define MILLISECOND 1
// NOTE: a `#define SECOND (1000 * MILLISECOND)` used to live here but was
// never referenced in the codebase. Recent Adafruit FreeTouch / ASF headers
// now define SECOND as an enum/constant, which collides with a macro
// redefinition and breaks every SAMD21 compile that includes FreeTouch.
// (Trinkey and Micro skip FreeTouch via NO_CAPACITIVE_TOUCH and were fine.)

// Morse code timing at 20 WPM (for startup sound, not for keyer logic directly)
#define DOT_DURATION 60
#define DASH_DURATION (DOT_DURATION * 3)
#define ELEMENT_SPACE (DOT_DURATION)
#define CHAR_SPACE (DOT_DURATION * 3)
#define WORD_SPACE (DOT_DURATION * 7)

// EEPROM definitions
#define EEPROM_KEYER_TYPE_ADDR 0
#define EEPROM_DIT_DURATION_ADDR 1
#define EEPROM_TX_NOTE_ADDR 3
#define EEPROM_VALID_FLAG_ADDR 4
#define EEPROM_RADIO_KEYER_MODE_ADDR 5
#define EEPROM_PADDLE_SWAP_MODE_ADDR 6  // 0=off, 1=swap all inputs, 2=swap touch pads only
#define EEPROM_VALID_VALUE 0x42

// Feature activation thresholds
#define DIT_HOLD_BUZZER_DISABLE_THRESHOLD 5000   // 5 seconds
#define DAH_SPAM_COUNT_RADIO_MODE 10
#define DAH_SPAM_WINDOW 500
#define DAH_HOLD_RADIO_KEYER_TOGGLE_THRESHOLD 5000  // 5 seconds in radio mode
#define KEY_HOLD_DISABLE_THRESHOLD 6000

#endif // CONFIG_H
