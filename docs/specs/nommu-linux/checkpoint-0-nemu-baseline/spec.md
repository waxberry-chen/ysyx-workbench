# Checkpoint 0 Spec：NEMU 缺陷修复与独立 no-MMU Linux 黄金基线

## 1. 目标与 Non-goals

### 目标
1. **修复 NEMU 现有隐藏 Bug**：解决 `nemu/src/isa/riscv32/inst.c` 与 `system/intr.c` 中会直接破坏 Linux 启动或 DiffTest 的 4 类 P0 缺陷。
2. **建立独立可启动 Linux 的 NEMU SoC 模拟器（`nemu-ysyxsoc`）**：完整实现目标 `RV32IMA_Zicsr_Zifencei` + `WFI` + M/U 双特权级 + 目标 CSR 组 + 本地自治外设（32 MiB SDRAM + CLINT + 16550 UART），可在数秒内独立运行 RV32 no-MMU Linux。
3. **冻结软件黄金镜像套件**：产出可复现构建的 Linux v6.12 LTS `Image`（内置最小 initramfs，含 bFLT `/init`）、`board.dtb` 与 MROM 极简跳转 stub，并记录完整启动指令数与关键里程碑 PC/日志，作为 Checkpoint 1~4 的黄金基准。

### Non-goals

- **不改动 `npc/vsrc/`、`ysyxSoC/` 或既有 DiffTest ABI（`0x534f4317`）**：仅规整构建脚本与产物命名（原 `scripts/ysyxsoc.mk` → `scripts/ysyxsoc-ref.mk`，产出 `nemu-ysyxsoc-ref.so`），Checkpoint 0 期间既有 NPC RV32E 全量 DiffTest 回归必须保持原样绿灯。
- **不实现** C/F/D/V 扩展、S-mode、Sv32 MMU、PMP、PLIC 或 UART RX 中断。
- **不向 SoC 地址空间引入自定义“仿真停机 MMIO 设备”**：独立运行器通过 CLI 选项（`--max-insts` / 串口退出匹配串）控制退出，保持硬件地址图纯粹。

---

## 2. 接口增删表

遵循 [开发约定](../../../workflow/README.md) 第 2 节：

| 类别 | 变更类型 | 目标路径 / 符号 | 说明 |
| --- | --- | --- | --- |
| NEMU DiffTest 脚本与产物 | **重命名** | `nemu/scripts/ysyxsoc.mk` → `nemu/scripts/ysyxsoc-ref.mk`<br>`nemu/build/ysyxsoc/nemu-ref.so` → `nemu/build/ysyxsoc-ref/nemu-ysyxsoc-ref.so` | 与既有配置文件 `nemu/configs/ysyxsoc-ref.h` 命名对称；同步更新 `npc/Makefile`（`NEMU_REF` 与 `soc-ref` 目标）及 `docs/workflow/README.md` |
| NEMU 独立模拟器脚本与产物 | **新增** | `nemu/scripts/ysyxsoc.mk`、`nemu/configs/ysyxsoc.h` → `nemu/build/ysyxsoc/nemu-ysyxsoc` | 构建独立可执行模拟器 `nemu-ysyxsoc`，不依赖 `menuconfig` 与 `.config` |
| NEMU 源码 | **修改** | `nemu/src/isa/riscv32/inst.c`、`system/intr.c`、`include/isa-def.h` | 修复 P0 缺陷；按宏隔离新增 RV32A / Zifencei / WFI / M+U / 新 CSR，确保 `ysyxsoc-ref.mk` 编译行为不变 |
| NEMU 独立平台 | **新增** | `nemu/src/platform/ysyxsoc.c`（或等价独立入口） | 自治型 32 MiB SDRAM、4 KiB MROM、CLINT（`msip/mtimecmp/mtime`）、16550 UART 寄存器模型与 CLI（`--mrom`、`--sdram`、`--dtb`、`--dtb-addr`、`--max-insts`、`--exit-on-str`） |
| 既有 DiffTest ABI | **无变更** | `SOC_REF_ABI = 0x534f4317` | 保持 23-word 布局与 RV32E 契约不变，留到 Checkpoint 1 与 NPC 同步升级 |
| 软件构建资产 | **新增** | `docs/specs/nommu-linux/checkpoint-0-nemu-baseline/` 或指定工作目录中的 `board.dts`、`linux.config`、`mrom_stub.S`、`init.c`（构建产物二进制不入库） | 源码化、可复现；镜像与内核源码树不提交进 Git |

