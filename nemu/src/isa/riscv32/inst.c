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

#include "local-include/reg.h"
#include <cpu/cpu.h>
#include <cpu/ifetch.h>
#include <cpu/decode.h>
#include <ftrace.h>
#ifdef CONFIG_YSYXSOC
#include <memory/ysyxsoc.h>
#endif

#define R(i) gpr(i)
#define Mr vaddr_read
#define Mw vaddr_write

enum {
  TYPE_I, TYPE_U, TYPE_S, TYPE_J, TYPE_B, TYPE_R,
  TYPE_CSR, TYPE_N,
};

#define immI() do { *imm = SEXT(BITS(i, 31, 20), 12); } while(0)
#define immU() do { *imm = SEXT(BITS(i, 31, 12), 20) << 12; } while(0)
#define immS() do { *imm = (SEXT(BITS(i, 31, 25), 7) << 5) | BITS(i, 11, 7); } while(0)
#define immJ() do { *imm = (SEXT(BITS(i, 31, 31), 1) << 20) | (BITS(i, 19, 12) << 12) | (BITS(i, 20, 20) << 11) | (BITS(i, 30, 21) << 1); } while(0)
#define immB() do { *imm = (SEXT(BITS(i, 31, 31), 1) << 12) | (BITS(i, 7, 7) << 11) | (BITS(i, 30, 25) << 5) | (BITS(i, 11, 8) << 1); } while(0)

// Check only register fields used by the matched instruction. In particular,
// bits 19:15 of an immediate CSR instruction hold a five-bit constant.
static bool decode_operand(Decode *s, int *rd, word_t *src1, word_t *src2, word_t *imm, int type) {
  uint32_t i = s->isa.inst;
  int rs1 = BITS(i, 19, 15);
  int rs2 = BITS(i, 24, 20);
  *rd = BITS(i, 11, 7);

  bool has_rd = type != TYPE_S && type != TYPE_B && type != TYPE_N;
  bool has_rs2 = type == TYPE_R || type == TYPE_S || type == TYPE_B;
  bool has_rs1 = has_rs2 || type == TYPE_I || (type == TYPE_CSR && !BITS(i, 14, 14));
  int count = ARRLEN(cpu.gpr);
  if ((has_rd && *rd >= count) || (has_rs1 && rs1 >= count) || (has_rs2 && rs2 >= count)) {
    return false;
  }

  if (has_rs1) {
    *src1 = R(rs1);
  }
  if (has_rs2) {
    *src2 = R(rs2);
  }
  switch (type) {
    case TYPE_I:
      immI();
      break;
    case TYPE_U:
      immU();
      break;
    case TYPE_S:
      immS();
      break;
    case TYPE_J:
      immJ();
      break;
    case TYPE_B:
      immB();
      break;
    default: break;
  }
  return true;
}

static word_t *csr_register(word_t addr) {
  switch (addr) {
    case 0x300: return &cpu.csr.mstatus;
    case 0x305: return &cpu.csr.mtvec;
    case 0x341: return &cpu.csr.mepc;
    case 0x342: return &cpu.csr.mcause;
#ifdef CONFIG_YSYXSOC
    case 0x304: return &cpu.csr.mie;
    case 0x344: return &cpu.csr.mip;
#endif
#ifdef CONFIG_YSYXSOC_STANDALONE
    case 0x340: return &cpu.csr.mscratch;
    case 0x343: return &cpu.csr.mtval;
#endif
    default: return NULL;
  }
}

static word_t csr_write_value(word_t addr, word_t value, word_t old) {
  switch (addr) {
#ifdef CONFIG_YSYXSOC_STANDALONE
    case 0x300:
      // Unsupported MPP encodings select U.
      if ((value & MSTATUS_MPP) != MSTATUS_MPP) {
        value &= ~MSTATUS_MPP;
      }
      return value & (MSTATUS_MPP | MSTATUS_MPIE | MSTATUS_MIE);
    case 0x304: return value & (IRQ_MSIP | IRQ_MTIP);
#else
    case 0x300: return (value & 0x88u) | MSTATUS_MPP;
    case 0x304: return value & 0x80u;
#endif
    case 0x305:
    case 0x341: return value & ~3u;
    case 0x344: return old;  // Hardware-owned pending bits.
    default: return value;
  }
}

static void exception(Decode *s, word_t cause, word_t tval) {
  s->dnpc = riscv_trap(cause, s->pc, tval);
#ifdef CONFIG_YSYXSOC_STANDALONE
  s->isa.trapped = true;
#endif
}

