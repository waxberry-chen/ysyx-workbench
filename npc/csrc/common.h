#ifndef NPC_COMMON_H
#define NPC_COMMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MROM_BASE       0x20000000u
#define FLASH_BASE      0x30000000u
#define SRAM_BASE       0x0f000000u
#define PSRAM_BASE      0x80000000u

#define MROM_SIZE       (4 * 1024)
#define FLASH_SIZE      (16 * 1024 * 1024)
#define SRAM_WORDS      2048
#define PSRAM_SIZE      (4 * 1024 * 1024)

#ifdef NPC_FLASH_BOOT
#define RESET_PC        FLASH_BASE
#else
#define RESET_PC        MROM_BASE
#endif

// Architectural state layout shared with NEMU DiffTest:
// [0..15]: x0..x15, [16]: next PC, [17..22]: mstatus/mtvec/mepc/mcause/mie/mip
#define ARCH_STATE_LEN  23

typedef struct {
  uint32_t pc;
  uint32_t inst;
  uint32_t flags;
  uint32_t cause;
  uint32_t addr;
} CommitEvent;

// Record the first simulation error (subsequent errors are ignored).
void sim_fail(const char *fmt, ...);
bool sim_has_error(void);
const char *sim_error_msg(void);

#endif
