# 现状 Feature 审计与 no-MMU Linux 出口清单

本文基于 `npc/vsrc/`、`ysyxSoC/`、`npc/csrc/`、`npc/sim/` 与 `nemu/` 源码核查，按 **寄存器、指令集、异常中断、存储器与总线、外设** 五个模块，分别列出**当前已有**与**达成 no-MMU Linux 出口（Checkpoint 4）所需新增/变更**。

---

## 1. 寄存器

### 1.1 现有
- **GPR**：16 个 32-bit 通用寄存器（`x0..x15`，RV32E）；`x0` 恒 0，`x16..x31` 译码报非法、读 0 写忽略（`ysyx_regfile.sv`）。
- **PC**：32-bit 架构 PC（`u_arch_pc`，`IALIGN=32`，复位 `0x2000_0000` MROM 或 `0x3000_0000` Flash）。
- **特权级**：仅 M-mode（无特权级状态寄存器，`mstatus.MPP` 硬连 `2'b11`）。
- **CSR（6 个）**：
  - `mstatus (0x300)`：仅 `MIE(3)`、`MPIE(7)` 可写，`MPP` 硬连 `11`，复位 `0x1800`
  - `mie (0x304)`：仅 `MTIE(7)` 可写
  - `mtvec (0x305)`：Direct mode（`& ~3`）
  - `mepc (0x341)`：`& ~3`（`IALIGN=32`）
  - `mcause (0x342)`：32-bit 可读写
  - `mip (0x344)`：仅硬件驱动的 `MTIP(7)`（只读，CSR 写忽略）

### 1.2 新增 / 变更
- **GPR（Checkpoint 1）**：扩展至 **32 个 32-bit**（`x0..x31`），移除 `ysyx_regfile`/`ysyx_idu`/`ysyx_predecode` 的 RV32E 高位限制。
- **LR/SC Reservation 状态（Checkpoint 2）**：新增单核 `resv_valid_q` + `resv_addr_q[31:2]`（异常/中断/`mret`/`sc.w`/同字写清空）。
- **特权级状态（Checkpoint 3）**：新增 `priv_q ∈ {U=2'b00, M=2'b11}`（复位为 M）。
- **CSR 变更（Checkpoint 3）**：
  - `mstatus (0x300)`：`MPP(12:11)` 改为支持 `00`/`11` 的 WARL；trap 存旧 `priv`，`mret` 恢复 `priv` 并将 `MPP` 置 `00`
  - `mie (0x304)` / `mip (0x344)`：新增 `MSIE(3)` / 硬件驱动 `MSIP(3)`
- **新增 CSR（9 个，共 15 个，Checkpoint 3）**：
  - `mscratch (0x340)`：MRW，32-bit 可读写（`head.S`/`entry.S` 必用）
  - `mtval (0x343)`：MRW，32-bit 可读写（硬件写入故障地址 / 故障指令编码 / 0）
  - `misa (0x301)`：MRW，返回 `0x40101101`（RV32 + `I/M/A/U`），写忽略不 trap
  - `mcounteren (0x306)`、`mstatush (0x310)`：MRW，读恒 0、写忽略
  - `mvendorid (0xf11)`、`marchid (0xf12)`、`mimpid (0xf13)`、`mhartid (0xf14)`：MRO，只读 0，有效写触发 `mcause=2`
- **明确不新增**：`pmpaddr*`/`pmpcfg*`（保持精确 `mcause=2` trap 供 Linux `head.S` 探测捕获）、S-mode / `satp`、`cycle`/`time`/`instret`（M-mode 内核走 CLINT MMIO）。

---

## 2. 指令集清单

### 2.1 现有（47 条，全部受限 `x0..x15`）
- **RV32E 整数算术/逻辑（19 条）**：
  - 立即数（9）：`addi`, `slti`, `sltiu`, `xori`, `ori`, `andi`, `slli`, `srli`, `srai`
  - 寄存器（10）：`add`, `sub`, `sll`, `slt`, `sltu`, `xor`, `srl`, `sra`, `or`, `and`
- **上位立即数与跳转分支（10 条）**：`lui`, `auipc`, `jal`, `jalr`, `beq`, `bne`, `blt`, `bge`, `bltu`, `bgeu`
- **访存（8 条）**：`lb`, `lh`, `lw`, `lbu`, `lhu`, `sb`, `sh`, `sw`
- **内存序（1 条）**：`fence`（NOP）
- **Zicsr（6 条，限 6 个 CSR）**：`csrrw`, `csrrs`, `csrrc`, `csrrwi`, `csrrsi`, `csrrci`
- **系统指令（3 条）**：`ecall`（恒报 cause 11）、`ebreak`（仿真停机约定，非异常）、`mret`（M-only）

