# Checkpoint 0 Spec：NEMU 缺陷修复与独立 no-MMU Linux 黄金基线

删除线保留修订前的说法，执行与验收以紧随其后的修订为准。本文描述 Checkpoint 0 的目标状态，实施顺序见 [runbook](runbook.md)，镜像校验值和启动事件见[实测基线](verification-plan.md#4-checkpoint-0-实测基线)。

## 1. 目标与 Non-goals

### 目标
1. **修复 NEMU 现有隐藏 Bug**：解决 `nemu/src/isa/riscv32/inst.c` 与 `system/intr.c` 中会直接破坏 Linux 启动或 DiffTest 的 4 类 P0 缺陷。
2. **建立独立可启动 Linux 的 NEMU SoC 模拟器（`nemu-ysyxsoc`）**：完整实现目标 `RV32IMA_Zicsr_Zifencei` + `WFI` + M/U 双特权级 + 目标 CSR 组 + 本地自治外设（32 MiB SDRAM + CLINT + 16550 UART），独立运行 RV32 no-MMU Linux，秒级启动作为性能目标。
3. **冻结软件黄金镜像套件**：产出可复现构建的 Linux v6.12 LTS `Image`（内置最小 initramfs，含 bFLT `/init`）、`board.dtb` 与 MROM 极简跳转 stub，并记录完整启动指令数与关键里程碑 PC/日志，作为 Checkpoint 1~4 的黄金基准。

### Non-goals

- **保留现有 NPC RTL 与 DiffTest ABI（`0x534f4317`）**。不改动 `npc/vsrc/` 和 `ysyxSoC/`。参考库重命名时同步更新 `npc/Makefile` 中的构建命令和库路径。~~Checkpoint 0 期间既有 NPC RV32E 全量 DiffTest 回归必须保持原样绿灯。~~ NPC 侧只用 [L1 的 `dummy`](verification-plan.md#l1-npc-接口冒烟) 检查既有接口。独立模拟器的功能由 L2 定向测试和 L3 Linux 启动验收。
- **不实现** C/F/D/V 扩展、S-mode、Sv32 MMU、PMP、PLIC 或 UART RX 中断。
- **不向 SoC 地址空间引入自定义“仿真停机 MMIO 设备”**：独立运行器通过 CLI 选项（`--max-insts` / 串口退出匹配串）控制退出，保持硬件地址图纯粹。

---

## 2. 接口增删表

按 [开发约定](../../../workflow/README.md) 第 2 节，已确认沿用本表的重命名方案。参考库由 NPC 加载并接收外部 MMIO 数据，独立模拟器自行驱动外设，二者使用不同的入口与构建目录。

| 类别 | 变更类型 | 目标路径 / 符号 | 说明 |
| --- | --- | --- | --- |
| NEMU DiffTest 脚本与产物 | **重命名** | `nemu/scripts/ysyxsoc.mk` → `nemu/scripts/ysyxsoc-ref.mk`<br>`nemu/build/ysyxsoc/nemu-ref.so` → `nemu/build/ysyxsoc-ref/nemu-ysyxsoc-ref.so` | 与既有配置文件 `nemu/configs/ysyxsoc-ref.h` 命名对称；同步更新 `npc/Makefile`（`NEMU_REF` 与 `soc-ref` 目标）及 `docs/workflow/README.md` |
| NEMU 独立模拟器脚本与产物 | **新增** | `nemu/scripts/ysyxsoc.mk`、`nemu/configs/ysyxsoc.h` → `nemu/build/ysyxsoc/nemu-ysyxsoc` | 构建独立可执行模拟器 `nemu-ysyxsoc`，不依赖 `menuconfig` 与 `.config` |
| NEMU 源码 | **修改** | `nemu/src/isa/riscv32/inst.c`、`system/intr.c`、`include/isa-def.h` | 修复 P0 缺陷；按宏隔离新增 RV32A / Zifencei / WFI / M+U / 新 CSR，保持参考库的 RV32E 寄存器布局与外部中断注入方式 |
| NEMU 独立平台 | **新增** | `nemu/src/platform/ysyxsoc.c`（或等价独立入口） | 自治型 32 MiB SDRAM、4 KiB MROM、CLINT（`msip/mtimecmp/mtime`）、16550 UART 寄存器模型与 CLI（`--mrom`、`--sdram`、`--dtb`、`--dtb-addr`、`--max-insts`、`--exit-on-str`）。输出与退出码见 [§5.5](#55-独立运行器的退出与观测) |
| 既有 DiffTest ABI | **无变更** | `SOC_REF_ABI = 0x534f4317` | 保持 23-word 布局与 RV32E 契约不变，留到 Checkpoint 1 与 NPC 同步升级 |
| Linux 子模块 | **新增** | [linux-ysyxsoc](https://github.com/waxberry-chen/linux-ysyxsoc/blob/08295f78d23f7e868f2bd3865d109c23538be16c/README.md) 下的 `Makefile`、`board/`、`configs/`、`initramfs/` 和 `toolchain/` | 主仓记录子模块地址与提交号。子仓维护板级代码、内核配置、用户程序和 SDK 复现资料。上游 `linux-6.12/` 和 `build/` 不入库 |
| Linux 构建与加载 | **迁移** | `make -C linux-ysyxsoc` 生成 `linux-ysyxsoc/build/images/` 下的 `mrom_stub.bin`、`Image` 和 `board.dtb` | NEMU 按新路径加载，后续 NPC 复用。加载地址和 CLI 保持不变。Kbuild 输出和其他中间文件分别在 `build/kernel/` 和 `build/obj/` |

[现有调用链](../../../../npc/Makefile#L62-L67) 中，`make -C npc run DIFF=1` 依赖 `soc-ref` 并传入 `--diff "$(NEMU_REF)"`。Slice 1 同步切换这两处引用，`make -C npc soc-ref`、NPC 和 AM 的 `run` 命令保持不变。直接调用旧脚本构建参考库或手写 `--diff` 路径的调用方要迁移到表中的新名称。旧路径不设别名，Slice 2 起 `scripts/ysyxsoc.mk` 用于独立模拟器。

> **收敛约定**：待 Checkpoint 1~3 将 `nemu-ysyxsoc-ref.so` 与 NPC 同步演进到完整 `RV32IMA + M/U` 后，删去 Checkpoint 0 期间用于隔离新旧 ISA 的过渡宏，保持 `ysyxsoc.mk`（独立模拟器）与 `ysyxsoc-ref.mk`（DiffTest 参考库）共用同一份干净的 ISA/CSR 内核。

---

## 3. NEMU 既有 P0 缺陷修复清单

~~四项修复全局生效。~~ 对照 [inst.c](../../../../nemu/src/isa/riscv32/inst.c) 和 [intr.c](../../../../nemu/src/isa/riscv32/system/intr.c)，Slice 1 修复共用的译码与算术问题，并补全 SoC 参考库的精确异常。独立版在 Slice 2 扩充特权级和 CSR。保留 PA 入口与现有 AM 停机约定。

下列现状与行号以 Checkpoint 0 实施前的代码为准。

1. **寄存器形态 CSR 指令地址被符号扩展**（`inst.c:34, 47, 181-183`）
   - 现状：`csrrw`/`csrrs`/`csrrc` 走 `TYPE_I`，`immI()` 将 12-bit CSR 地址符号扩展，~~导致 `mhartid (0xf14)` 变成 `0xffff_ff14` 触发 `assert(0)`~~。现有 SoC 预检查已将它作为未知 CSR 报 `mcause=2`。独立版允许读取后，沿用 `immI()` 才会把 `0xf14` 错解为 `0xffff_ff14`。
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
4. **补全 SoC 精确非法指令异常**（[修复后的操作数检查](../../../../nemu/src/isa/riscv32/inst.c#L42-L55)、[寄存器索引检查](../../../../nemu/src/isa/riscv32/local-include/reg.h#L21-L24)）
   - ~~未知 CSR 或非法编码会中止 NEMU。~~ 目前参考库已能把 `csrw pmpaddr0, t0` 转为 `mcause=2`，但 `0xffffffff` 仍走 `INV()`，`addi x16, x0, 1` 仍会触发宿主断言。
   - 译码和合法性检查共用当前配置的 GPR 数及 CSR 清单。读取操作数或触发访存前，检查指令实际使用的 `rd/rs1/rs2`。RV32E 禁止访问 `x16..x31`，CSR 立即数的 `zimm` 可取 0～31。独立版开放 32 个 GPR 和 §4.3 的 CSR，不能沿用硬编码的 16 寄存器限制与六项白名单。
   - 未译码、非法寄存器、未知 CSR、只读 CSR 有效写或权限不足均报 `mcause=2`。~~不修改任何 GPR/CSR/内存。~~ 取消故障指令的目的寄存器、目标 CSR、内存和设备副作用，仍执行 trap 入口更新，含 `mepc = epc & ~3u`。独立版按 §4.2～4.4 保存特权级及 `mtval`，参考库仍只暴露六个 CSR。

---

## 4. 目标 ISA、特权级与 CSR 精确语义（Checkpoint 0~3 共享冻结契约）

本节定义 NEMU（Checkpoint 0）与后续 NPC RTL（Checkpoint 1~3）共同遵守的架构契约，避免双方语义漂移。

### 4.1 指令集契约（`RV32IMA_Zicsr_Zifencei` + `WFI`）

- **RV32I**：32 个 GPR（`x0..x31`，`x0` 恒 0）。分支/JAL/JALR 若 taken 且目标 `target[1:0] != 2'b00`（`IALIGN=32`），在跳转指令自身触发 **Instruction Address Misaligned (`mcause = 0`, `mtval = target`)**，且不写 `rd`。
- **RV32M**：`mul` / `mulh` / `mulhsu` / `mulhu` / `div` / `divu` / `rem` / `remu`（遵守 §3 除零与溢出定义）。
- **RV32A（单核）**：
  - `lr.w`（`funct5=5'b00010`, `funct3=3'b010`, `rs2=0`）：地址必须 4 字节对齐（否则 `mcause=4, mtval=addr`）；读 32-bit 写 `rd`，设置 `reservation_valid = 1`、`reservation_addr = addr[31:2]`。
  - `sc.w`（`funct5=5'b00011`, `funct3=3'b010`）：地址必须 4 字节对齐（否则 `mcause=6, mtval=addr`）。若 `reservation_valid && reservation_addr == addr[31:2]`，写入 `rs2` 到内存且 `rd = 0`；否则**不发起内存写**且 `rd = 1`。无论成功与否，执行完成即清除 `reservation_valid = 0`。
  - 9 条 `amo*.w`（`amoswap` / `amoadd` / `amoxor` / `amoand` / `amoor` / `amomin` / `amomax` / `amominu` / `amomaxu`，`funct3=3'b010`）：地址必须 4 字节对齐（否则 `mcause=6, mtval=addr`）；原子执行 `old = mem[addr]; mem[addr] = op(old, rs2); rd = old`。~~AMO 读阶段失败可报 `mcause=5`。~~ 为使 NEMU 与 NPC 一致，AMO 任一阶段访问失败均报 Store/AMO Access Fault（`mcause=7, mtval=addr`），不写回。
  - **Reservation 失效条件**（单核确定性规则）：任何异常/中断入口、`mret`、任意 `sc.w`（成败均清）、或对 `reservation_addr` 同字的普通 `sb/sh/sw`/`amo*.w` 写入，均清除 `reservation_valid`。
  - `aq` / `rl` 位在单核严格顺序流水线上合法接受（不额外 trap）。
- **`fence` / `fence.i`**：`opcode=7'h0f, funct3=0`（`fence`）与 `funct3=1`（`fence.i`）均为合法指令；NEMU 中作为序列化 NOP 执行。
- **`wfi`**（`32'h10500073`）在 M-mode 及 `mstatus.TW=0` 时的 U-mode 合法。~~在独立 NEMU 中若无 pending 中断可直接推进时钟到下次 `mtime >= mtimecmp` 或退化为 NOP。~~ 为使基线可复现，独立版固定按一条 NOP 执行，`mtime` 不快进。NPC 与参考库在支持该指令后也按 NOP 提交。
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
| `mstatus` | `0x300` | MRW | `0x00001800` | 仅 `MIE(3)`、`MPIE(7)`、`MPP(12:11)` 可写，其余恒 0。~~写入非 `00`/`11` 时保持原 `MPP`。~~ 仅支持 M/U，`00/11` 原样写入，`01/10` 统一映射为 `00`（U） |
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
  - `+0xbff8/+0xbffc` (`mtime` lo/hi)：~~每执行 1 条指令递增 `N`（默认 `N=1` 或可配置 divider）~~。独立版复位为 0，固定每个指令步加 1，`mtime >= mtimecmp` 驱动 `mip.MTIP`。每步开始前按 §4.2 采样中断，`mret` 恢复到 U 态后必须在执行首条 U 态指令前重新判断。参考库仍使用 NPC 提供的周期级定时器输入。
- **UART 16550（`0x1000_0000..0x1000_0007`，1B 访问）**：
  - 写 `+0 (THR)` 且 `LCR[7] == 0`：输出字节到 `stdout` 并 `fflush`；
  - 读 `+5 (LSR)`：恒返回 `0x60`（`THRE | TEMT`，发送缓冲区立即可写，无 RX 数据）；
  - ~~`IER/IIR/FCR/LCR/MCR/MSR/SCR` 及 `DLL/DLM`（`LCR[7]==1`）正常保持寄存器值，支持 8250 驱动初始化探测。~~ `+2` 写 FCR 控制 FIFO，读 IIR 报告挂起原因。模拟立即发送，FIFO 使能时 `IIR[7:6]=11`。无中断时低四位为 `0x1`，开启 `IER.THRI` 且发送空时报告 `0x2`，让 [8250 定时轮询](https://github.com/torvalds/linux/blob/v6.12/drivers/tty/serial/8250/8250_core.c#L201-L213) 能继续排空发送队列。无需接入外部 IRQ。
  - DLAB 置位时 `+0/+1` 访问 DLL/DLM，禁止输出字符。清零后分别访问 RBR/THR 和 IER。保留 LCR、MCR、SCR 的读写行为，MSR 无状态变化。

### 5.2 MROM 极简跳转 Stub（`mrom_stub.S`）

```asm
.section .text.start, "ax"
.globl _start
_start:
    li   a0, 0           # hartid = 0
    li   a1, 0xa1f00000  # DTB 物理地址（8 字节对齐）
    li   t0, 0xa0000000  # Linux Image 入口
    jr   t0
```

### 5.3 设备树关键节点（`board.dts`）

~~`bootargs = "earlycon=uart8250,mmio,0x10000000 console=ttyS0,115200n8 lpj=500000 rdinit=/init";`~~

Phase 1 的 UART 不指定外部中断，采用轮询。以下最小设备树可直接用 `dtc` 编译。

```dts
/dts-v1/;

/ {
    model = "ysyxSoC";
    compatible = "ysyx,ysyxsoc";
    #address-cells = <1>;
    #size-cells = <1>;

    chosen {
        bootargs = "earlycon=uart8250,mmio,0x10000000,115200n8,100000000 console=ttyS0,115200n8 rdinit=/init";
    };

    cpus {
        #address-cells = <1>;
        #size-cells = <0>;
        timebase-frequency = <100000000>;

        cpu@0 {
            device_type = "cpu";
            reg = <0>;
            compatible = "riscv";
            riscv,isa = "rv32ima_zicsr_zifencei";
            riscv,isa-base = "rv32i";
            riscv,isa-extensions = "i", "m", "a", "zicsr", "zifencei";

            cpu0_intc: interrupt-controller {
                compatible = "riscv,cpu-intc";
                interrupt-controller;
                #address-cells = <0>;
                #interrupt-cells = <1>;
            };
        };
    };

    memory@a0000000 {
        device_type = "memory";
        reg = <0xa0000000 0x02000000>;
    };

    clint@2000000 {
        compatible = "riscv,clint0";
        reg = <0x02000000 0x00010000>;
        interrupts-extended = <&cpu0_intc 3 &cpu0_intc 7>;
    };

    serial@10000000 {
        compatible = "ns16550a";
        reg = <0x10000000 0x100>;
        reg-shift = <0>;
        reg-io-width = <1>;
        clock-frequency = <100000000>;
    };
};
```

[Linux 8250 earlycon](https://github.com/torvalds/linux/blob/v6.12/drivers/tty/serial/8250/8250_early.c#L146-L164) 在未给出波特率时假定 UART 已初始化。stub 不写 UART，而 [RTL 分频器](../../../../ysyxSoC/perip/uart16550/rtl/uart_regs.v#L697-L716) 在除数为 0 时不产生发送使能，因此显式传入波特率和输入时钟。[RISC-V time_init()](https://github.com/torvalds/linux/blob/v6.12/arch/riscv/kernel/time.c#L20-L47) 已按 timebase 和 HZ 计算 `lpj_fine`，不强制覆盖。

### 5.4 内核、initramfs 与 `/init`

#### 内核链接地址

~~设置 `CONFIG_DRAM_BASE=0xa0000000`。~~ Linux v6.12 的 [RISC-V Kconfig](https://github.com/torvalds/linux/blob/v6.12/arch/riscv/Kconfig#L285-L290) 没有这个选项。no-MMU M-mode 的隐藏项 `PAGE_OFFSET` 默认为 `0x80000000`，直接写入配置片段也无法覆盖。由构建规则复制上游顶层 `Kconfig` 到构建目录，在 `mainmenu` 后、首个 `source` 前插入以下板级默认值。配置和编译阶段均用 [KBUILD_KCONFIG](https://github.com/torvalds/linux/blob/v6.12/Documentation/kbuild/kbuild.rst#L113-L116) 指向该副本的绝对路径，上游源码保持不变。

```kconfig
config PAGE_OFFSET
    hex
    default 0xa0000000 if RISCV && !MMU && RISCV_M_MODE
```

#### 最终配置

以生成的 `.config` 和 `vmlinux` 校验，不能只检查输入片段。

- `ARCH=riscv`，`CONFIG_NONPORTABLE=y` 解锁 `CONFIG_ARCH_RV32I=y`。确认 `CONFIG_32BIT=y`、`CONFIG_MMU=n`、`CONFIG_RISCV_M_MODE=y`、`CONFIG_SMP=n`、`CONFIG_RISCV_ISA_C=n`、`CONFIG_FPU=n`，关闭 V 扩展。
- `CONFIG_PAGE_OFFSET=0xa0000000`，ELF 入口和 `_start` 同为 `0xa0000000`。按 `_end` 检查包含 BSS 的内核范围与 DTB 不重叠，两者均须完整落在 SDRAM 内。
- 启用 `CONFIG_CLINT_TIMER`、`CONFIG_HZ_100`、`CONFIG_HZ_PERIODIC`、`CONFIG_PRINTK`、`CONFIG_TTY`、`CONFIG_SERIAL_8250`、`CONFIG_SERIAL_8250_CONSOLE`、`CONFIG_SERIAL_EARLYCON`、`CONFIG_SERIAL_OF_PLATFORM`。禁用 `CONFIG_CMDLINE_FORCE`，保留 DTB 的启动参数。
- 启用 `CONFIG_BINFMT_FLAT`、`CONFIG_BLK_DEV_INITRD`，`CONFIG_INITRAMFS_SOURCE` 指向生成的清单。关闭网络、非必要文件系统和调试选项。

#### 内置 initramfs

仅放 `/init` 会使[内核打开初始控制台](https://github.com/torvalds/linux/blob/v6.12/init/main.c#L1535-L1554)失败，进程可能没有可用的 fd 1。按以下模板生成清单，构建时将 `@INIT@` 替换为 bFLT 文件的绝对路径。

```text
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
file /init @INIT@ 0755 0 0
```

#### 最小 bFLT `/init`

用 [Buildroot 2025.02 SDK](https://github.com/waxberry-chen/linux-ysyxsoc/blob/08295f78d23f7e868f2bd3865d109c23538be16c/toolchain/README.md) 的 `riscv32-buildroot-linux-uclibc-gcc` 编译 RV32IMA/ILP32 no-MMU 用户程序，关闭 C/F/D/V。静态链接 uClibc 并用 `elf2flt` 转换，保留转换前的 ELF 供反汇编。

1. 用一次 `write(1, ...)` 输出 `"INIT_STAGE1_WRITE_OK\n"`，检查返回值等于完整字节数。
2. ~~调用 `usleep(20000)` / `nanosleep`（或轮询 `clock_gettime` 等待 jiffies 推进 ≥ 2 个 tick，验证 CLINT 定时中断在 U-mode 下的抢占与返回）。~~ 睡眠时可能只打断 M 态。改用无系统调用的定长用户态计算，使用运行时输入或 `volatile` 状态防止编译器折叠循环，并核对结果。在 100 MHz、HZ=100 的独立模型上，一个 tick 对应 1,000,000 步。按反汇编选择覆盖两个以上 tick 的循环次数，最终以实际抢占和恢复事件为准。
3. 仅在首次写和计算校验成功后用一次 `write(1, ...)` 输出 `"YSYX_LINUX_BOOT\n"`，随后循环等待。失败路径不得输出成功标记。

### 5.5 独立运行器的退出与观测

- `--max-insts` 和总步数采用同一口径。每次尝试执行一条指令计一步，包括引发同步异常的尝试。异步中断入口不另计步。匹配 `--exit-on-str` 后在当前指令结束时正常退出，达到步数上限仍未匹配则返回非零。
- UART 字节单独输出到 stdout。诊断与统计走 stderr，记录总步数、耗时、异常数、`ecall_from_u`、`timer_irq_total` 和 `timer_irq_from_u`。按 trap 前的特权级和实际接受的 cause 计数，不能按 MTIP 挂起时长计数。
- 为 [L3](verification-plan.md#c-独立-no-mmu-linux-全链路验收l3) 保留带顺序号的 U 态 trap、返回 U 态的 `mret` 和恢复后首条退休指令的记录，包含来源与目标特权级、PC、`mepc`、`MPP` 和适用的 `mcause`。对 `ecall` 记录 `a7/a0/a2`，返回时记录 `a0`。验收时按执行顺序核对这些事件，模拟器不硬编码 `/init` 的标记或通过条件。
