// Real ysyxSoCFull Verilator driver (C-style; C++ used only for Verilator API).

#include "VysyxSoCFull.h"
#include "VysyxSoCFull__Dpi.h"
#include "svdpi.h"
#include "verilated.h"
#include "verilated_fst_c.h"

#include "common.h"
#include "difftest.h"
#include "mem.h"
#include "timer.h"
#include "uart.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HALF_PERIOD_PS  5000ULL     // 100 MHz under --timescale-override 1ns/1ps
#define RESET_CYCLES    20ULL
#define EBREAK_INST     0x00100073u

/* ---------- CLI options ---------- */
typedef struct {
  const char *mrom_path;
  const char *flash_path;
  const char *diff_path;
  const char *trace_path;
  const char *commit_trace_path;
  // 0 = unlimited; reference bound for typical Flash workloads: 3600000
  uint64_t max_cycles;
  uint64_t uart_bit_cycles;
  bool show_help;
} SimConfig;

/* ---------- Simulation state ---------- */
static VerilatedContext *ctx = NULL;
static svScope state_scope = NULL;
static svScope sram_scope = NULL;
static FILE *commit_trace_fp = NULL;

static bool commit_pending = false;
static CommitEvent pending_commit;
static bool irq_pending = false;
static uint32_t irq_pc = 0;

static uint64_t commit_count = 0;
static uint32_t last_pc = 0;
static uint32_t last_a0 = 0;
static bool stopped = false;

static bool has_error = false;
static char error_buf[256];

void sim_fail(const char *fmt, ...) {
  if (has_error) {
    return;
  }
  has_error = true;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(error_buf, sizeof(error_buf), fmt, ap);
  va_end(ap);
}

bool sim_has_error(void) {
  return has_error;
}

const char *sim_error_msg(void) {
  return error_buf;
}

/* ---------- DPI callbacks from sim/soc_monitor.sv ---------- */
extern "C" void npc_soc_state_scope(void) { state_scope = svGetScope(); }
extern "C" void npc_soc_sram_scope(void)  { sram_scope = svGetScope(); }

extern "C" void npc_soc_timer(int reset_active, long long time_value,
                              long long compare_value, int irq, int valid,
                              int write_access, int addr, int size, int data,
                              int strb, int response, int taken, int pc,
                              int status, int mie) {
  timer_edge(reset_active != 0, (uint64_t)time_value, (uint64_t)compare_value,
             irq != 0, valid != 0, write_access != 0, (uint32_t)addr,
             (unsigned)size, (uint32_t)data, (unsigned)strb, (uint32_t)response);

  if (!reset_active && taken) {
    if (irq_pending) {
      sim_fail("Unconsumed IRQ event");
    } else if (!g_timer.pre || (status & 8) == 0 || (mie & 128) == 0) {
      sim_fail("Masked or unpending IRQ accepted");
    } else {
      irq_pending = true;
      irq_pc = (uint32_t)pc;
    }
  }
}

extern "C" void npc_soc_commit(int pc, int inst, int a0, int flags, int cause, int addr) {
  if (commit_pending) {
    sim_fail("Unconsumed architectural commit");
  }
  commit_pending = true;
  pending_commit.pc    = (uint32_t)pc;
  pending_commit.inst  = (uint32_t)inst;
  pending_commit.flags = (uint32_t)flags;
  pending_commit.cause = (uint32_t)cause;
  pending_commit.addr  = (uint32_t)addr;

  commit_count++;
  last_pc = (uint32_t)pc;
  last_a0 = (uint32_t)a0;

  if (commit_trace_fp) {
    fprintf(commit_trace_fp, "%llu,%x,%x,%x,%x,%x,%x\n",
            (unsigned long long)ctx->time(),
            (uint32_t)pc, (uint32_t)inst, (uint32_t)a0,
            (uint32_t)flags, (uint32_t)cause, (uint32_t)addr);
  }

  if ((uint32_t)inst == EBREAK_INST && (flags & 1) == 0) {
    stopped = true;
  }
}

