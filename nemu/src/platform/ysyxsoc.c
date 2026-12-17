// Single-hart SoC for the no-MMU Linux baseline.
#include <cpu/decode.h>
#include <memory/host.h>
#include <memory/paddr.h>
#include <memory/ysyxsoc.h>
#include <errno.h>
#include <time.h>

#define SDRAM_BASE 0xa0000000u

CPU_state cpu = {
  .pc = RESET_VECTOR,
  .priv = PRIV_M,
  .csr.mstatus = MSTATUS_MPP,
};

static uint8_t mrom[CONFIG_MSIZE];
static uint8_t sdram[32 * 1024 * 1024];

bool soc_memory_writable(paddr_t addr, size_t len) {
  return len <= sizeof(sdram) && addr - SDRAM_BASE <= sizeof(sdram) - len;
}

bool soc_memory_span(paddr_t addr, size_t len) {
  bool rom = len <= sizeof(mrom) && addr - RESET_VECTOR <= sizeof(mrom) - len;
  return rom || soc_memory_writable(addr, len);
}

enum {
  MSIP = 0x02000000,
  MTIMECMP = 0x02004000,
  MTIME = 0x0200bff8,
  UART = 0x10000000,
};

static struct {
  uint32_t msip;
  uint64_t mtime;
  uint64_t mtimecmp;
} clint = { .mtimecmp = UINT64_MAX };

static struct {
  uint8_t dll, dlm, ier, fcr, lcr, mcr, scr;
} uart;

static struct {
  const char *pattern;
  size_t length;
  char *window;
  bool matched;
} output;

bool soc_device_access(paddr_t addr, int len, bool write) {
  (void)write;
  if (addr - UART < 8) {
    return len == 1;
  }
  return len == 4 && (addr == MSIP || addr == MTIMECMP || addr == MTIMECMP + 4 ||
                      addr == MTIME || addr == MTIME + 4);
}

static void transmit(uint8_t byte) {
  if (putchar(byte) == EOF || fflush(stdout) == EOF) {
    perror("UART");
    exit(EXIT_FAILURE);
  }
  if (output.length) {
    // Compare the last N bytes, including across overlapping matches.
    size_t last = output.length - 1;
    memmove(output.window, output.window + 1, last);
    output.window[last] = byte;
    output.matched = memcmp(output.window, output.pattern, output.length) == 0;
  }
}

static uint8_t uart_read(unsigned offset) {
  bool dlab = uart.lcr & 0x80;
  switch (offset) {
    case 0: return dlab ? uart.dll : 0;  // Empty receive buffer.
    case 1: return dlab ? uart.dlm : uart.ier;
    case 2: {
      // IIR advertises an empty transmitter to the polling 8250 driver.
      uint8_t fifo = (uart.fcr & 1) ? 0xc0 : 0;
      return fifo | ((uart.ier & 2) ? 2 : 1);
    }
    case 3: return uart.lcr;
    case 4: return uart.mcr;
    case 5: return 0x60;  // LSR: THRE | TEMT
    case 6: return 0;
    case 7: return uart.scr;
    default: abort();
  }
}

static void uart_write(unsigned offset, uint8_t value) {
  bool dlab = uart.lcr & 0x80;
  switch (offset) {
    case 0:
      if (dlab) {
        uart.dll = value;
      } else {
        transmit(value);
      }
      break;
    case 1:
      if (dlab) {
        uart.dlm = value;
      } else {
        uart.ier = value;
      }
      break;
    case 2:
      uart.fcr = value;
      break;
    case 3:
      uart.lcr = value;
      break;
    case 4:
      uart.mcr = value;
      break;
    case 7:
      uart.scr = value;
      break;
  }
}

word_t paddr_read(paddr_t addr, int len) {
  if (addr >= SDRAM_BASE) {
    return host_read(sdram + (addr - SDRAM_BASE), len);
  }
  if (addr >= RESET_VECTOR) {
    return host_read(mrom + (addr - RESET_VECTOR), len);
  }
  switch (addr) {
    case MSIP: return clint.msip;
    case MTIMECMP: return clint.mtimecmp;
    case MTIMECMP + 4: return clint.mtimecmp >> 32;
    case MTIME: return clint.mtime;
    case MTIME + 4: return clint.mtime >> 32;
    default: return uart_read(addr - UART);
  }
}

