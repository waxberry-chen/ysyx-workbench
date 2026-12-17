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

#include <isa.h>

word_t isa_raise_intr(word_t NO, vaddr_t epc) {
  cpu.csr.mepc = epc & ~3u;
  cpu.csr.mcause = NO;
  return cpu.csr.mtvec & ~3u;
}

// DiffTest supplies its own interrupt state. Synchronous exceptions save MIE here.
vaddr_t riscv_trap(word_t cause, vaddr_t epc, word_t tval) {
  word_t status = cpu.csr.mstatus;
  word_t saved_ie = (status & MSTATUS_MIE) << 4;
  (void)tval;
  cpu.csr.mstatus = MSTATUS_MPP | saved_ie;
  return isa_raise_intr(cause, epc);
}

word_t isa_query_intr(void) {
  return INTR_EMPTY;
}