### 2.2 新增 / 变更（+21 条 → 共 68 条，全部支持 `x0..x31`）
- **RV32E → RV32I 语义升级（Checkpoint 1）**：
  - 已有 47 条指令全部放开 `x0..x31`；
  - taken branch / `jal` / `jalr` 目标非 4 字节对齐时在源指令触发 `mcause=0` 且不写 `rd`；
  - `ebreak` 在 `--linux-mode` 下改为架构 Breakpoint 异常（`mcause=3`，Checkpoint 3）；
  - `ecall` 按特权级区分 U(`8`)/M(`11`)，`mret` 区分 M/U 权限（Checkpoint 3）；
  - Zicsr 增加 15 CSR、特权级检查与只读 CSR 写保护（Checkpoint 3）。
- **新增 Zifencei（1 条，Checkpoint 1）**：
  - `fence.i`：提交时触发 `redirect` 至 `PC+4`，冲刷 `IFQ` 并丢弃在途取指响应。
- **新增系统指令（1 条，Checkpoint 1）**：
  - `wfi`：单拍架构 NOP。
- **新增 RV32M（8 条，Checkpoint 2）**：
  - 1 拍乘法（4）：`mul`, `mulh`, `mulhsu`, `mulhu`
  - 迭代多拍除法（4）：`div`, `divu`, `rem`, `remu`（含规范除零与 `INT_MIN/-1` 语义）
- **新增 RV32A（11 条，Checkpoint 2）**：
  - Reservation（2）：`lr.w`, `sc.w`（失败 `sc.w` 不发起内存写）
  - 原子 RMW（9）：`amoswap.w`, `amoadd.w`, `amoxor.w`, `amoand.w`, `amoor.w`, `amomin.w`, `amomax.w`, `amominu.w`, `amomaxu`（支持 `aq/rl`）
- **明确不新增**：C / F / D / V 扩展、`sret`、`sfence.vma`。

---

## 3. 异常与中断

### 3.1 现有

- **同步异常**：
  - `1` Instruction Access Fault
  - `2` Illegal Instruction
  - `4 / 6` Load / Store Address Misaligned
  - `5 / 7` Load / Store Access Fault
  - `11` Environment Call from M-mode
  - （均无 `mtval` 写入）
- **异步中断**：
  - `0x80000007` Machine Timer Interrupt（`MTI`，仅按 `mstatus.MIE && mie.MTIE && timer_irq` 门控）
- **未启用**：外部中断 `io_interrupt`（`ysyx_25030087.sv` 断言禁止）。

### 3.2 新增 / 变更

- **新增同步异常**：
  - `0` Instruction Address Misaligned（Checkpoint 1：taken branch/`jal`/`jalr` 源指令精确触发）
  - `3` Breakpoint（Checkpoint 3：`--linux-mode` 下 `ebreak` 触发）
  - `8` Environment Call from U-mode（Checkpoint 3：Linux 用户态系统调用入口）
- **扩展既有异常**：
  - `2` 覆盖只读 CSR 写、U-mode 访问 M CSR 及 U-mode `mret`（Checkpoint 3）
  - `4/6`、`5/7` 覆盖 `lr.w`/`sc.w`/`amo*.w`（Checkpoint 2）
  - 所有异常/中断统一按规范填充 `mtval`（Checkpoint 3）
- **新增/变更异步中断（Checkpoint 3）**：
  - 新增 `0x80000003` Machine Software Interrupt（`MSI`，由 CLINT `msip` 驱动）；
  - M-mode 中断总使能改为 **`(priv == U) || mstatus.MIE`**（U-mode 下无视 `MIE`）。

---

## 4. 存储器与总线连接

### 4.1 现有
- **互联路径**：`IFU / LSU` → `ysyx_axi4_arbiter`（单拍单在途）→ `ysyx_axi4_router`（`0x0200_xxxx` 走本地 CLINT，其余出芯）→ `npc_axi4_guard`（单拍地址/宽度/掩码安检）→ `AXI4Xbar`。
- **已启用存储器**：
  - **SRAM**：`0x0f00_0000`，8 KiB，R/W/X，路径 `xbar → xbar2 → AXI4RAM`（片内 `mem_2048x32`）
  - **MROM**：`0x2000_0000`，4 KiB，R/X，路径 `xbar → xbar2 → AXI4MROM`（DPI `mrom_read`，`--mrom`）
  - **SPI XIP Flash**：`0x3000_0000`，16 MiB，R/X，路径 `xbar → xbar2 → APB → APBSPI → flash.v`（DPI `flash_read`，`--flash`）
  - **PSRAM**：`0x8000_0000`，4 MiB，R/W/X，路径 `xbar → xbar2 → APB → APBPSRAM → psram.v`（DPI `psram_read/write`）
- **未启用存储器**：
  - **SDRAM**：`0xa000_0000`，32 MiB，当前 `sdramUseAXI=false` 挂在 APB，片外颗粒 `sdram.v` 为空桩，`npc_axi4_guard` 显式禁用，NEMU/DiffTest 未映射。