static void illegal_instruction(Decode *s) {
#ifdef CONFIG_YSYXSOC
  exception(s, 2, s->isa.inst);
#else
  INV(s->pc);
#endif
}

static void execute_csr(Decode *s, int rd, word_t src1) {
  uint32_t inst = s->isa.inst;
  word_t addr = BITS(inst, 31, 20);
  word_t rs1 = BITS(inst, 19, 15);
  word_t operand = BITS(inst, 14, 14) ? rs1 : src1;
  enum { CSR_WRITE = 1, CSR_SET, CSR_CLEAR };
  int op = BITS(inst, 13, 12);
  bool write = op == CSR_WRITE || rs1 != 0;
#ifdef CONFIG_YSYXSOC_STANDALONE
  if (BITS(addr, 9, 8) > cpu.priv || (write && BITS(addr, 11, 10) == 3)) {
    illegal_instruction(s);
    return;
  }
  // Constant CSRs need no backing storage. Legal writes are ignored.
  switch (addr) {
    case 0x301:  // misa: RV32IMAU
      R(rd) = 0x40101101u;
      return;
    case 0x306:  // mcounteren
    case 0x310:  // mstatush
    case 0xf11:  // mvendorid
    case 0xf12:  // marchid
    case 0xf13:  // mimpid
    case 0xf14:  // mhartid
      R(rd) = 0;
      return;
  }
#endif
  word_t *reg = csr_register(addr);
  if (!reg) {
    illegal_instruction(s);
    return;
  }

  word_t old = *reg;
  if (write) {
    word_t value = operand;
    if (op == CSR_SET) {
      value = old | operand;
    } else if (op == CSR_CLEAR) {
      value = old & ~operand;
    }
    *reg = csr_write_value(addr, value, old);
  }
  R(rd) = old;
}

static bool check_access(Decode *s, vaddr_t addr, int len, bool store) {
#ifdef CONFIG_YSYXSOC
  if (addr & (len - 1)) {
    exception(s, store ? 6 : 4, addr);
    return false;
  }
  bool mapped = store ? soc_memory_writable(addr, len) : soc_memory_span(addr, len);
  if (!mapped && !soc_device_access(addr, len, store)) {
    exception(s, store ? 7 : 5, addr);
    return false;
  }
#endif
  return true;
}

static void load(Decode *s, int rd, vaddr_t addr, int len, bool sign_extend) {
  if (!check_access(s, addr, len, false)) {
    return;
  }
  word_t value = Mr(addr, len);
  if (sign_extend && len == 1) {
    value = SEXT(value, 8);
  } else if (sign_extend && len == 2) {
    value = SEXT(value, 16);
  }
  R(rd) = value;
}

static void write_memory(vaddr_t addr, int len, word_t value) {
  Mw(addr, len, value);
#ifdef CONFIG_YSYXSOC_STANDALONE
  if (cpu.reservation_addr == (addr >> 2)) {
    cpu.reservation_valid = false;
  }
#endif
}

static void store(Decode *s, vaddr_t addr, int len, word_t value) {
  if (check_access(s, addr, len, true)) {
    write_memory(addr, len, value);
  }
}

#ifdef CONFIG_YSYXSOC_STANDALONE
static void load_reserved(Decode *s, int rd, vaddr_t addr) {
  if (!check_access(s, addr, 4, false)) {
    return;
  }
  R(rd) = Mr(addr, 4);
  cpu.reservation_addr = addr >> 2;
  cpu.reservation_valid = true;
}

static void store_conditional(Decode *s, int rd, vaddr_t addr, word_t value) {
  bool reserved = cpu.reservation_valid && cpu.reservation_addr == (addr >> 2);
  cpu.reservation_valid = false;
  if (addr & 3) {
    exception(s, 6, addr);
  } else if (!reserved) {
    R(rd) = 1;
  } else if (check_access(s, addr, 4, true)) {
    Mw(addr, 4, value);
    R(rd) = 0;
  }
}

enum { SWAP, ADD, XOR, AND, OR, MIN_SIGNED, MAX_SIGNED, MIN_UNSIGNED, MAX_UNSIGNED };

static word_t amo_result(int op, word_t old, word_t value) {
  switch (op) {
    case SWAP: return value;
    case ADD: return old + value;
    case XOR: return old ^ value;
    case AND: return old & value;
    case OR: return old | value;
    case MIN_SIGNED: return (int32_t)old < (int32_t)value ? old : value;
    case MAX_SIGNED: return (int32_t)old > (int32_t)value ? old : value;
    case MIN_UNSIGNED: return old < value ? old : value;
    case MAX_UNSIGNED: return old > value ? old : value;
    default: abort();
  }
}

