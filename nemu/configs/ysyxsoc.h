// Standalone RV32IMA, independent of menuconfig and the RV32E DiffTest ABI.
#define CONFIG_YSYXSOC 1
#define CONFIG_YSYXSOC_STANDALONE 1
#define CONFIG_ISA_riscv 1
#define CONFIG_ISA "riscv32"
#define CONFIG_MODE_SYSTEM 1
#define CONFIG_ENGINE_INTERPRETER 1
#define CONFIG_MBASE 0x20000000
#define CONFIG_MSIZE 0x1000
#define CONFIG_PC_RESET_OFFSET 0
#define CONFIG_RT_CHECK 1
