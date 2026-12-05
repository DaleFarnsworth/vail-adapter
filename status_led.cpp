// WS2812 status LED, driven by a PIO state machine. See status_led.h.

#include "status_led.h"

#ifdef STATUS_LED_WS2812

#include <hardware/clocks.h>
#include <hardware/pio.h>

// The ws2812 program from the Raspberry Pi pico-examples (BSD-3-Clause),
// assembled, with T1 = 3, T2 = 3, T3 = 4: ten PIO cycles per bit.
//   0: out x, 1          side 0 [3]
//   1: jmp !x, 3         side 1 [2]
//   2: jmp 0             side 1 [2]
//   3: nop               side 0 [2]
static const uint16_t ws2812Instructions[] = { 0x6321, 0x1223, 0x1200, 0xa242 };
static const pio_program_t ws2812Program = {
  .instructions = ws2812Instructions,
  .length = 4,
  .origin = -1,
  .pio_version = 0,
#if PICO_PIO_VERSION > 0                    // RP2350 only
  .used_gpio_ranges = 0,
#endif
};

#define WS2812_CYCLES_PER_BIT 10
#define WS2812_BIT_RATE       800000

// Dim green, in the LED's G, R, B order
#define STATUS_LED_ON_GRB  0x100000u

static PIO ledPio;
static uint ledSm;
static bool ledReady = false;
static int ledState = -1;   // last value sent, -1 for none

void statusLedBegin() {
  uint offset;
  if (!pio_claim_free_sm_and_add_program(&ws2812Program, &ledPio, &ledSm, &offset)) {
    Serial.println("Status LED: no free PIO state machine");
    return;
  }
  pio_gpio_init(ledPio, STATUS_LED_PIN);
  pio_sm_set_consecutive_pindirs(ledPio, ledSm, STATUS_LED_PIN, 1, true);

  pio_sm_config c = pio_get_default_sm_config();
  sm_config_set_wrap(&c, offset, offset + 3);
  sm_config_set_sideset(&c, 1, false, false);
  sm_config_set_sideset_pins(&c, STATUS_LED_PIN);
  sm_config_set_out_shift(&c, false, true, 24);   // MSB first, 24 bits per LED
  sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
  pio_sm_init(ledPio, ledSm, offset, &c);
  pio_sm_set_enabled(ledPio, ledSm, true);
  ledReady = true;

  statusLedSet(false);
}

void statusLedSet(bool on) {
  if (!ledReady || ledState == (int)on) return;
  ledState = on;
  // Set the bit rate from the current system clock each time, in case the
  // clock has changed since this was set up
  float div = (float)clock_get_hz(clk_sys) / (WS2812_BIT_RATE * WS2812_CYCLES_PER_BIT);
  pio_sm_set_clkdiv(ledPio, ledSm, div);
  pio_sm_put_blocking(ledPio, ledSm, (on ? STATUS_LED_ON_GRB : 0u) << 8);
}

#endif