static void write_half(uint64_t *reg, bool high, word_t value) {
  if (high) {
    *reg = ((uint64_t)value << 32) | (uint32_t)*reg;
  } else {
    *reg = (*reg & 0xffffffff00000000ull) | value;
  }
}

void paddr_write(paddr_t addr, int len, word_t data) {
  if (addr >= SDRAM_BASE) {
    host_write(sdram + (addr - SDRAM_BASE), len, data);
  } else if (addr == MSIP) {
    clint.msip = data & 1;
  } else if (addr == MTIMECMP || addr == MTIMECMP + 4) {
    write_half(&clint.mtimecmp, addr == MTIMECMP + 4, data);
  } else if (addr == MTIME || addr == MTIME + 4) {
    write_half(&clint.mtime, addr == MTIME + 4, data);
  } else {
    uart_write(addr - UART, data);
  }
}

static size_t load_image(const char *path, uint8_t *dest, size_t capacity) {
  FILE *file = fopen(path, "rb");
  if (!file) {
    perror(path);
    exit(EXIT_FAILURE);
  }
  size_t size = fread(dest, 1, capacity, file);
  if (!size || fgetc(file) != EOF || ferror(file)) {
    fprintf(stderr, "Cannot load %s (expected 1 to %zu bytes)\n", path, capacity);
    exit(EXIT_FAILURE);
  }
  fclose(file);
  return size;
}

static uint64_t parse_number(const char *arg, uint64_t max) {
  char *end;
  errno = 0;
  uint64_t value = strtoull(arg, &end, 0);
  if (errno || *arg < '0' || *arg > '9' || *end || value > max) {
    fprintf(stderr, "Invalid number: %s\n", arg);
    exit(EXIT_FAILURE);
  }
  return value;
}

static uint64_t configure(int argc, char **argv) {
  const char *rom = NULL;
  const char *kernel = NULL;
  const char *dtb = NULL;
  paddr_t dtb_addr = 0xa1f00000u;
  uint64_t limit = 100000000;

  for (int i = 1; i < argc; i += 2) {
    const char *opt = argv[i];
    const char *arg = argv[i + 1];
    if (!arg || !*arg) {
      fprintf(stderr, "Missing value for %s\n", opt);
      exit(EXIT_FAILURE);
    }
    if (strcmp(opt, "--mrom") == 0) {
      rom = arg;
    } else if (strcmp(opt, "--sdram") == 0) {
      kernel = arg;
    } else if (strcmp(opt, "--dtb") == 0) {
      dtb = arg;
    } else if (strcmp(opt, "--dtb-addr") == 0) {
      dtb_addr = parse_number(arg, UINT32_MAX);
    } else if (strcmp(opt, "--max-insts") == 0) {
      limit = parse_number(arg, UINT64_MAX);
    } else if (strcmp(opt, "--exit-on-str") == 0) {
      output.pattern = arg;
    } else {
      fprintf(stderr, "Unknown option: %s\n", opt);
      exit(EXIT_FAILURE);
    }
  }
  if (!rom) {
    fprintf(stderr, "Usage: %s --mrom FILE [--sdram FILE] [--dtb FILE] [--dtb-addr ADDR]\n"
                    "       [--max-insts N] [--exit-on-str TEXT]\n", argv[0]);
    exit(EXIT_FAILURE);
  }

  load_image(rom, mrom, sizeof(mrom));
  size_t kernel_size = kernel ? load_image(kernel, sdram, sizeof(sdram)) : 0;
  if (dtb) {
    size_t offset = dtb_addr - SDRAM_BASE;
    if ((dtb_addr & 7) || offset < kernel_size || offset >= sizeof(sdram)) {
      fprintf(stderr, "Invalid or overlapping DTB address: 0x%08x\n", dtb_addr);
      exit(EXIT_FAILURE);
    }
    load_image(dtb, sdram + offset, sizeof(sdram) - offset);
  }
  if (output.pattern) {
    output.length = strlen(output.pattern);
    output.window = calloc(output.length, 1);
    if (!output.window) {
      perror("UART match buffer");
      exit(EXIT_FAILURE);
    }
  }
  return limit;
}

