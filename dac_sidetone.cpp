// Sidetone through an Adafruit TLV320DAC3100 I2S DAC. See dac_sidetone.h.

#include "dac_sidetone.h"

#ifdef HAS_DAC_SIDETONE

#include <I2S.h>
#include <Wire.h>
#include <hardware/clocks.h>
#include <hardware/dma.h>
#include <hardware/pio.h>
#include <Adafruit_TinyUSB.h>
#include "usb_audio.h"

#define DAC_I2C_ADDR       0x18
#define DAC_SAMPLE_RATE    48000

// The sine starts and stops over this long, so key-down and key-up don't
// click. The whole output fades over the same time for a flash write.
#define DAC_RAMP_MS        5
#define RAMP_SAMPLES       (DAC_SAMPLE_RATE / 1000 * DAC_RAMP_MS)

// The I2S library queues 6 buffers of 64 frames. Once this many silent
// frames have been written, only silence is left for the DMA to play.
#define HOLD_SILENT_FRAMES 512
#define HOLD_TIMEOUT_MS    100

#define RX_MUTE_HANG_SAMPLES (DAC_SAMPLE_RATE / 1000 * RX_MUTE_HANG_MS)

static I2S i2s(OUTPUT);

// Shared between the cores
static volatile uint32_t phaseInc = 0;   // per-sample phase step for the tone
static volatile bool gate = false;       // tone on
static volatile bool running = false;    // I2S started, core 1 may write
static volatile bool outFade = false;    // fade the whole output for a flash write
static volatile uint32_t silentFrames = 0;   // silent frames written in a row

static volatile uint32_t ampMax = 0;     // envelope peak, Q16; set by the volume
static volatile uint32_t ampStep = 0;    // envelope step per sample, Q16
static uint8_t sidetoneVolume = 0;

static bool dacReady = false;
static bool shutDown = false;            // held in reset for a restart
// Set from the USB task when the serial port is opened at 1200 baud
static volatile bool shutdownRequested = false;
static volatile bool resumeRequested = false;
static uint32_t dacTries = 0;

// ---- Holding the I2S DMA on silence ----------------------------------------
//
// The I2S library feeds the PIO from two DMA channels that start each other
// in turn, and its DMA interrupt points each one at the next buffer after
// it finishes. A flash write turns interrupts off for tens of milliseconds:
// the channels then run on past the ends of their buffers, playing
// whatever RAM follows as a burst of noise. So for a flash write they're
// set to read one zero word over and over instead.

#define MAX_I2S_DMA 2
static int i2sDma[MAX_I2S_DMA];
static int i2sDmaCount = 0;
// Bigger than one DMA transfer, so a channel restarted here reads only zeros
static uint32_t dmaZeros[128];

// The I2S channels are the ones writing to a PIO transmit FIFO; the status
// LED's PIO isn't fed by DMA
static void findI2sDma() {
  i2sDmaCount = 0;
  for (uint ch = 0; ch < NUM_DMA_CHANNELS && i2sDmaCount < MAX_I2S_DMA; ch++) {
    if (!dma_channel_is_claimed(ch)) continue;
    uint32_t wa = dma_hw->ch[ch].write_addr;
    for (uint p = 0; p < NUM_PIOS; p++) {
      PIO pio = pio_get_instance(p);
      for (uint sm = 0; sm < 4; sm++) {
        if (wa == (uint32_t)(uintptr_t)&pio->txf[sm]) i2sDma[i2sDmaCount++] = ch;
      }
    }
  }
  if (i2sDmaCount != MAX_I2S_DMA) {
    Serial.print("DAC: found ");
    Serial.print(i2sDmaCount);
    Serial.println(" I2S DMA channels, not 2: flash writes may be noisy");
  }
}

static void holdDma() {
  for (int i = 0; i < i2sDmaCount; i++) {
    int ch = i2sDma[i];
    hw_clear_bits(&dma_hw->ch[ch].al1_ctrl, DMA_CH0_CTRL_TRIG_INCR_READ_BITS);
    dma_hw->ch[ch].read_addr = (uint32_t)(uintptr_t)dmaZeros;
  }
}

// The library's interrupt points each channel back at its buffers once
// the channel next finishes
static void releaseDma() {
  for (int i = 0; i < i2sDmaCount; i++) {
    int ch = i2sDma[i];
    dma_hw->ch[ch].read_addr = (uint32_t)(uintptr_t)dmaZeros;
    hw_set_bits(&dma_hw->ch[ch].al1_ctrl, DMA_CH0_CTRL_TRIG_INCR_READ_BITS);
  }
}

// ---- TLV320DAC3100 setup -------------------------------------------------