> **收敛约定**：待 Checkpoint 1~3 将 `nemu-ysyxsoc-ref.so` 与 NPC 同步演进到完整 `RV32IMA + M/U` 后，删去 Checkpoint 0 期间用于隔离新旧 ISA 的过渡宏，保持 `ysyxsoc.mk`（独立模拟器）与 `ysyxsoc-ref.mk`（DiffTest 参考库）共用同一份干净的 ISA/CSR 内核。

---

## 3. NEMU 既有 P0 缺陷修复清单（全局生效）

以下 4 处缺陷存在于当前主干 [nemu/src/isa/riscv32/inst.c](../../../../nemu/src/isa/riscv32/inst.c)，Checkpoint 0 首步修复并补单测：

1. **寄存器形态 CSR 指令地址被符号扩展**（`inst.c:34, 47, 181-183`）
   - 现状：`csrrw`/`csrrs`/`csrrc` 走 `TYPE_I`，`immI()` 将 12-bit CSR 地址符号扩展，导致 `mhartid (0xf14)` 变成 `0xffff_ff14` 触发 `assert(0)`。
   - 修复：全部 6 条 Zicsr 指令统一用无符号 `BITS(s->isa.inst, 31, 20)` 提取 12-bit CSR 地址。
2. **`srl` 移位量未掩码**（`inst.c:164`）
   - 现状：`R(rd) = src1 >> src2`，当 `src2 >= 32` 时为 C 未定义行为。
   - 修复：改为 `src1 >> BITS(src2, 4, 0)`。
3. **`div / divu / rem / remu` 缺少除零与溢出处理**（`inst.c:174-177`）
   - 现状：直接执行 C `/`、`%`，除零或 `0x80000000 / -1` 触发 host `SIGFPE`。
   - 修复（严格按 RISC-V RV32M 规范，不触发 trap）：
     - `div(a, 0) = 0xffffffff`；`div(INT32_MIN, -1) = INT32_MIN`
     - `divu(a, 0) = 0xffffffff`
     - `rem(a, 0) = a`；`rem(INT32_MIN, -1) = 0`
     - `remu(a, 0) = a`
4. **非法指令 / 未知 CSR 必须走精确异常而非 `assert(0)` / `INV()`**（`inst.c:68, 82, 192, 200-237`、`system/intr.c:22`）
   - 现状：未知 CSR 或非法编码会中止 NEMU；Linux `head.S` 会主动探测 `pmpaddr0`/`pmpcfg0` 并依赖临时 `mtvec` 捕获 `mcause = 2` 非法指令异常。
   - 修复：在 SoC 模式下，所有未译码指令、未知 CSR、对只读 CSR 的有效写、特权级不足的指令/CSR 访问均进入精确 trap（`mcause = 2`，记录 `mtval`，不修改任何 GPR/CSR/内存）；同时 `isa_raise_intr()` 写入 `mepc = epc & ~3u`（`IALIGN=32`）。

---

## 4. 目标 ISA、特权级与 CSR 精确语义（Checkpoint 0~3 共享冻结契约）

本节定义 NEMU（Checkpoint 0）与后续 NPC RTL（Checkpoint 1~3）共同遵守的架构契约，避免双方语义漂移。

### 4.1 指令集契约（`RV32IMA_Zicsr_Zifencei` + `WFI`）