/* ---------- Helpers ---------- */
static void print_help(void) {
  printf("ysyxSoC simulator (built with reset PC = 0x%08x)\n"
         "Usage:\n"
         "  [--mrom FILE]            Load MROM image (<= 4 KiB)\n"
         "  [--flash FILE]           Load Flash image (<= 16 MiB)\n"
         "  [--diff REF.so]          Enable NEMU DiffTest\n"
         "  [--trace FILE.fst]       Dump FST waveform\n"
         "  [--commit-trace FILE]    Write per-commit CSV trace\n"
         "  [--max-cycles N]         Cycle limit (default 0 = unlimited)\n"
         "  [--uart-bit-cycles N]    UART bit period in cycles (default 16)\n",
         RESET_PC);
}

static bool parse_u64(const char *s, bool allow_zero, uint64_t *out) {
  if (!s || s[0] == '\0' || s[0] == '-') {
    sim_fail("Invalid numeric option value: %s", s ? s : "(null)");
    return false;
  }
  char *end = NULL;
  uint64_t val = strtoull(s, &end, 0);
  if (*end != '\0' || (!allow_zero && val == 0)) {
    sim_fail("Invalid numeric option value: %s", s);
    return false;
  }
  *out = val;
  return true;
}

static bool parse_args(int argc, char *argv[], SimConfig *cfg) {
  memset(cfg, 0, sizeof(*cfg));
  cfg->max_cycles = 0;  // 0 = unlimited; reference bound for typical Flash workloads: 3600000
  cfg->uart_bit_cycles = 16;

  for (int i = 1; i < argc; i++) {
    const char *opt = argv[i];
    if (strcmp(opt, "--help") == 0 || strcmp(opt, "-h") == 0) {
      cfg->show_help = true;
      return true;
    }
    if (i + 1 >= argc) {
      sim_fail("Missing argument for %s", opt);
      return false;
    }
    const char *val = argv[++i];

    if (strcmp(opt, "--mrom") == 0) {
      cfg->mrom_path = val;
    } else if (strcmp(opt, "--flash") == 0) {
      cfg->flash_path = val;
    } else if (strcmp(opt, "--diff") == 0) {
      cfg->diff_path = val;
    } else if (strcmp(opt, "--trace") == 0) {
      cfg->trace_path = val;
    } else if (strcmp(opt, "--commit-trace") == 0) {
      cfg->commit_trace_path = val;
    } else if (strcmp(opt, "--max-cycles") == 0) {
      if (!parse_u64(val, true, &cfg->max_cycles)) return false;
    } else if (strcmp(opt, "--uart-bit-cycles") == 0) {
      if (!parse_u64(val, false, &cfg->uart_bit_cycles)) return false;
    } else {
      sim_fail("Unknown option: %s", opt);
      return false;
    }
  }
  return true;
}

static void sample_arch_state(uint32_t state[ARCH_STATE_LEN]) {
  svSetScope(state_scope);
  for (int i = 0; i < ARCH_STATE_LEN; i++) {
    state[i] = (uint32_t)npc_soc_state(i);
  }
}

static uint64_t min_u64(uint64_t a, uint64_t b) {
  return a < b ? a : b;
}