static void amo(Decode *s, int rd, vaddr_t addr, word_t value, int op) {
  // Validate both halves before the read. Either failure is a store/AMO fault.
  if (!check_access(s, addr, 4, true)) {
    return;
  }
  if (!soc_memory_span(addr, 4) && !soc_device_access(addr, 4, false)) {
    exception(s, 7, addr);
    return;
  }
  word_t old = Mr(addr, 4);
  write_memory(addr, 4, amo_result(op, old, value));
  R(rd) = old;
}
#endif

static void machine_return(Decode *s) {
  word_t status = cpu.csr.mstatus;
  word_t restored_ie = (status & MSTATUS_MPIE) >> 4;
#ifdef CONFIG_YSYXSOC_STANDALONE
  if (cpu.priv != PRIV_M) {
    illegal_instruction(s);
    return;
  }
  cpu.priv = BITS(status, 12, 11);
  cpu.reservation_valid = false;
  cpu.csr.mstatus = MSTATUS_MPIE | restored_ie;
#else
  cpu.csr.mstatus = MSTATUS_MPP | MSTATUS_MPIE | restored_ie;
#endif
  s->dnpc = cpu.csr.mepc & ~3u;
}

static void jump(Decode *s, int rd, vaddr_t target) {
#ifdef CONFIG_YSYXSOC_STANDALONE
  if (target & 3) {
    exception(s, 0, target);
    return;
  }
#endif
  s->dnpc = target;
  if (rd != 0) {
    R(rd) = s->snpc;
  }
#ifdef CONFIG_FTRACE
  int rs1 = BITS(s->isa.inst, 19, 15);
  bool indirect = BITS(s->isa.inst, 6, 0) == 0x67;
  if (rd == 1 || (indirect && rd == 0 && rs1 == 0)) {
    ftrace_call(s->pc, target);
  } else if (indirect && rd == 0 && rs1 == 1) {
    ftrace_ret(s->pc, target);
  }
#endif
}

static void branch(Decode *s, word_t offset, bool taken) {
  if (taken) {
    jump(s, 0, s->pc + offset);
  }
}

// Widen before signed division so INT32_MIN / -1 is representable on the host.
static word_t signed_div(int32_t dividend, int32_t divisor) {
  return divisor == 0 ? UINT32_MAX : (word_t)((int64_t)dividend / divisor);
}

static word_t signed_rem(int32_t dividend, int32_t divisor) {
  return divisor == 0 ? dividend : (int64_t)dividend % divisor;
}