- **RV32I**：32 个 GPR（`x0..x31`，`x0` 恒 0）。分支/JAL/JALR 若 taken 且目标 `target[1:0] != 2'b00`（`IALIGN=32`），在跳转指令自身触发 **Instruction Address Misaligned (`mcause = 0`, `mtval = target`)**，且不写 `rd`。
- **RV32M**：`mul` / `mulh` / `mulhsu` / `mulhu` / `div` / `divu` / `rem` / `remu`（遵守 §3 除零与溢出定义）。
- **RV32A（单核）**：
  - `lr.w`（`funct5=5'b00010`, `funct3=3'b010`, `rs2=0`）：地址必须 4 字节对齐（否则 `mcause=4, mtval=addr`）；读 32-bit 写 `rd`，设置 `reservation_valid = 1`、`reservation_addr = addr[31:2]`。
  - `sc.w`（`funct5=5'b00011`, `funct3=3'b010`）：地址必须 4 字节对齐（否则 `mcause=6, mtval=addr`）。若 `reservation_valid && reservation_addr == addr[31:2]`，写入 `rs2` 到内存且 `rd = 0`；否则**不发起内存写**且 `rd = 1`。无论成功与否，执行完成即清除 `reservation_valid = 0`。
  - 9 条 `amo*.w`（`amoswap` / `amoadd` / `amoxor` / `amoand` / `amoor` / `amomin` / `amomax` / `amominu` / `amomaxu`，`funct3=3'b010`）：地址必须 4 字节对齐（否则 `mcause=6, mtval=addr`）；原子执行 `old = mem[addr]; mem[addr] = op(old, rs2); rd = old`。访问错误时，读阶段失败报 `mcause=5`（Load Access Fault）或统一按规范 Store/AMO Access Fault (`mcause=7`)——**本工程约定：AMO 任一阶段访存错误统一报 Store/AMO Access Fault (`mcause=7`, `mtval=addr`)**，NEMU 与 NPC 保持一致。
  - **Reservation 失效条件**（单核确定性规则）：任何异常/中断入口、`mret`、任意 `sc.w`（成败均清）、或对 `reservation_addr` 同字的普通 `sb/sh/sw`/`amo*.w` 写入，均清除 `reservation_valid`。
  - `aq` / `rl` 位在单核严格顺序流水线上合法接受（不额外 trap）。
- **`fence` / `fence.i`**：`opcode=7'h0f, funct3=0`（`fence`）与 `funct3=1`（`fence.i`）均为合法指令；NEMU 中作为序列化 NOP 执行。
- **`wfi`**（`32'h10500073`）：在 M-mode（及 `mstatus.TW=0` 时的 U-mode）为合法指令；在独立 NEMU 中若无 pending 中断可直接推进时钟到下次 `mtime >= mtimecmp` 或退化为 NOP（避免空闲死等），在 DiffTest 模式下与 NPC 一致按单拍 NOP 提交。
- **`ebreak`**（`32'h00100073`）：在独立 Linux 模式下走架构 Breakpoint 异常（`mcause=3, mtval=pc`）。

### 4.2 特权级与中断契约（M + U）

- 内部状态 `priv` ∈ `{PRIV_U = 0, PRIV_M = 3}`，复位为 `PRIV_M`。
- **Trap 进入（异常或中断）**：
  - `mepc <= epc & ~3u`（同步异常为触发指令 PC；异步中断为下一条待执行指令 PC）
  - `mcause <= cause`
  - `mtval <= tval`（见 §4.4）
  - `mstatus.MPP <= priv`，`mstatus.MPIE <= mstatus.MIE`，`mstatus.MIE <= 0`
  - `priv <= PRIV_M`，`pc <= mtvec & ~3u`
- **`mret`**：
  - U-mode 执行 `mret` 触发 Illegal Instruction (`mcause = 2`)。
  - M-mode 执行：`priv <= mstatus.MPP`（仅允许 `00` 或 `11`），`mstatus.MIE <= mstatus.MPIE`，`mstatus.MPIE <= 1`，`mstatus.MPP <= PRIV_U (2'b00)`，`pc <= mepc & ~3u`。
- **`ecall`**：
  - `priv == PRIV_U` → `mcause = 8, mtval = 0`
  - `priv == PRIV_M` → `mcause = 11, mtval = 0`
- **M-mode 中断使能规则（关键）**：
  - `m_global_ie = (priv == PRIV_U) || mstatus.MIE`
  - 挂起集合 `pending = mie & mip`
  - 当 `m_global_ie && (pending != 0)` 时响应最高优先级中断（优先级：`MEI (11) > MSI (3) > MTI (7)`；Checkpoint 0 先启用 `MSI (3)` 与 `MTI (7)`，cause 分别为 `0x80000003` 与 `0x80000007`）。