/* ---------- Main ---------- */
int main(int argc, char *argv[]) {
  SimConfig cfg;
  if (!parse_args(argc, argv, &cfg)) {
    fprintf(stderr, "NPC_SOC_FAIL: %s\n", sim_error_msg());
    return 1;
  }
  if (cfg.show_help) {
    print_help();
    return 0;
  }

  if (RESET_PC == MROM_BASE && !cfg.mrom_path) {
    fprintf(stderr, "NPC_SOC_FAIL: --mrom image is required for MROM boot\n");
    return 1;
  }
  if (RESET_PC == FLASH_BASE && !cfg.flash_path) {
    fprintf(stderr, "NPC_SOC_FAIL: --flash image is required for Flash boot\n");
    return 1;
  }

  if (cfg.mrom_path && !mem_load_mrom(cfg.mrom_path)) {
    fprintf(stderr, "NPC_SOC_FAIL: %s\n", sim_error_msg());
    return 1;
  }
  if (cfg.flash_path && !mem_load_flash(cfg.flash_path)) {
    fprintf(stderr, "NPC_SOC_FAIL: %s\n", sim_error_msg());
    return 1;
  }

  if (cfg.commit_trace_path) {
    commit_trace_fp = fopen(cfg.commit_trace_path, "w");
    if (!commit_trace_fp) {
      fprintf(stderr, "NPC_SOC_FAIL: Cannot open commit trace: %s\n", cfg.commit_trace_path);
      return 1;
    }
    fprintf(commit_trace_fp, "# time_ps,pc,inst,a0,flags,cause,addr\n");
  }

  if (cfg.diff_path && !difftest_init(cfg.diff_path, RESET_PC)) {
    fprintf(stderr, "NPC_SOC_FAIL: %s\n", sim_error_msg());
    if (commit_trace_fp) fclose(commit_trace_fp);
    difftest_close();
    return 1;
  }

  /* Verilator setup */
  ctx = new VerilatedContext;
  ctx->commandArgs(argc, argv);
  ctx->traceEverOn(cfg.trace_path != NULL);

  VysyxSoCFull *dut = new VysyxSoCFull(ctx);
  VerilatedFstC *wave = NULL;
  if (cfg.trace_path) {
    wave = new VerilatedFstC;
    dut->trace(wave, 99);
    wave->open(cfg.trace_path);
  }

  dut->clock = 0;
  dut->reset = 1;
  dut->externalPins_uart_rx = 1;
  dut->externalPins_ps2_clk = 1;
  dut->externalPins_ps2_data = 1;
  dut->externalPins_gpio_in = 0;
  dut->eval();
  if (wave) wave->dump(ctx->time());

  if (!state_scope || !sram_scope) {
    sim_fail("Missing SoC simulation monitor binding");
  }

  uart_init(cfg.uart_bit_cycles * 2 * HALF_PERIOD_PS);
  uint64_t next_edge_ps = HALF_PERIOD_PS;
  uint64_t cycles = 0;

  /* Main event loop */
  while (!sim_has_error() && !stopped && !ctx->gotFinish() &&
         (cfg.max_cycles == 0 || cycles < cfg.max_cycles)) {
    uint64_t next_time = min_u64(next_edge_ps, uart_next_sample_time());
    if (dut->eventsPending()) {
      next_time = min_u64(next_time, dut->nextTimeSlot());
    }
    if (next_time <= ctx->time()) {
      sim_fail("Event scheduler did not advance");
      break;
    }

    ctx->time(next_time);
    if (next_time == next_edge_ps) {
      dut->clock = !dut->clock;
      if (!dut->clock) {
        cycles++;
        if (cycles == RESET_CYCLES) {
          dut->reset = 0;
        }
      }
      next_edge_ps += HALF_PERIOD_PS;
    }

    dut->eval();
    if (wave) wave->dump(ctx->time());

    if (commit_pending || irq_pending) {
      if (difftest_active()) {
        uint32_t state[ARCH_STATE_LEN];
        sample_arch_state(state);
        if (commit_pending && irq_pending) {
          sim_fail("IRQ and instruction committed together");
        } else if (irq_pending) {
          difftest_interrupt(irq_pc, state, g_timer.pre, g_timer.post);
        } else {
          difftest_step(&pending_commit, state);
        }
      }
      commit_pending = false;
      irq_pending = false;
    }

    uart_step(ctx->time(), dut->reset != 0, dut->externalPins_uart_tx != 0);
  }

  /* End-of-run checks */
  if (!sim_has_error() && !stopped) {
    sim_fail(ctx->gotFinish() ? "Unexpected RTL finish" : "Simulation timeout");
  }
  if (stopped && last_a0 != 0) {
    sim_fail("ebreak with nonzero a0 (a0=0x%08x)", last_a0);
  }
  if (!sim_has_error() && stopped && difftest_active()) {
    static uint32_t sram[SRAM_WORDS];
    svSetScope(sram_scope);
    for (int i = 0; i < SRAM_WORDS; i++) {
      sram[i] = (uint32_t)npc_soc_sram_word(i);
    }
    difftest_check_memory(sram);
  }

  /* Cleanup */
  dut->final();
  if (wave) {
    wave->close();
    delete wave;
  }
  delete dut;
  delete ctx;
  if (commit_trace_fp) fclose(commit_trace_fp);
  difftest_close();

  if (sim_has_error()) {
    fprintf(stderr, "NPC_SOC_FAIL: %s (last_pc=0x%08x)\n", sim_error_msg(), last_pc);
    return 1;
  }

  printf("HIT GOOD TRAP: commits=%llu cycles=%llu\n",
         (unsigned long long)commit_count, (unsigned long long)cycles);
  return 0;
}
