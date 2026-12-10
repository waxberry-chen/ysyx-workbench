#ifndef NPC_UART_H
#define NPC_UART_H

#include "common.h"

// Serial 8N1 framing checker attached to externalPins_uart_tx.
// Note: ysyxSoC's uart_tfifo.v already prints TX bytes in real time via $write;
// this module verifies physical 8N1 framing on the TX pin without duplicating stdout.
void uart_init(uint64_t bit_time_ps);
uint64_t uart_next_sample_time(void);
void uart_step(uint64_t now_ps, bool reset, bool tx);

#endif
