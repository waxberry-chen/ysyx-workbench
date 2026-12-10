#ifndef NPC_TIMER_H
#define NPC_TIMER_H

#include "common.h"

// Independent CLINT clock/register reference model.
// Observes accepted CLINT bus transactions to predict mtime/mtimecmp/MTIP.
typedef struct {
  uint64_t time;
  uint64_t compare;
  bool pre;
  bool post;
  uint32_t read;

  uint64_t accesses;
  uint32_t access_addr;
  uint32_t access_data;
  bool access_write;
} TimerOracle;

extern TimerOracle g_timer;

void timer_edge(bool reset, uint64_t dut_time, uint64_t dut_compare, bool dut_irq,
                bool valid, bool write, uint32_t addr, unsigned size,
                uint32_t data, unsigned strb, uint32_t response);

#endif