static int decode_exec(Decode *s) {
  s->dnpc = s->snpc;

#define INSTPAT_INST(s) ((s)->isa.inst)
#define INSTPAT_MATCH(s, name, type, ... /* execute body */ ) { \
  int rd = 0; \
  word_t src1 = 0, src2 = 0, imm = 0; \
  if (!decode_operand(s, &rd, &src1, &src2, &imm, concat(TYPE_, type))) { \
    illegal_instruction(s); \
    return 0; \
  } \
  __VA_ARGS__ ; \
}

  INSTPAT_START();
  // RISCV32I
  INSTPAT("??????? ????? ????? ??? ????? 01101 11", lui    , U, R(rd) = imm); // Load upper immediate (origin)
  INSTPAT("??????? ????? ????? ??? ????? 00101 11", auipc  , U, R(rd) = s->pc + imm); // Add upper immediate to pc (origin)
  INSTPAT("??????? ????? ????? 000 ????? 00000 11", lb     , I, load(s, rd, src1 + imm, 1, true));
  INSTPAT("??????? ????? ????? 001 ????? 00000 11", lh     , I, load(s, rd, src1 + imm, 2, true));
  INSTPAT("??????? ????? ????? 010 ????? 00000 11", lw     , I, load(s, rd, src1 + imm, 4, false));
  INSTPAT("??????? ????? ????? 100 ????? 00000 11", lbu    , I, load(s, rd, src1 + imm, 1, false));
  INSTPAT("??????? ????? ????? 101 ????? 00000 11", lhu    , I, load(s, rd, src1 + imm, 2, false));
  INSTPAT("??????? ????? ????? 000 ????? 00100 11", addi   , I, R(rd) = src1 + imm); // Add immediate
  INSTPAT("??????? ????? ????? 010 ????? 00100 11", slti   , I, R(rd) = ((int32_t)src1 < (int32_t)imm) ? 1 : 0);   // >>> PROBLEM
  INSTPAT("??????? ????? ????? 011 ????? 00100 11", sltiu  , I, R(rd) = (src1 < imm) ? 1 : 0); 
  INSTPAT("??????? ????? ????? 100 ????? 00100 11", xori   , I, R(rd) = src1 ^ SEXT(imm, 32));
  INSTPAT("??????? ????? ????? 110 ????? 00100 11", ori    , I, R(rd) = src1 | SEXT(imm, 32));
  INSTPAT("??????? ????? ????? 111 ????? 00100 11", andi   , I, R(rd) = src1 & SEXT(imm, 32));
  INSTPAT("0000000 ????? ????? 001 ????? 00100 11", slli   , I, R(rd) = src1 << BITS(imm, 5, 0));
  INSTPAT("0000000 ????? ????? 101 ????? 00100 11", srli   , I, R(rd) = src1 >> BITS(imm, 5, 0));
  INSTPAT("0100000 ????? ????? 101 ????? 00100 11", srai   , I, R(rd) = (int32_t)src1 >> BITS(imm, 5, 0));
  INSTPAT("??????? ????? ????? 000 ????? 11001 11", jalr   , I, jump(s, rd, (src1 + imm) & ~1u));
  INSTPAT("??????? ????? ????? 000 ????? 01000 11", sb     , S, store(s, src1 + imm, 1, src2)); // Store byte (origin)
  INSTPAT("??????? ????? ????? 001 ????? 01000 11", sh     , S, store(s, src1 + imm, 2, src2));
  INSTPAT("??????? ????? ????? 010 ????? 01000 11", sw     , S, store(s, src1 + imm, 4, src2)); // Store word
  INSTPAT("??????? ????? ????? ??? ????? 11011 11", jal    , J, jump(s, rd, s->pc + imm));
  INSTPAT("??????? ????? ????? 000 ????? 11000 11", beq    , B, branch(s, imm, src1 == src2)); // Branch when equal
  INSTPAT("??????? ????? ????? 001 ????? 11000 11", bne    , B, branch(s, imm, src1 != src2)); // Branch when not equal
  INSTPAT("??????? ????? ????? 100 ????? 11000 11", blt    , B, branch(s, imm, (int32_t)src1 < (int32_t)src2));
  INSTPAT("??????? ????? ????? 101 ????? 11000 11", bge    , B, branch(s, imm, (int32_t)src1 >= (int32_t)src2));
  INSTPAT("??????? ????? ????? 110 ????? 11000 11", bltu   , B, branch(s, imm, src1 < src2));
  INSTPAT("??????? ????? ????? 111 ????? 11000 11", bgeu   , B, branch(s, imm, src1 >= src2));
  INSTPAT("0000000 ????? ????? 000 ????? 01100 11", add    , R, R(rd) = src1 + src2);
  INSTPAT("0100000 ????? ????? 000 ????? 01100 11", sub    , R, R(rd) = src1 - src2);
  INSTPAT("0000000 ????? ????? 001 ????? 01100 11", sll    , R, R(rd) = src1 << BITS(src2, 4, 0));
  INSTPAT("0000000 ????? ????? 010 ????? 01100 11", slt    , R, R(rd) = ((int32_t)src1 < (int32_t)src2));
  INSTPAT("0000000 ????? ????? 011 ????? 01100 11", sltu   , R, R(rd) = (src1 < src2));
  INSTPAT("0000000 ????? ????? 100 ????? 01100 11", xor    , R, R(rd) = src1 ^ src2);
  INSTPAT("0000000 ????? ????? 101 ????? 01100 11", srl    , R, R(rd) = src1 >> BITS(src2, 4, 0));
  INSTPAT("0100000 ????? ????? 101 ????? 01100 11", sra    , R, R(rd) = (int)src1 >> BITS(src2, 4, 0));
  INSTPAT("0000000 ????? ????? 110 ????? 01100 11", or     , R, R(rd) = src1 | src2);
  INSTPAT("0000000 ????? ????? 111 ????? 01100 11", and    , R, R(rd) = src1 & src2);

  //RISCV32M
  INSTPAT("0000001 ????? ????? 000 ????? 01100 11", mul    , R, R(rd) = src1 * src2);
  INSTPAT("0000001 ????? ????? 001 ????? 01100 11", mulh   , R, R(rd) = BITS(SEXT((int64_t)(int32_t)src1 * (int64_t)(int32_t)src2, 64), 63, 32)); // HERE DIFFICULT
  INSTPAT("0000001 ????? ????? 010 ????? 01100 11", mulhsu , R, R(rd) = BITS(SEXT(((int64_t)(int32_t)src1 * (uint64_t)src2), 64), 63, 32));
  INSTPAT("0000001 ????? ????? 011 ????? 01100 11", mulhu  , R, R(rd) = BITS(SEXT(((uint64_t)src1 * (uint64_t)src2), 64), 63, 32));
  INSTPAT("0000001 ????? ????? 100 ????? 01100 11", div    , R, R(rd) = signed_div(src1, src2));
  INSTPAT("0000001 ????? ????? 101 ????? 01100 11", divu   , R, R(rd) = src2 == 0 ? UINT32_MAX : src1 / src2);
  INSTPAT("0000001 ????? ????? 110 ????? 01100 11", rem    , R, R(rd) = signed_rem(src1, src2));
  INSTPAT("0000001 ????? ????? 111 ????? 01100 11", remu   , R, R(rd) = src2 == 0 ? src1 : src1 % src2);

