# Checkpoint 0 Verification Plan：NEMU 修复与独立 no-MMU Linux 黄金基线

删除线标出已作废的验收口径。Checkpoint 0 以独立模拟器的 L2 定向测试和 L3 Linux 启动为功能验收。NPC 只参与 L1 接口冒烟。以下命令从仓库根目录执行，实施顺序见 [runbook](runbook.md)。

## 1. 分级验证矩阵

| 层级 | 验证目标 | 执行端 | 通过标准 |
| --- | --- | --- | --- |
| **L0 静态与编译检查** | `nemu-ysyxsoc-ref.so` 与 `nemu-ysyxsoc` 均无新增告警编译通过 | Ubuntu 22.04 | `-Wall -Wextra` 零新增 warning，链接无未定义符号 |
| **L1 NPC 接口冒烟** | 确认 NPC 仍能构建和加载 RV32E 参考库，ABI 保持 `0x534f4317` | Ubuntu 22.04 | ~~`make -C npc run SOC_BOOT=flash-sram DIFF=1` 与 `cpu-tests` 核心用例全过~~ 只运行 `flash-sram` 的 `dummy`，开启 DiffTest，正常退出且零失配 |
| **L2 NEMU ISA/特权级定向测试** | 验证 4 处 P0 修复 + RV32A + M/U 特权级 + CSR + CLINT | Ubuntu 22.04 | ~~全部定向汇编/C 测试在 `nemu-ysyxsoc` 上 100% 通过~~ 两种配置的 GPR 和 CSR 不同。先单测 RV32E 参考库，再在独立模拟器上通过 §2 A/B 全部用例 |
| **L3 独立 no-MMU Linux 启动验收** | 冻结软件栈在 `nemu-ysyxsoc` 上完整启动至 U-mode `/init` | Ubuntu 22.04 | ~~输出内核启动日志 + `INIT_STAGE1_WRITE_OK` + `YSYX_LINUX_BOOT`，且记录中断次数 ≥ 2 与总指令数~~ 满足 §2 C 的启动、两次用户态写入、U 态抢占及恢复条件 |

