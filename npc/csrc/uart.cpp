#include "uart.h"

#define NO_SAMPLE UINT64_MAX

static uint64_t bit_time_ps = 0;
static uint64_t next_sample_ps = NO_SAMPLE;
static int bit_idx = -2;  // -2: idle, -1: start, 0..7: data, 8: stop
static uint8_t shift_byte = 0;
static bool prev_tx = true;

void uart_init(uint64_t period_ps) {
  bit_time_ps = period_ps;
  next_sample_ps = NO_SAMPLE;
  bit_idx = -2;
  shift_byte = 0;
  prev_tx = true;
}

uint64_t uart_next_sample_time(void) {
  return next_sample_ps;
}

void uart_step(uint64_t now_ps, bool reset, bool tx) {
  if (!reset) {
    // Detect start-bit falling edge while idle; sample at mid-bit.
    if (bit_idx == -2 && prev_tx && !tx) {
      bit_idx = -1;
      shift_byte = 0;
      next_sample_ps = now_ps + bit_time_ps / 2;
    }

    if (now_ps == next_sample_ps) {
      if (bit_idx == -1) {
        if (tx) {
          sim_fail("UART false start bit");
        }
      } else if (bit_idx < 8) {
        shift_byte |= (uint8_t)tx << bit_idx;
      } else {
        if (!tx) {
          sim_fail("UART framing error (missing stop bit)");
        }
      }

      bit_idx++;
      if (bit_idx == 9) {
        bit_idx = -2;
        next_sample_ps = NO_SAMPLE;
      } else {
        next_sample_ps += bit_time_ps;
      }
    }
  }
  prev_tx = tx;
}