static bool dacWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(DAC_I2C_ADDR);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

static bool dacPage(uint8_t page) {
  return dacWrite(0x00, page);
}

static int dacRead(uint8_t reg) {
  Wire.beginTransmission(DAC_I2C_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return -1;
  if (Wire.requestFrom(DAC_I2C_ADDR, 1) != 1) return -1;
  return Wire.read();
}

// The headphone drivers power up slowly, through the de-pop sequence (page
// 1 register 0x21): wait until the DAC flag register (page 0, 0x25) says
// both are on, so the first sound isn't lost
static void dacWaitForHeadphones() {
  unsigned long start = millis();
  int flags = -1;
  while (millis() - start < 2000) {
    flags = dacRead(0x25);
    if (flags >= 0 && (flags & 0x22) == 0x22) break;   // HPL and HPR powered
    delay(10);
  }
  Serial.print("DAC: headphones ");
  Serial.print((flags >= 0 && (flags & 0x22) == 0x22) ? "on after " : "not on after ");
  Serial.print(millis() - start);
  Serial.println(" ms");
}

// Register values from the TLV320DAC3100 datasheet (SLAS659), for 48 kHz,
// 16-bit I2S with the DAC as clock slave and its PLL running from BCLK:
//   PLL_CLK = BCLK * R * J / P = 1.536 MHz * 2 * 32 / 1 = 98.304 MHz
//   DAC fs  = PLL_CLK / (NDAC * MDAC * DOSR) = 98.304 MHz / (8 * 2 * 128)
// Only the headphone output is used; the class-D speaker amp stays off.
static bool dacConfigure(bool report) {
  pinMode(DAC_RESET_PIN, OUTPUT);
  digitalWrite(DAC_RESET_PIN, LOW);
  delay(2);
  digitalWrite(DAC_RESET_PIN, HIGH);
  delay(2);

  // Stop at the first failure, rather than go through every register
  if (!dacPage(0)) {
    if (report) {
      // Both lines low usually means the DAC has no power
      Serial.print("DAC: no response, SDA ");
      Serial.print(digitalRead(DAC_I2C_SDA_PIN));
      Serial.print(", SCL ");
      Serial.println(digitalRead(DAC_I2C_SCL_PIN));
    }
    return false;
  }
  bool ok = true;
  ok &= dacWrite(0x01, 0x01);                // software reset
  delay(2);
  ok &= dacWrite(0x04, 0x07);                // PLL_CLKIN = BCLK, CODEC_CLKIN = PLL
  ok &= dacWrite(0x06, 32);                  // J = 32
  ok &= dacWrite(0x07, 0);                   // D = 0
  ok &= dacWrite(0x08, 0);
  ok &= dacWrite(0x05, 0x80 | (1 << 4) | 2); // PLL on, P = 1, R = 2
  delay(10);                                 // PLL lock
  ok &= dacWrite(0x0B, 0x80 | 8);            // NDAC = 8
  ok &= dacWrite(0x0C, 0x80 | 2);            // MDAC = 2
  ok &= dacWrite(0x0D, 0);                   // DOSR = 128
  ok &= dacWrite(0x0E, 128);
  ok &= dacWrite(0x1B, 0x00);                // I2S, 16 bit, BCLK and WCLK inputs
  ok &= dacWrite(0x3C, 0x01);                // processing block PRB_P1
  ok &= dacWrite(0x74, 0x00);                // volume pin not used

  ok &= dacPage(1);
  ok &= dacWrite(0x21, 0x4E);                // headphone de-pop timing
  ok &= dacWrite(0x23, 0x44);                // left DAC -> HPL, right DAC -> HPR
  ok &= dacWrite(0x28, 0x06);                // HPL 0 dB, unmuted
  ok &= dacWrite(0x29, 0x06);                // HPR 0 dB, unmuted
  ok &= dacWrite(0x24, 0x80 | DAC_HP_ANALOG_ATTEN);
  ok &= dacWrite(0x25, 0x80 | DAC_HP_ANALOG_ATTEN);
  ok &= dacWrite(0x1F, 0xC4);                // HPL and HPR on, 1.35 V common mode

  ok &= dacPage(0);
  ok &= dacWrite(0x3F, 0xD4);                // both DACs on, L->L, R->R
  ok &= dacWrite(0x41, 0);                   // 0 dB digital volume
  ok &= dacWrite(0x42, 0);
  ok &= dacWrite(0x40, 0x00);                // unmute
  if (ok) dacWaitForHeadphones();
  return ok;
}

bool dacSidetoneBegin() {
  if (!sidetoneVolume) dacSidetoneSetVolume(DEFAULT_SIDETONE_VOLUME);
  // Run the system clock at 153.6 MHz, so the I2S clock divider is exactly
  // 50 and the output is exactly 48 kHz. At the default clock the divider
  // is fractional, which jitters BCLK, and the DAC's PLL runs from BCLK.
  // Do this before starting I2C, whose rate is set from this clock.
  if (!i2s.setSysClk(DAC_SAMPLE_RATE)) {
    Serial.println("DAC: couldn't set the system clock for 48 kHz");
  }

  // The DAC's PLL runs from BCLK, so I2S must be running before it is set up
  i2s.setBCLK(DAC_I2S_BCLK_PIN);             // WSEL is BCLK + 1
  i2s.setDATA(DAC_I2S_DATA_PIN);
  i2s.setBitsPerSample(16);
  if (!i2s.begin(DAC_SAMPLE_RATE)) {
    Serial.println("DAC: I2S failed to start");
    return false;
  }
  running = true;
  findI2sDma();

  Wire.setSDA(DAC_I2C_SDA_PIN);
  Wire.setSCL(DAC_I2C_SCL_PIN);
  Wire.begin();
  Wire.setClock(400000);

  Serial.print("DAC: system clock ");
  Serial.print(clock_get_hz(clk_sys));
  Serial.println(" Hz");
  dacTries = 1;
  dacReady = dacConfigure(true);
  Serial.println(dacReady ? "DAC: TLV320DAC3100 ready"
                          : "DAC: TLV320DAC3100 not responding, retrying every second");
  return dacReady;
}

void dacSidetoneTask(unsigned long now) {
  static unsigned long lastTry = 0;
  if (shutdownRequested) {
    shutdownRequested = false;
    Serial.println("DAC: serial port opened at 1200 baud, shutting down for the bootloader");
    dacSidetoneShutdown();
  }
  if (resumeRequested) {
    // Opened at 1200 baud, then at another speed rather than closed: no
    // restart is coming, so set the DAC up again
    resumeRequested = false;
    if (shutDown) {
      shutDown = false;
      dacSidetoneRelease();
      lastTry = now - 1000;
    }
  }
  if (dacReady || shutDown || !running || now - lastTry < 1000) return;
  lastTry = now;
  dacTries++;
  bool report = dacTries % 60 == 0;          // once a minute
  if (report) {
    Serial.print("DAC: still no response after ");
    Serial.print(dacTries);
    Serial.println(" tries");
  }
  dacReady = dacConfigure(report);
  if (dacReady) {
    Serial.print("DAC: TLV320DAC3100 ready after ");
    Serial.print(dacTries);
    Serial.println(" tries");
  }
}

void dacSidetoneSetVolume(uint8_t volume) {
  if (volume > 127) volume = 127;
  sidetoneVolume = volume;
  uint32_t peak = 0;
  if (volume) {
    peak = (uint32_t)lrintf(32767.0f * powf(10.0f, -0.5f * (127 - volume) / 20.0f));
  }
  uint32_t step = (peak << 16) / RAMP_SAMPLES;
  ampStep = step ? step : 1;
  ampMax = peak << 16;
}

uint8_t dacSidetoneGetVolume() {
  return sidetoneVolume;
}

void dacSidetoneTone(unsigned int frequency) {
  if (frequency == 0 || frequency >= DAC_SAMPLE_RATE / 2) {
    gate = false;
    return;
  }
  phaseInc = (uint32_t)(((uint64_t)frequency << 32) / DAC_SAMPLE_RATE);
  gate = true;
}

void dacSidetoneHold() {
  if (!running) return;
  silentFrames = 0;
  outFade = true;
  unsigned long start = millis();
  while (silentFrames < HOLD_SILENT_FRAMES && millis() - start < HOLD_TIMEOUT_MS) {
    delayMicroseconds(100);
  }
  holdDma();
}

// Without its clock, which stops when the chip restarts and floats until
// the new firmware starts I2S again, the DAC's PLL locks onto noise and
// plays it at full volume. So before any restart, fade out, power the
// headphone drivers down through their de-pop ramp, and hold the DAC in
// reset. After the restart it comes up in its silent default state until
// it's set up again.
void dacSidetoneShutdown() {
  if (!running || shutDown) return;
  shutDown = true;
  dacSidetoneHold();
  if (dacReady) {
    dacPage(1);
    dacWrite(0x1F, 0x04);                    // HPL and HPR off
    dacPage(0);
    unsigned long start = millis();
    while (millis() - start < 200) {
      int flags = dacRead(0x25);
      if (flags < 0 || (flags & 0x22) == 0) break;
      delay(2);
    }
  }
  digitalWrite(DAC_RESET_PIN, LOW);
  dacReady = false;
}

// The core restarts into the bootloader when the serial port, opened at
// 1200 baud, is closed. TinyUSB reports the 1200 baud on opening, a moment
// before: shut the DAC down then, from loop().
extern "C" void tud_cdc_line_coding_cb(uint8_t itf, cdc_line_coding_t const *coding) {
  if (itf != 0) return;
  if (coding->bit_rate == 1200) {
    shutdownRequested = true;
  } else {
    resumeRequested = true;
  }
}

void dacSidetoneRelease() {
  if (!running) return;
  releaseDma();
  outFade = false;
}

// ---- Tone generator on core 1 ---------------------------------------------

#define SINE_BITS 8
#define SINE_LEN  (1u << SINE_BITS)
static int16_t sineTable[SINE_LEN + 1];      // +1 for interpolation

#define FADE_STEP (32768 / RAMP_SAMPLES)

void setup1() {
  for (uint32_t i = 0; i <= SINE_LEN; i++) {
    sineTable[i] = (int16_t)lrintf(32767.0f * sinf(2.0f * (float)PI * i / SINE_LEN));
  }
}

void loop1() {
  static uint32_t phase = 0;
  static uint32_t curInc = 0;
  static uint32_t amp = 0;                   // Q16 envelope level
  static int32_t outGain = 32768;            // Q15, for flash writes

  if (!running) {
    delay(1);
    return;
  }

  int16_t sample = 0;
  uint32_t max = ampMax;
  uint32_t step = ampStep;
  if (gate) {
    curInc = phaseInc;                       // follow pitch changes while keyed
    // A volume change while keyed glides to the new level
    if (amp < max) {
      amp = (max - amp > step) ? amp + step : max;
    } else {
      amp = (amp - max > step) ? amp - step : max;
    }
  } else {
    amp = (amp > step) ? amp - step : 0;
  }
  if (amp) {
    uint32_t idx = phase >> (32 - SINE_BITS);
    int32_t frac = (int32_t)((phase >> (32 - SINE_BITS - 15)) & 0x7fff);
    int32_t a = sineTable[idx];
    int32_t b = sineTable[idx + 1];
    int32_t s = a + (((b - a) * frac) >> 15);
    sample = (int16_t)((s * (int32_t)(amp >> 16)) >> 15);
    phase += curInc;
  } else {
    phase = 0;
  }

  if (outFade) {
    outGain = (outGain > FADE_STEP) ? outGain - FADE_STEP : 0;
  } else {
    outGain = (outGain < 32768 - FADE_STEP) ? outGain + FADE_STEP : 32768;
  }
#ifdef HAS_USB_AUDIO
  // Radio audio from the computer, with the sidetone on top
  int16_t radioL, radioR;
  usbAudioNextFrame(radioL, radioR);
  int32_t st = sample;
#if SIDETONE_FOLLOWS_HOST_VOLUME
  st = (st * usbAudioVolumeQ15()) >> 15;
#endif
#if RX_MUTE_DURING_SIDETONE
  // Fade the radio audio out while the sidetone sounds, and back in after
  static int32_t rxGain = 32768;             // Q15
  static uint32_t rxHang = 0;
  if (gate || amp) {
    rxHang = RX_MUTE_HANG_SAMPLES + 1;
  } else if (rxHang) {
    rxHang--;
  }
  if (rxHang) {
    rxGain = (rxGain > FADE_STEP) ? rxGain - FADE_STEP : 0;
  } else {
    rxGain = (rxGain < 32768 - FADE_STEP) ? rxGain + FADE_STEP : 32768;
  }
  int32_t mixL = (((int32_t)radioL * rxGain) >> 15) + st;
  int32_t mixR = (((int32_t)radioR * rxGain) >> 15) + st;
#else
  int32_t mixL = (int32_t)radioL + st;
  int32_t mixR = (int32_t)radioR + st;
#endif
  mixL = mixL > 32767 ? 32767 : (mixL < -32768 ? -32768 : mixL);
  mixR = mixR > 32767 ? 32767 : (mixR < -32768 ? -32768 : mixR);
  int16_t l = (int16_t)((mixL * outGain) >> 15);
  int16_t r = (int16_t)((mixR * outGain) >> 15);
#else
  int16_t l = (int16_t)(((int32_t)sample * outGain) >> 15);
  int16_t r = l;
#endif
  silentFrames = (l == 0 && r == 0) ? silentFrames + 1 : 0;
  i2s.write16(l, r);                         // blocks until there's room
}

#endif