### 4.3 CSR 寄存器清单与访问控制

> **通用检查规则**：
>
> 1. 特权级检查：`csr_addr[9:8] > priv` → Illegal Instruction (`mcause = 2`)。
> 2. 写判定：沿用 Zicsr 编码规则，`is_write = (funct3[1:0] == 2'b01) || (rs1_or_zimm != 0)`。
> 3. 只读检查：`is_write && (csr_addr[11:10] == 2'b11)` → Illegal Instruction (`mcause = 2`)。
> 4. 未实现 CSR → Illegal Instruction (`mcause = 2`)。

| CSR | 地址 | 权限 | 复位值 | 语义 / WARL 掩码 |
| --- | --- | --- | --- | --- |
| `mstatus` | `0x300` | MRW | `0x00001800` | 可写位：`MIE(3)`、`MPIE(7)`、`MPP(12:11)`；若写入 `MPP` 为 `01`/`10`（不支持 S/保留），WARL 规范化为 `00` (U) 或保持原值——**本工程约定：写入非 `00`/`11` 时保持原 `MPP`（或映射为 `00`，NEMU/NPC 必须一致；约定统一映射为 `00`）**；其余位恒 0 |
| `misa` | `0x301` | MRW | `0x40101101` | MXL=1 (RV32, bit 30), `I(8)`, `M(12)`, `A(0)`, `U(20)`；写忽略（合法不 trap） |
| `mie` | `0x304` | MRW | `0x00000000` | 可写位：`MSIE(3)`、`MTIE(7)`（Checkpoint 5 再开放 `MEIE(11)`）；其余位读 0 写忽略 |
| `mtvec` | `0x305` | MRW | `0x00000000` | Direct mode only：`wdata & 0xffff_fffc` |
| `mcounteren` | `0x306` | MRW | `0x00000000` | 写忽略、读恒 0（不向 U-mode 开放未实现 counter） |
| `mstatush` | `0x310` | MRW | `0x00000000` | 写忽略、读恒 0（小端） |
| `mscratch` | `0x340` | MRW | `0x00000000` | 全 32 位可读写 |
| `mepc` | `0x341` | MRW | `0x00000000` | `IALIGN=32`：`wdata & 0xffff_fffc` |
| `mcause` | `0x342` | MRW | `0x00000000` | 全 32 位可读写 |
| `mtval` | `0x343` | MRW | `0x00000000` | 全 32 位可读写 |
| `mip` | `0x344` | MRW | 硬件驱动 | `MSIP(3)` 由 CLINT `msip` 驱动、`MTIP(7)` 由 CLINT `mtime >= mtimecmp` 驱动；CSR 写全部忽略且不 trap |
| `mvendorid` | `0xf11` | MRO | `0x00000000` | 只读 0（有效写 trap） |
| `marchid` | `0xf12` | MRO | `0x00000000` | 只读 0（有效写 trap） |
| `mimpid` | `0xf13` | MRO | `0x00000000` | 只读 0（有效写 trap） |
| `mhartid` | `0xf14` | MRO | `0x00000000` | 只读 0（有效写 trap） |

### 4.4 `mtval` 填充规则
- Instruction Address Misaligned (`0`) / Fetch Access Fault (`1`)：故障目标/取指地址。
- Illegal Instruction (`2`)：故障指令的 32-bit 编码（取指故障优先于非法指令）。
- Breakpoint (`3`)：当前 `ebreak` 指令 PC。
- Load/Store/AMO Address Misaligned (`4`/`6`) / Access Fault (`5`/`7`)：故障有效访存地址 `addr`。
- `ecall` (`8`/`11`) 与所有中断 (`0x80000003`/`0x80000007`)：`0`。

---

## 5. 独立 NEMU SoC 平台与冻结软件镜像规格