### 4.2 新增 / 变更（Checkpoint 4）
- **启用 32 MiB AXI4 SDRAM（`0xa000_0000..0xa1ff_ffff`, R/W/X）**：
  - `ysyxSoC/src/Top.scala` 将 `Config.sdramUseAXI` 设为 `true`，路径切换为 `xbar → AXI4Delayer (直通) → AXI4SDRAM (sdram_top_axi / sdram_axi_core) → 片外 sdram.v`；
  - 实现 `ysyxSoC/perip/sdram/sdram.v` 颗粒行为级状态机（4 Bank × 8192 Row × 512 Col × 16-bit，BL=2, CL=2）并对接 `npc/csrc/mem.cpp` 的 32 MiB DPI 数组；
  - `npc_axi4_guard.v` 放行 `0xa000_0000` 区间；
  - 仿真端新增 `--sdram` / `--dtb` 预加载至 SDRAM，MROM 放 4 指令跳转 stub（`a0=0, a1=DTB, jr 0xa000_0000`）。~~Linux 内核 `CONFIG_DRAM_BASE=0xa0000000`。~~ v6.12 的 RISC-V 内核由[板级 Kconfig](checkpoint-0-nemu-baseline/spec.md#54-内核initramfs-与-init) 设定 `PAGE_OFFSET`，验证 `_start=0xa0000000`。
  - NEMU 与 DiffTest 同步映射 32 MiB SDRAM。
- **既有 SRAM / MROM / Flash / PSRAM**：全部保持不变，兼容现有 AM 回归。

---

## 5. 外设与板级 IO

### 5.1 现有
- **已启用外设**：
  - **CLINT（`0x0200_0000`，CPU-local）**：仅 `mtime (+0xbff8/+0xbffc)`、`mtimecmp (+0x4000/+0x4004)`，100 MHz 每拍 +1，输出 `timer_irq`；其余偏移（含 `+0x0000`）报 `SLVERR`。
  - **UART16550（`0x1000_0000`，APB）**：仅 1B 对齐访问；写 TX FIFO 时 `uart_tfifo.v` 直接 `$write` 打印；`uart.cpp` 按固定 `--uart-bit-cycles`（默认 16）强校验 TX 波形；`uart_rx` 绑 1；`int_o` 未引出。
  - **SPI Master（`0x1000_1000..0x1000_101b`，APB）**：4B 整字访问，接片外 Flash 与 BitRev。
- **已禁用外设**：GPIO（`0x1000_2000`）、PS/2（`0x1001_1000`）、VGA（`0x2100_0000`）、ChipLink（`hasChipLink=false`）、外部中断 `io_interrupt`。

### 5.2 新增 / 变更
- **CLINT（Checkpoint 3）**：新增 `msip (+0x0000)` 32-bit 寄存器并输出 `sw_irq` 驱动 `mip.MSIP`，同步更新 `timer.cpp`、`difftest.cpp` 与 NEMU。
- **UART16550（Checkpoint 4）**：对齐 `npc/csrc/uart.cpp` 波特率校验（适配 Linux 8250 分频，避免误报 framing error），统一 guard 与 NEMU 的寄存器地址窗口；Linux 使用 `earlycon` + 轮询 `ttyS0`。
- **其余外设**：SPI 保持不变；GPIO / PS/2 / VGA / ChipLink / 外部中断在 Checkpoint 4 保持禁用。

---

## 6. no-MMU Linux 出口验收指标（Checkpoint 4）

| 指标 | 当前基线 | Checkpoint 4 出口目标 |
| --- | --- | --- |
| ISA / 指令数 | `rv32e_zicsr`（47 条，16 GPR） | `rv32ima_zicsr_zifencei` + `wfi`（68 条，32 GPR） |
| 特权级 / CSR | M-only / 6 CSR | M + U / 15 CSR（含 `mscratch`/`mtval`/只读保护） |
| 可用主存 | 8 KiB SRAM + 4 MiB PSRAM | + 32 MiB AXI4 SDRAM（`0xa000_0000`） |
| 中断支持 | CLINT `MTI` | CLINT `MTI` + `MSI`（U-mode 无视 `MIE`） |
| 仿真与 DiffTest | AM `cpu-tests`，ABI `0x534f4317`（23 words） | 保留 AM 回归；新增 `--linux-mode` 与 `--sdram`/`--dtb`；升级 DiffTest ABI 覆盖 32 GPR + 完整 CSR + `priv` + SDRAM |
| 软件验收标准 | 跑通 `am-kernels` | Linux v6.12 NOMMU 启动至 U-mode bFLT `/init`。~~仅用 CLINT 中断总数判定抢占。~~ MTI 总数至少 2 次，其中至少 1 次在两次 `write()` 之间打断 U 态并在原 PC 恢复执行。NPC 与 NEMU 架构状态一致 |

> **后续延伸（Checkpoint 5，不在 Checkpoint 4 出口阻塞项内）**：L1 I-Cache（AXI4 burst refill）、UART RX 注入与 UART IRQ + 极简 PLIC（开放 `io_interrupt`），用于运行交互式 BusyBox `/bin/sh`。
