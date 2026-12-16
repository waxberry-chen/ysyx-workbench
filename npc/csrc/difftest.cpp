#include "difftest.h"
#include "mem.h"
#include "timer.h"

#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

#define SOC_REF_ABI 0x534f4317u

typedef uint32_t (*ref_abi_t)(void);
typedef void (*ref_init_t)(int);
typedef void (*ref_memcpy_t)(uint32_t, void *, size_t, bool);
typedef void (*ref_regcpy_t)(void *, bool);
typedef void (*ref_exec_t)(uint64_t);
typedef void (*ref_feed_t)(uint32_t, int, bool, uint32_t);
typedef int  (*ref_status_t)(void);
typedef void (*ref_timer_t)(bool);
typedef int  (*ref_intr_t)(void);

static void *ref_handle = NULL;
static ref_memcpy_t ref_memcpy = NULL;
static ref_regcpy_t ref_regcpy = NULL;
static ref_exec_t   ref_exec   = NULL;
static ref_feed_t   ref_feed   = NULL;
static ref_status_t ref_status = NULL;
static ref_timer_t  ref_timer  = NULL;
static ref_intr_t   ref_intr   = NULL;
static uint64_t timer_accesses = 0;

static void *load_sym(const char *name) {
  void *sym = dlsym(ref_handle, name);
  if (!sym) {
    sim_fail("Missing DiffTest symbol: %s", name);
  }
  return sym;
}

static void report_mismatch(const char *what, uint32_t pc, unsigned idx,
                            uint32_t expected, uint32_t actual) {
  sim_fail("DiffTest mismatch %s[%u] pc=0x%08x ref=0x%08x dut=0x%08x",
           what, idx, pc, expected, actual);
}

static bool is_fetchable_pc(uint32_t pc) {
  return (pc >= 0x20000000u && pc <= 0x20000ffcu) ||  // MROM
         (pc >= 0x0f000000u && pc <= 0x0f001ffcu) ||  // SRAM
         (pc >= 0x30000000u && pc <= 0x30fffffcu) ||  // Flash
         (pc >= 0x80000000u && pc <= 0x803ffffcu);    // PSRAM
}

bool difftest_active(void) {
  return ref_handle != NULL;
}

bool difftest_init(const char *ref_so_path, uint32_t reset_pc) {
  ref_handle = dlopen(ref_so_path, RTLD_NOW | RTLD_LOCAL);
  if (!ref_handle) {
    sim_fail("dlopen failed: %s", dlerror());
    return false;
  }

  ref_abi_t abi = (ref_abi_t)load_sym("difftest_soc_abi");  // dlsym() with error handle
  ref_init_t init_fn = (ref_init_t)load_sym("difftest_init");
  ref_memcpy = (ref_memcpy_t)load_sym("difftest_memcpy");
  ref_regcpy = (ref_regcpy_t)load_sym("difftest_regcpy");
  ref_exec   = (ref_exec_t)load_sym("difftest_exec");
  ref_feed   = (ref_feed_t)load_sym("difftest_soc_feed");
  ref_status = (ref_status_t)load_sym("difftest_soc_status");
  ref_timer  = (ref_timer_t)load_sym("difftest_soc_timer");
  ref_intr   = (ref_intr_t)load_sym("difftest_soc_interrupt");
  if (sim_has_error()) {
    return false;
  }

  // check ascii code defined in ysyxSoC difftest interface function
  // SOC + word count, ASCII
  if (abi() != SOC_REF_ABI) {
    sim_fail("Incompatible SoC reference ABI");
    return false;
  }

  init_fn(0);

  // Only non-volatile images are preloaded; both machines execute RAM startup.
  ref_memcpy(MROM_BASE, mrom_buf, MROM_SIZE, true);
  if (flash_loaded) {
    ref_memcpy(FLASH_BASE, flash_buf, FLASH_SIZE, true);
  }

  uint32_t state[ARCH_STATE_LEN] = {0};
  ref_regcpy(state, false);
  state[16] = reset_pc;
  ref_regcpy(state, true);
  timer_accesses = 0;
  return true;
}