~~L1 核对 103 次成功运行和 2 次预期链接失败。~~ 这组回归可以发现旧 AM 路径的退化，但 NPC 加载的 RV32E 参考库无法验证独立模拟器新增的 RV32IMA 和 M/U 功能。[三种布局的完整回归](../README.md#后续-npc-完整回归) 留到 NPC 补齐相应功能、与参考库对齐后执行。

## 2. 必测 Corner Cases 清单

L2 在开发时按下列用例核对实际结果与预期值。临时程序和镜像用完即清理，交付时记录验证结果。无需新增测试目录或 Makefile 目标。

### A. P0 修复专项（L2）

**Slice 1 的参考库单测**直接通过现有 `difftest_*` 接口装入指令并单步，检查 ABI、PC、GPR 和六个 CSR。覆盖下列第 4 项、未知 CSR、非法编码 `0xffffffff`、实际使用 `x16..x31` 的源/目的寄存器及合法的高位 `zimm`。本阶段 `mhartid` 和 PMP CSR 都应触发 `mcause=2`，检查 `mepc`、跳转目标及无错误写回。参考库没有 `mtval`，不能套用独立版的 CSR 期望。

**独立模拟器**在 Slice 3 验证以下 1～4 项和 B 组，并确认 `x16..x31` 可正常读写。可通过 `--mrom` 加载短汇编程序，检查寄存器、内存和 trap 状态，再通过 UART 报告结果。

1. **高地址只读 CSR 读取**：`csrr a0, mhartid` (`0xf14`)、`mvendorid` (`0xf11`)、`marchid` (`0xf12`)、`mimpid` (`0xf13`) 返回 `0`，不得触发 `assert(0)`。
2. **只读 CSR 写保护**：
   - `csrrw x0, mhartid, x1` / `csrrs x0, mhartid, x1`（`rs1 != 0`）必须触发 `mcause = 2` 且 `mtval = inst`；
   - `csrrs a0, mhartid, x0` / `csrrsi a0, mhartid, 0`（无写意图）必须成功读出 `0` 且不 trap。
3. **PMP 探测精确 trap**：按 Linux `head.S` 逻辑临时设置 `mtvec` 后执行 `csrw pmpaddr0, t0`。~~由 handler 返回继续执行。~~ 要求 `mcause=2`、`mepc` 指向故障指令、`mtval=inst`，直接从临时 `mtvec` 指向的 `.Lpmp_done` 执行 `csrr a0, mhartid`。Linux [head.S](https://github.com/torvalds/linux/blob/v6.12/arch/riscv/kernel/head.S#L205-L228) 在这里跳过剩余 PMP 写入，无需 `mret`。
4. **RV32M 边界值**：
   - `div(7, 0) == 0xffffffff`, `div(0x80000000, -1) == 0x80000000`
   - `divu(7, 0) == 0xffffffff`
   - `rem(7, 0) == 7`, `rem(0x80000000, -1) == 0`
   - `remu(7, 0) == 7`
   - `srl(0x80000000, 32) == 0x80000000`（移位量按低 5 位取模为 0）。

### B. RV32A 与 M/U 特权级专项（L2）
5. **`lr.w` / `sc.w` reservation**：
   - 正常配对：`sc.w` 返回 `0` 且内存更新；连续第二次 `sc.w` 返回 `1` 且内存不变；
   - 地址不匹配：`sc.w` 返回 `1` 且不写内存（包括对只读地址执行失败的 `sc.w` 不触发 Store Access Fault）；
   - 中间发生同字 `sw`、异常、`mret` 或 timer 中断：reservation 必须清空，后续 `sc.w` 返回 `1`；
   - 全部 9 条 `amo*.w`（含 `amomin`/`amomax`/`amominu`/`amomaxu` 符号边界）与非对齐地址（`mcause = 4/6`, `mtval = addr`）。
6. **M/U 特权级切换与 U-mode 中断**：
   - `mret` 从 M-mode（`MPP=00`, `MPIE=0`）切入 U-mode 后，**即使 `mstatus.MIE == 0`**，只要 `mie.MTIE == 1 && mtime >= mtimecmp`，必须立即触发 timer 中断（`mcause = 0x80000007`），且进入 M-mode 后 `mstatus.MPP == 00`、`mstatus.MPIE == 0`、`mstatus.MIE == 0`；
   - U-mode 执行 `ecall` → `mcause = 8`；U-mode 执行 `mret` 或访问 `mstatus` → `mcause = 2`。

7. **异常与外设边界**
   - 验证 `MPP=01/10` 均读回 `00`、`fence.i` 和 `wfi` 顺序执行、`ebreak` 报 3、M 态 `ecall` 报 11。验证 taken 分支和 JAL/JALR 目标错位报 0，未跳转分支不报错。
   - 用汇编覆盖访存未对齐和越界，检查 `mcause`、`mepc`、`mtval` 及无错误写回。当前 AM 的 `unalign` 会被编译成字节访问，无法覆盖该异常。
   - 检查 CLINT 高低字、MTIP 置位和清除、MSIP 与 MTIP 同时挂起时 MSI 优先。
   - 读写 UART 的 DLAB、DLL/DLM、IER、FCR/IIR 和 LSR，确认分频写入不输出字符、无外部 IRQ 时可通过轮询连续发送超过一个 FIFO 的数据。

### C. 独立 no-MMU Linux 全链路验收（L3）

~~timer 中断触发次数（必须 `>= 2`）~~ 这一计数无法单独证明 U 态抢占。启动期和 `nanosleep()` 等待期间的 timer IRQ 都可能发生在 M 态。按 [spec §5](spec.md#5-独立-nemu-soc-平台与冻结软件镜像规格) 运行同一套镜像，以下条件必须在同一次运行中成立。

1. **启动与串口**。保留 Linux 6.12 banner、earlycon、ttyS0、CLINT 时钟源和 `Run /init as init process` 的日志。按顺序收到 `INIT_STAGE1_WRITE_OK`、`YSYX_LINUX_BOOT`。通过实际 timer trap 验证 clockevent 工作，不依赖某条固定的驱动提示语。
2. **核对两次用户态写入**。记录来自 U 态的 `ecall`（`mcause=8`）。两次 `write(1, ...)` 均须满足 `a7=64`、`a0=1`，`a2` 依次为 21 和 16（标记含换行，不含结尾的 NUL）。第一次返回 U 态时 `a0` 必须为 21。以该返回至第二次写入的 `ecall` 为观测区间。串口发送可能滞后，不能用串口字符到达时刻划分区间。
3. **抢占与恢复**。区间内至少一次 timer trap 必须满足下列完整顺序，按执行序号关联。
   - 第一次写返回后已有 U 态指令退休。trap 前 `priv=U`，令 `P` 为下一条待执行指令的 PC。入口 `mcause=0x80000007`、`mepc=P`、`MPP=U`。
   - 对应的 `mret` 恢复 `priv=U`、`pc=P`。恢复后第一条实际退休的 U 态指令地址必须为 `P`，随后继续计算并发起第二次写。嵌套进入 M 态的中断及返回 M 态的 `mret` 不得代替这次恢复。
4. **计数与失败路径**。全程 `ecall_from_u >= 2`、`timer_irq_total >= 2`、`timer_irq_from_u >= 1`。计数按实际 trap 入口累加，来源取进入前的特权级。保留上述事件序号和 PC。仅匹配退出串、只有 M 态 timer、返回 PC 错误、标记缺失或乱序均判失败。将 `--max-insts` 降为 1 重跑，必须在匹配前以非零状态退出。
5. **预算校准**。记录镜像大小、SHA256、从复位到匹配退出串的指令步数、异常和中断统计、宿主耗时。首轮以 `<= 25M` 步、`< 5s` 为优化目标，单独报告，不作为功能门禁。`100000000` 步是本次防挂死上限。

---

## 3. 回归命令汇总（Ubuntu 22.04）

### L0 构建（Slice 1 先执行第一条，Slice 2 起两条都执行）

```bash
make -C nemu -f scripts/ysyxsoc-ref.mk
make -C nemu -f scripts/ysyxsoc.mk
```

### L1 NPC 接口冒烟

```bash
make -C am-kernels/tests/cpu-tests ARCH=riscv32e-ysyxsoc SOC_BOOT=flash-sram ALL=dummy DIFF=1 run
```

[AM 的 `run`](../../../../abstract-machine/scripts/platform/ysyxsoc.mk) 会构建 `dummy` 并调用 [NPC 的 `run DIFF=1`](../../../../npc/Makefile#L62-L67)。确认 [参考库加载和 ABI 检查](../../../../npc/csrc/difftest.cpp#L56-L81) 成功，输出 `HIT GOOD TRAP` 和 `dummy` 的 `PASS`，命令返回 0。无需再单独运行一次 NPC。

### L3 独立启动与验收（Slice 5）

首次构建先[初始化子模块并准备源码和工具链](runbook.md#从仓库根目录准备源码和工具链)。完成 L0 后从仓库根目录执行。

```bash
make -C linux-ysyxsoc -j10
./nemu/build/ysyxsoc/nemu-ysyxsoc \
  --mrom  linux-ysyxsoc/build/images/mrom_stub.bin \
  --sdram linux-ysyxsoc/build/images/Image \
  --dtb   linux-ysyxsoc/build/images/board.dtb \
  --dtb-addr 0xa1f00000 \
  --exit-on-str "YSYX_LINUX_BOOT" \
  --max-insts 100000000
```

分别核对 stdout 的 UART 输出和 stderr 的架构事件，按 [§2 C](#c-独立-no-mmu-linux-全链路验收l3) 判定。即使命令返回 0，只有 M 态 timer 或恢复 PC 错误也算失败。再将 `--max-insts` 改为 1，确认超限时命令返回非零。

## 4. Checkpoint 0 实测基线

2026-12-17 在 Ubuntu 22.04 上按[构建步骤](runbook.md#从仓库根目录准备源码和工具链)生成镜像，按 §3 的命令验收。独立模拟器只运行一个 hart，每步将 `mtime` 加 1，无随机输入。

| 层级 | 结果 | 核对内容 |
| --- | --- | --- |
| L0 | 通过 | 两个 NEMU 产物从空目录以 `-Wall -Wextra` 构建，无告警或链接错误。参考库 `cpu` 为 92 字节，ABI 为 `0x534f4317` |
| L1 | 通过 | `flash-sram`、`DIFF=1` 的 `dummy` 在重命名前后均为 `HIT GOOD TRAP: commits=489 cycles=153014`。动态加载路径为 `nemu/build/ysyxsoc-ref/nemu-ysyxsoc-ref.so`。另用缺失的库路径核对失败能传回 AM，退出码 2 |
| L2 | 通过 | Python 通过 `difftest_*` 单步检查 RV32E 205 次，比较全部 23 个字和目标内存。独立版运行 59 个临时汇编镜像，覆盖 §2 A/B，另查 14 个 CLI 失败用例。未保留一次性测试脚本或镜像 |
| L3 | 通过 | 连续 3 次的 UART 和事件序列一致，均在 **21,430,741 步**匹配，循环耗时为 0.344、0.348、0.337 秒。步数与耗时均达到优化目标。`--max-insts 1` 在 `pc=20000004` 退出，状态 1，UART 无输出 |

L1 构建时用 `CCACHE_DISABLE=1` 绕过沙箱只读的 ccache 临时目录。NPC 三布局完整回归留到后续阶段。

### 镜像与入口

内核和 stub 使用 GCC 11.4.0、binutils 2.38，设备树使用 dtc 1.6.1。Buildroot 2025.02 SDK 包含 GCC 13.3.0、binutils 2.43.1、uClibc-ng 1.0.51、elf2flt 2024.05，用户态采用 RV32IMA_Zicsr_Zifencei、ILP32、静态 bFLT v4。使用 [linux-ysyxsoc 的 08295f7](https://github.com/waxberry-chen/linux-ysyxsoc/blob/08295f78d23f7e868f2bd3865d109c23538be16c/README.md) 和安装在 `/opt` 的 `riscv32-buildroot-linux-uclibc-gcc` 从空输出目录重建，以下四项与原基线逐字节一致。

| 文件（相对 `linux-ysyxsoc/build/`） | 字节 | SHA256 |
| --- | ---: | --- |
| `images/mrom_stub.bin` | 16 | `ce151726b999db8cf00cdd6ff1cea293bbc4fa39844ef5cbcce986fda1842fc0` |
| `images/board.dtb` | 1,135 | `d01cf1289f65e3ba8816e0a1797f592fd14e55894bdb701da07af09b51ff596c` |
| `obj/init` | 69,720 | `460800feb2bea5d26fda7528c4afc084bf02dfd9811ccc8a5b69d8b1d9b10967` |
| `images/Image` | 1,844,436 | `8ce2ca73f9fa809b0dc4d892823936afba61a51ae00b78d3fc9db0ff4420762b` |

- `kernel/.config` 确认 RV32、M-mode、无 MMU、单核、HZ=100 周期 tick、CLINT、8250 OF、FLAT 和内置 initramfs。ELF32 入口与 `_start` 均为 `0xa0000000`，`_end=0xa01eabf8`。DTB 位于 `[0xa1f00000, 0xa1f0046f)`。清单中 `/dev/console` 是字符设备 5:1，`/init` 权限为 0755。
- 复位后第 5 步进入内核，`a0=0`、`a1=0xa1f00000`。第 44 步在 `0xa000007c` 探测 PMP，`mcause=2`、`mtval=0x3b051073`，直接跳到 `0xa0000088` 读取 `mhartid`。`start_kernel` 位于 `0xa010a2fc`，首个 UART TX 在 `0xa00ccb70`，分频值为 54。`clint_timer_init_dt` 位于 `0xa011ae38`。
- 6 次同步异常包括 PMP 探测、内核在 `0xa0003ea0` 主动探测非对齐读，以及 U 态的两次 `ioctl` 和两次 `write`。用临时 UBSan 构建核对了内核探测与里程碑 PC，无未定义行为报告。

### 同一次启动的 UART 与抢占证据

以下是 UART 节选。DT 中没有 UART 外部中断，Linux 6.12 查询 IRQ 时会打印 `error -6`，随后以 `irq = 0` 注册 ttyS0 并轮询发送。匹配退出串时尚未发送最后的换行。

```text
Linux version 6.12.0 (ysyx@ysyxsoc) (riscv64-linux-gnu-gcc (Ubuntu 11.4.0-1ubuntu1~22.04) 11.4.0, GNU ld (GNU Binutils for Ubuntu) 2.38) #1 Sun Nov 17 00:00:00 UTC 2024
Machine model: ysyxSoC
earlycon: uart8250 at MMIO 0x10000000 (options '115200n8,100000000')
clint: clint@2000000: timer running at 100000000 Hz
clocksource: Switched to clocksource clint_clocksource
of_serial 10000000.serial: error -6: IRQ index 0 not found
10000000.serial: ttyS0 at MMIO 0x10000000 (irq = 0, base_baud = 6250000) is a 16550A
printk: legacy console [ttyS0] enabled
Run /init as init process
INIT_STAGE1_WRITE_OK
YSYX_LINUX_BOOT
```

stderr 节选保留原事件号。#11 首次写入返回 21，#12 已执行用户指令。#13～15 在 `0xa048990c` 抢占并恢复，#16～18 在 `0xa0489914` 再次抢占并恢复。两处均位于 `init.gdb` 的五条指令求和循环内。#19 才发起第二次写入，#20 返回 16。全程 19 次 MTI 中 6 次来自 U 态，其中另 4 次发生在第二次写入之后，未计入抢占验收区间。

```text
#1 step=44 trap M->M pc=a000007c target=a0000088 mepc=a000007c MPP=3 mcause=00000002 mtval=3b051073
#2 step=15849599 mret M->U pc=a0109c88 target=a0480044 mepc=a0480044 MPP=0 a0=0
#3 step=15849600 retire U->U pc=a0480044 target=a0480070 mepc=a0480044 MPP=0
#10 step=15851994 trap U->M pc=a0480178 target=a0109ac0 mepc=a0480178 MPP=0 mcause=00000008 mtval=00000000 a7=64 a0=1 a2=21
#11 step=15856056 mret M->U pc=a0109c88 target=a048017c mepc=a048017c MPP=0 a0=21
#12 step=15856057 retire U->U pc=a048017c target=a0480180 mepc=a048017c MPP=0
#13 step=16427571 trap U->M pc=a048990c target=a0109ac0 mepc=a048990c MPP=0 mcause=80000007 mtval=00000000
#14 step=16430164 mret M->U pc=a0109c88 target=a048990c mepc=a048990c MPP=0 a0=21
#15 step=16430165 retire U->U pc=a048990c target=a0489910 mepc=a048990c MPP=0
#16 step=17427571 trap U->M pc=a0489914 target=a0109ac0 mepc=a0489914 MPP=0 mcause=80000007 mtval=00000000
#17 step=17432631 mret M->U pc=a0109c88 target=a0489914 mepc=a0489914 MPP=0 a0=21
#18 step=17432632 retire U->U pc=a0489914 target=a0489918 mepc=a0489914 MPP=0
#19 step=18363737 trap U->M pc=a0480178 target=a0109ac0 mepc=a0480178 MPP=0 mcause=00000008 mtval=00000000 a7=64 a0=1 a2=16
#20 step=18366474 mret M->U pc=a0109c88 target=a048017c mepc=a048017c MPP=0 a0=16
#21 step=18366475 retire U->U pc=a048017c target=a0480180 mepc=a048017c MPP=0
matched pc=a00c9254 steps=21430741 elapsed=0.337058s exceptions=6 ecall_from_u=4 timer_irq_total=19 timer_irq_from_u=6
```
