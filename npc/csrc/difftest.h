#ifndef NPC_DIFFTEST_H
#define NPC_DIFFTEST_H

#include "common.h"

bool difftest_init(const char *ref_so_path, uint32_t reset_pc);
bool difftest_active(void);
void difftest_step(const CommitEvent *c, const uint32_t actual[ARCH_STATE_LEN]);
void difftest_interrupt(uint32_t pc, const uint32_t actual[ARCH_STATE_LEN],
                        bool pre_mtip, bool post_mtip);
void difftest_check_memory(const uint32_t sram[SRAM_WORDS]);
void difftest_close(void);

#endif