static struct {
  uint64_t steps, events, exceptions, ecall_from_u;
  uint64_t timer_irq_total, timer_irq_from_u;
  bool awaiting_user_retire;
} stats;

static void record_event(const char *event, vaddr_t pc) {
  stats.events++;
  fprintf(stderr, "#%" PRIu64 " step=%" PRIu64 " %s pc=%08x target=%08x mepc=%08x MPP=%u",
          stats.events, stats.steps, event, pc, cpu.pc, cpu.csr.mepc, cpu.csr.mstatus >> 11);
}

static void record_trap(unsigned from, vaddr_t pc) {
  word_t cause = cpu.csr.mcause;
  if (!(cause & 0x80000000u)) {
    stats.exceptions++;
  }
  if (cause == 0x80000007u) {
    stats.timer_irq_total++;
    if (from == PRIV_U) {
      stats.timer_irq_from_u++;
    }
  }
  if (from == PRIV_U && cause == 8) {
    stats.ecall_from_u++;
  }

  // Keep the first machine exception for boot diagnostics. Do not flood
  // stderr if the guest keeps faulting at the same trap vector.
  if (from == PRIV_M && (cause >= 0x80000000u || stats.exceptions != 1)) {
    return;
  }
  record_event(from == PRIV_U ? "trap U->M" : "trap M->M", pc);
  fprintf(stderr, " mcause=%08x mtval=%08x", cause, cpu.csr.mtval);
  if (cause == 8) {
    fprintf(stderr, " a7=%u a0=%u a2=%u", cpu.gpr[17], cpu.gpr[10], cpu.gpr[12]);
  }
  fputc('\n', stderr);
}

static void sample_interrupts(void) {
  cpu.csr.mip = clint.msip ? IRQ_MSIP : 0;
  if (clint.mtime >= clint.mtimecmp) {
    cpu.csr.mip |= IRQ_MTIP;
  }
  word_t cause = isa_query_intr();
  if (cause != INTR_EMPTY) {
    unsigned from = cpu.priv;
    vaddr_t pc = cpu.pc;
    cpu.pc = riscv_trap(cause, pc, 0);
    record_trap(from, pc);
  }
}

static void step(void) {
  sample_interrupts();
  unsigned from = cpu.priv;
  Decode s = { .pc = cpu.pc, .snpc = cpu.pc };
  isa_exec_once(&s);
  cpu.pc = s.dnpc;
  clint.mtime++;
  stats.steps++;

  if (s.isa.trapped) {
    record_trap(from, s.pc);
  } else if (from == PRIV_M && cpu.priv == PRIV_U) {
    stats.awaiting_user_retire = true;
    record_event("mret M->U", s.pc);
    fprintf(stderr, " a0=%u\n", cpu.gpr[10]);
  } else if (stats.awaiting_user_retire && from == PRIV_U) {
    stats.awaiting_user_retire = false;
    record_event("retire U->U", s.pc);
    fputc('\n', stderr);
  }
}

int main(int argc, char **argv) {
  uint64_t limit = configure(argc, argv);
  struct timespec start, end;
  clock_gettime(CLOCK_MONOTONIC, &start);
  while (stats.steps < limit && !output.matched) {
    step();
  }
  clock_gettime(CLOCK_MONOTONIC, &end);
  double seconds = end.tv_sec - start.tv_sec + (end.tv_nsec - start.tv_nsec) * 1e-9;
  fprintf(stderr, "%s pc=%08x steps=%" PRIu64 " elapsed=%.6fs exceptions=%" PRIu64
          " ecall_from_u=%" PRIu64 " timer_irq_total=%" PRIu64 " timer_irq_from_u=%" PRIu64 "\n",
          output.matched ? "matched" : "step limit reached", cpu.pc, stats.steps,
          seconds, stats.exceptions, stats.ecall_from_u, stats.timer_irq_total, stats.timer_irq_from_u);
  free(output.window);
  return output.matched ? EXIT_SUCCESS : EXIT_FAILURE;
}