void difftest_step(const CommitEvent *c, const uint32_t actual[ARCH_STATE_LEN]) {
  uint32_t before[ARCH_STATE_LEN] = {0};
  uint32_t expected[ARCH_STATE_LEN] = {0};

  ref_timer(g_timer.pre);
  ref_regcpy(before, false);
  if (before[16] != c->pc) {
    report_mismatch("commit PC", c->pc, 16, before[16], c->pc);
    return;
  }

  if (is_fetchable_pc(c->pc) && (c->pc & 3u) == 0) {
    uint32_t ref_inst = 0;
    ref_memcpy(c->pc, &ref_inst, 4, false);
    if (ref_inst != c->inst) {
      report_mismatch("instruction", c->pc, 0, ref_inst, c->inst);
      return;
    }

    unsigned op  = ref_inst & 0x7fu;
    unsigned f3  = (ref_inst >> 12) & 0x7u;
    unsigned rs1 = (ref_inst >> 15) & 0x1fu;
    unsigned rd  = (ref_inst >> 7) & 0x1fu;

    if ((op == 0x03 || op == 0x23) && rs1 < 16) {
      bool is_write = (op == 0x23);
      int32_t imm = is_write
          ? (int32_t)((ref_inst & 0xfe000000u) | (((ref_inst >> 7) & 0x1fu) << 20)) >> 20
          : (int32_t)ref_inst >> 20;
      uint32_t addr = before[rs1] + (uint32_t)imm;
      int len = 1 << (f3 & 3u);

      bool is_clint = (addr == 0x0200bff8u || addr == 0x0200bffcu ||
                       addr == 0x02004000u || addr == 0x02004004u) && len == 4;
      bool is_device = (addr >= 0x10000000u && addr <= 0x10000007u && len == 1) ||
                       (addr >= 0x10001000u && addr <= 0x10001018u && len == 4) ||
                       is_clint;

      if (is_device && (addr & (uint32_t)(len - 1)) == 0) {
        if (c->flags & 1u) {
          sim_fail("Unexpected device access exception at pc=0x%08x", c->pc);
          return;
        }
        bool mmio_ok = (c->flags & 8u) && (c->flags & 2u) &&
                       (((c->flags & 4u) != 0) == is_write) &&
                       (c->addr == addr);
        if (!mmio_ok) {
          sim_fail("MMIO metadata disagrees with reference decode at pc=0x%08x", c->pc);
          return;
        }

        unsigned rs2 = (ref_inst >> 20) & 0x1fu;
        if (!is_write && rd >= 16) {
          sim_fail("Invalid RV32E device destination at pc=0x%08x", c->pc);
          return;
        }
        if (is_write && rs2 >= 16) {
          sim_fail("Invalid RV32E device source at pc=0x%08x", c->pc);
          return;
        }

        if (is_clint) {
          if (g_timer.accesses != timer_accesses + 1 ||
              g_timer.access_addr != addr ||
              g_timer.access_write != is_write) {
            sim_fail("CLINT transaction disagrees with reference at pc=0x%08x", c->pc);
            return;
          }
          timer_accesses++;
          if (is_write && g_timer.access_data != before[rs2]) {
            sim_fail("CLINT write data disagrees with reference at pc=0x%08x", c->pc);
            return;
          }
        }

        // Feed only the bus-observed device value; NEMU still executes the instruction.
        uint32_t val = is_clint ? g_timer.access_data
                                : (is_write ? before[rs2] : actual[rd]);
        ref_feed(addr, len, is_write, val);
      }
    }
  }

  ref_exec(1);
  if (ref_status()) {
    sim_fail("Reference aborted at pc=0x%08x", c->pc);
    return;
  }

  ref_timer(g_timer.post);
  ref_regcpy(expected, false);
  for (unsigned i = 0; i < ARCH_STATE_LEN; i++) {
    if (expected[i] != actual[i]) {
      const char *kind = (i < 16) ? "GPR" : (i == 16 ? "next PC" : "CSR");
      report_mismatch(kind, c->pc, i, expected[i], actual[i]);
      return;
    }
  }
}

void difftest_interrupt(uint32_t pc, const uint32_t actual[ARCH_STATE_LEN],
                        bool pre_mtip, bool post_mtip) {
  uint32_t before[ARCH_STATE_LEN] = {0};
  uint32_t expected[ARCH_STATE_LEN] = {0};

  ref_timer(pre_mtip);
  ref_regcpy(before, false);
  if (before[16] != pc) {
    report_mismatch("IRQ boundary PC", pc, 16, before[16], pc);
    return;
  }
  if (ref_intr()) {
    sim_fail("Reference rejects masked/unpending timer IRQ at pc=0x%08x", pc);
    return;
  }

  ref_timer(post_mtip);
  ref_regcpy(expected, false);
  for (unsigned i = 0; i < ARCH_STATE_LEN; i++) {
    if (expected[i] != actual[i]) {
      report_mismatch("IRQ state", pc, i, expected[i], actual[i]);
      return;
    }
  }
}

void difftest_check_memory(const uint32_t sram[SRAM_WORDS]) {
  static uint32_t ref_sram[SRAM_WORDS];
  static uint8_t ref_psram[PSRAM_SIZE];

  ref_memcpy(SRAM_BASE, ref_sram, sizeof(ref_sram), false);
  for (unsigned i = 0; i < SRAM_WORDS; i++) {
    if (ref_sram[i] != sram[i]) {
      report_mismatch("SRAM word", SRAM_BASE + i * 4u, i, ref_sram[i], sram[i]);
      return;
    }
  }

  ref_memcpy(PSRAM_BASE, ref_psram, sizeof(ref_psram), false);
  for (unsigned i = 0; i < PSRAM_SIZE; i++) {
    if (ref_psram[i] != psram_buf[i]) {
      report_mismatch("PSRAM byte", PSRAM_BASE + i, i, ref_psram[i], psram_buf[i]);
      return;
    }
  }
}

void difftest_close(void) {
  if (ref_handle) {
    dlclose(ref_handle);
    ref_handle = NULL;
  }
}