### 5.1 独立 NEMU SoC 内存与外设模型（`nemu-ysyxsoc`）
- **MROM**：`0x2000_0000`, 4 KiB，只读，复位 `PC = 0x2000_0000`，由 `--mrom` 加载。
- **SDRAM**：`0xa000_0000`, 32 MiB，R/W/X，由 `--sdram` 加载内核镜像至 `0xa000_0000`，`--dtb` 加载 DTB 至 `--dtb-addr`（默认 `0xa1f0_0000`）。
- **CLINT（`0x0200_0000`）**：
  - `+0x0000` (`msip`)：bit 0 可读写，直接驱动 `mip.MSIP`。
  - `+0x4000/+0x4004` (`mtimecmp` lo/hi)：复位为 `0xffff_ffff_ffff_ffff`。
  - `+0xbff8/+0xbffc` (`mtime` lo/hi)：每执行 1 条指令递增 `N`（默认 `N=1` 或可配置 divider，建议 `N=1` 与 100 MHz timebase 对齐），`mtime >= mtimecmp` 驱动 `mip.MTIP`。
- **UART 16550（`0x1000_0000..0x1000_0007`，1B 访问）**：
  - 写 `+0 (THR)` 且 `LCR[7] == 0`：输出字节到 `stdout` 并 `fflush`；
  - 读 `+5 (LSR)`：恒返回 `0x60`（`THRE | TEMT`，发送缓冲区立即可写，无 RX 数据）；
  - `IER/IIR/FCR/LCR/MCR/MSR/SCR` 及 `DLL/DLM`（`LCR[7]==1`）正常保持寄存器值，支持 8250 驱动初始化探测。

### 5.2 MROM 极简跳转 Stub（`mrom_stub.S`）

```asm
.section .text.start
.globl _start
_start:
    li   a0, 0           # hartid = 0
    li   a1, 0xa1f00000  # DTB 物理地址（8 字节对齐）
    li   t0, 0xa0000000  # Linux Image 入口
    jr   t0
```

### 5.3 设备树关键节点（`board.dts`）
- `/cpus/timebase-frequency = <100000000>;`
- `cpu@0`：`compatible = "riscv"; riscv,isa = "rv32ima_zicsr_zifencei"; riscv,isa-base = "rv32i"; riscv,isa-extensions = "i", "m", "a", "zicsr", "zifencei";` + `cpu0_intc`（`compatible = "riscv,cpu-intc"; #interrupt-cells = <1>;`）
- `memory@a0000000`：`reg = <0xa0000000 0x02000000>;`
- `clint@2000000`：`compatible = "riscv,clint0"; reg = <0x02000000 0x00010000>; interrupts-extended = <&cpu0_intc 3 &cpu0_intc 7>;`
- `serial@10000000`：`compatible = "ns16550a"; reg = <0x10000000 0x100>; reg-shift = <0>; reg-io-width = <1>; clock-frequency = <100000000>;`（Phase 1 不写 `interrupts`，走轮询模式）
- `chosen`：`bootargs = "earlycon=uart8250,mmio,0x10000000 console=ttyS0,115200n8 lpj=500000 rdinit=/init";`

### 5.4 内核与 `/init` 配置要点

- **Linux v6.12 LTS**：`ARCH=riscv`，`CONFIG_MMU=n`，`CONFIG_RISCV_M_MODE=y`，`CONFIG_SMP=n`，`CONFIG_ARCH_RV32I=y`，`CONFIG_RISCV_ISA_C=n`，`CONFIG_FPU=n`，`CONFIG_DRAM_BASE=0xa0000000`，`CONFIG_BINFMT_FLAT=y`，`CONFIG_SERIAL_8250=y`，`CONFIG_SERIAL_8250_CONSOLE=y`，`CONFIG_SERIAL_EARLYCON=y`，`CONFIG_CLINT_TIMER=y`，`CONFIG_BLK_DEV_INITRD=y`，关闭网络/非必要文件系统/调试选项以压缩启动指令数。
- **最小 bFLT `/init`**：
  1. 通过 `write(1, ...)` 输出 `"INIT_STAGE1_WRITE_OK\n"`（验证 U-mode 入口 + `ecall` 系统调用）；
  2. 调用 `usleep(20000)` / `nanosleep`（或轮询 `clock_gettime` 等待 jiffies 推进 ≥ 2 个 tick，验证 CLINT 定时中断在 U-mode 下的抢占与返回）；
  3. 输出 `"YSYX_LINUX_BOOT\n"` 后进入 `while (1) pause();` 或干净循环。