#ifdef CONFIG_YSYXSOC_STANDALONE
  // RV32A. The single hart executes in order for all aq/rl combinations.
  INSTPAT("00010?? 00000 ????? 010 ????? 01011 11", lr_w     , R, load_reserved(s, rd, src1));
  INSTPAT("00011?? ????? ????? 010 ????? 01011 11", sc_w     , R, store_conditional(s, rd, src1, src2));
  INSTPAT("00001?? ????? ????? 010 ????? 01011 11", amoswap  , R, amo(s, rd, src1, src2, SWAP));
  INSTPAT("00000?? ????? ????? 010 ????? 01011 11", amoadd   , R, amo(s, rd, src1, src2, ADD));
  INSTPAT("00100?? ????? ????? 010 ????? 01011 11", amoxor   , R, amo(s, rd, src1, src2, XOR));
  INSTPAT("01100?? ????? ????? 010 ????? 01011 11", amoand   , R, amo(s, rd, src1, src2, AND));
  INSTPAT("01000?? ????? ????? 010 ????? 01011 11", amoor    , R, amo(s, rd, src1, src2, OR));
  INSTPAT("10000?? ????? ????? 010 ????? 01011 11", amomin   , R, amo(s, rd, src1, src2, MIN_SIGNED));
  INSTPAT("10100?? ????? ????? 010 ????? 01011 11", amomax   , R, amo(s, rd, src1, src2, MAX_SIGNED));
  INSTPAT("11000?? ????? ????? 010 ????? 01011 11", amominu  , R, amo(s, rd, src1, src2, MIN_UNSIGNED));
  INSTPAT("11100?? ????? ????? 010 ????? 01011 11", amomaxu  , R, amo(s, rd, src1, src2, MAX_UNSIGNED));
#endif

  // Zicsr. funct3 000 and 100 are not CSR operations.
  INSTPAT("??????? ????? ????? ?01 ????? 11100 11", csrrw  , CSR, execute_csr(s, rd, src1));
  INSTPAT("??????? ????? ????? ?10 ????? 11100 11", csrrs  , CSR, execute_csr(s, rd, src1));
  INSTPAT("??????? ????? ????? ?11 ????? 11100 11", csrrc  , CSR, execute_csr(s, rd, src1));
  INSTPAT("??????? ????? ????? 000 ????? 00011 11", fence  , N, (void)0);

  INSTPAT("0011000 00010 00000 000 00000 11100 11", mret   , N, machine_return(s));
#ifdef CONFIG_YSYXSOC_STANDALONE
  INSTPAT("??????? ????? ????? 001 ????? 00011 11", fence_i, N, (void)0);
  INSTPAT("0001000 00101 00000 000 00000 11100 11", wfi    , N, (void)0);
  INSTPAT("0000000 00000 00000 000 00000 11100 11", ecall  , N, exception(s, cpu.priv == PRIV_U ? 8 : 11, 0));
  INSTPAT("0000000 00001 00000 000 00000 11100 11", ebreak , N, exception(s, 3, s->pc));
#else
  INSTPAT("0000000 00000 00000 000 00000 11100 11", ecall  , N, exception(s, 11, 0));
  INSTPAT("0000000 00001 00000 000 00000 11100 11", ebreak , N, NEMUTRAP(s->pc, R(10)));
#endif
  INSTPAT("??????? ????? ????? ??? ????? ????? ??", inv    , N, illegal_instruction(s));
  INSTPAT_END();

  R(0) = 0; // reset $zero to 0

  return 0;
}

int isa_exec_once(Decode *s) {
#ifdef CONFIG_YSYXSOC
  if (s->pc & 3) {
    exception(s, 0, s->pc);
    return 0;
  }
  if (!soc_memory_span(s->pc, 4)) {
    exception(s, 1, s->pc);
    return 0;
  }
#endif
  s->isa.inst = inst_fetch(&s->snpc, 4);
  return decode_exec(s);
}
