/***************************************************************************************
* Copyright (c) 2014-2024 Zihao Yu, Nanjing University
*
* NEMU is licensed under Mulan PSL v2.
* You can use this software according to the terms and conditions of the Mulan PSL v2.
* You may obtain a copy of Mulan PSL v2 at:
*          http://license.coscl.org.cn/MulanPSL2
*
* THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
* EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
* MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
*
* See the Mulan PSL v2 for more details.
***************************************************************************************/

#ifndef __ISA_RISCV_H__
#define __ISA_RISCV_H__

#include <common.h>

#define MSTATUS_MIE  (1u << 3)
#define MSTATUS_MPIE (1u << 7)
#define MSTATUS_MPP  (3u << 11)

#ifdef CONFIG_YSYXSOC_STANDALONE
enum { PRIV_U = 0, PRIV_M = 3 };
#define IRQ_MSIP (1u << 3)
#define IRQ_MTIP (1u << 7)
#endif

vaddr_t riscv_trap(word_t cause, vaddr_t epc, word_t tval);

typedef struct {
  word_t mstatus; // 0x300
  word_t mtvec;   // 0x305
  word_t mepc;    // 0x341
  word_t mcause;  // 0x342
#ifdef CONFIG_YSYXSOC
  word_t mie;     // 0x304
  word_t mip;     // 0x344, driven by the platform
#endif
#ifdef CONFIG_YSYXSOC_STANDALONE
  word_t mscratch;
  word_t mtval;
#endif
} CSR;

// define registers
typedef struct {
  word_t gpr[MUXDEF(CONFIG_RVE, 16, 32)];
  vaddr_t pc;
  CSR csr;
#ifdef CONFIG_YSYXSOC_STANDALONE
  unsigned priv;
  bool reservation_valid;
  vaddr_t reservation_addr;  // Word index, address bits 31:2.
#endif
} MUXDEF(CONFIG_RV64, riscv64_CPU_state, riscv32_CPU_state);

// decode
typedef struct {
  uint32_t inst;
#ifdef CONFIG_YSYXSOC_STANDALONE
  bool trapped;
#endif
} MUXDEF(CONFIG_RV64, riscv64_ISADecodeInfo, riscv32_ISADecodeInfo);

#define isa_mmu_check(vaddr, len, type) (MMU_DIRECT)

#endif
