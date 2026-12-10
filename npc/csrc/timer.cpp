#include "timer.h"

TimerOracle g_timer = {
  .time = 0,
  .compare = UINT64_MAX,
  .pre = false,
  .post = false,
  .read = 0,
  .accesses = 0,
  .access_addr = 0,
  .access_data = 0,
  .access_write = false,
};

void timer_edge(bool reset, uint64_t dut_time, uint64_t dut_compare, bool dut_irq,
                bool valid, bool write, uint32_t addr, unsigned size,
                uint32_t data, unsigned strb, uint32_t response) {
  if (reset) {
    g_timer.time = 0;
    g_timer.compare = UINT64_MAX;
    g_timer.pre = false;
    g_timer.post = false;
    g_timer.accesses = 0;
    return;
  }

  g_timer.pre = (g_timer.time >= g_timer.compare);
  if (g_timer.time != dut_time || g_timer.compare != dut_compare || g_timer.pre != dut_irq) {
    sim_fail("CLINT oracle counter/compare/MTIP mismatch");
    return;
  }

  bool is_mtime = (addr == 0x0200bff8u || addr == 0x0200bffcu);
  bool is_cmp = (addr == 0x02004000u || addr == 0x02004004u);
  bool legal = (is_mtime || is_cmp) && size == 2 && (!write || strb == 0xf);

  if (valid && legal && !write) {
    uint64_t val = is_mtime ? g_timer.time : g_timer.compare;
    g_timer.read = (uint32_t)(val >> ((addr & 4u) ? 32 : 0));
    if (g_timer.read != response) {
      sim_fail("CLINT oracle read mismatch");
      return;
    }
  }

  if (valid && legal) {
    g_timer.accesses++;
    g_timer.access_addr = addr;
    g_timer.access_write = write;
    g_timer.access_data = write ? data : g_timer.read;
  }

  uint64_t next_time = g_timer.time + 1;
  if (valid && legal && write) {
    uint64_t *reg = is_mtime ? &g_timer.time : &g_timer.compare;
    if (addr & 4u) {
      *reg = (*reg & 0xffffffffULL) | ((uint64_t)data << 32);
    } else {
      *reg = (*reg & 0xffffffff00000000ULL) | (uint64_t)data;
    }
    if (is_mtime) {
      next_time = g_timer.time;  // half-word write wins over the counter tick
    }
  }

  g_timer.time = next_time;
  g_timer.post = (g_timer.time >= g_timer.compare);
}
