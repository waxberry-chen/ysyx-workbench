# No-MMU Linux Boot 总纲（RV32IMA + M/U Mode）

本目录规划在当前 `ysyx-workbench`（`npc/vsrc/` + `ysyxSoC/` + `nemu/`）上实现 **上游 RV32 no-MMU Linux（`CONFIG_MMU=n`, `CONFIG_RISCV_M_MODE=y`, `CONFIG_SMP=n`）** 启动的完整工程路线、冻结架构决策、跨层接口演进以及各里程碑三件套（`spec.md` / `verification-plan.md` / `runbook.md`）。

> 现状与出口架构的逐项基线盘点（寄存器、47 → 68 条指令清单、异常/中断、存储器与总线连接拓扑、外设）见 **[feature-audit.md](feature-audit.md)**。

---

## 1. 阶段目标与验收门槛

**Checkpoint 0 已通过独立 NEMU 验收**。[Linux 子模块与构建入口](checkpoint-0-nemu-baseline/runbook.md#从仓库根目录准备源码和工具链) · [启动命令](checkpoint-0-nemu-baseline/verification-plan.md#3-回归命令汇总ubuntu-2204) · [实测基线](checkpoint-0-nemu-baseline/verification-plan.md#4-checkpoint-0-实测基线)。NPC 仍为 RV32E，本阶段仅核对 `dummy` 接口。

- **软件基线**：上游 **Linux v6.12 LTS**（单核，`CONFIG_MMU=n`，`CONFIG_RISCV_M_MODE=y`，`CONFIG_SMP=n`，`CONFIG_RISCV_ISA_C=n`，`CONFIG_FPU=n`，`CONFIG_BINFMT_FLAT=y`），配套最小 initramfs（bFLT `/init`）。
- **核心验收门槛（Done 定义）**：
  1. 在 `ysyxSoCFull` Verilator 仿真下，CPU 从 MROM 极简 stub 跳转至 `0xa000_0000` SDRAM 中的内核；
  2. ~~`earlycon=uart8250,mmio,0x10000000`~~ 改用 [显式指定波特率和时钟的 earlycon 参数](checkpoint-0-nemu-baseline/spec.md#53-设备树关键节点boarddts)，使 Linux 初始化 UART 分频器，再由轮询式 `ttyS0` 接管。
  3. 内核经 `mret` 切入 **U-mode** 启动 `/init`，`/init` 成功执行 `write()` 系统调用（U-mode `ecall`, `mcause=8`）向串口打印确认信息；
  4. ~~运行期间经历至少一次 CLINT 定时中断。~~ 全程至少接受两次 MTI，其中至少一次在两次用户写之间打断 U 态，并在原 PC 恢复执行。仅有内核态中断不满足 [抢占验收条件](checkpoint-0-nemu-baseline/verification-plan.md#c-独立-no-mmu-linux-全链路验收l3)。
  5. NPC 与 NEMU 参考端在架构状态（GPR / PC / CSR / 特权级）上全程一致。

> 只打印内核启动 banner **不算**完成本阶段——必须闭环到 U-mode `/init` 的 `write()` 系统调用与定时中断抢占，才能验证 M+U 切换、系统调用、`sc.w` 异常返回、精确异常与 CLINT 完整路径。

---

## 2. 已冻结的架构决策

| 决策项 | 冻结结论 | 说明 / 依据 |
| --- | --- | --- |
| **目标 ISA** | `RV32IMA_Zicsr_Zifencei` + `WFI` + **M/U 双特权级** | 上游 Linux `arch/riscv` 不支持 RV32E；单核 `entry.S` 异常返回仍执行 `sc.w`；`head.S` 极早期执行 `fence.i`；关闭 `C/F/D/V`，初期不做 PMP/S-mode/MMU |
| **主存与启动方式** | 启用 `0xa000_0000` 的 **32 MiB AXI4 SDRAM**（`Config.sdramUseAXI = true`）+ 仿真端 `--sdram` 预加载内核/DTB + MROM (`0x2000_0000`) 极简跳转 stub | 避免 SPI Flash 逐字节搬运。CPU 释放复位后通过 AXI4 和 SDRAM 引脚协议访问主存。~~设置 `CONFIG_DRAM_BASE=0xa0000000`。~~ Linux v6.12 用[板级 Kconfig](checkpoint-0-nemu-baseline/spec.md#54-内核initramfs-与-init) 指定 `PAGE_OFFSET`，校验 ELF 入口为 `0xa0000000` |
| **M 扩展微架构** | **1 拍乘法 + 迭代式多拍除法** | 参考 `docs/ref-design-src/core/`（N300），兼顾仿真速度与综合主频，复用 `ysyx_exu` 多拍等待语义 |
| **仿真停机与 `ebreak` 兼容** | 默认保持现有 AM 的 `ebreak`（`a0==0`）停机契约；新增 `--linux-mode` CLI 开关 | 开启 `--linux-mode` 时，`ebreak` 走架构 breakpoint 异常（`mcause=3`），由独立停机判据或 `--max-cycles` 结束仿真，不影响既有 `am-kernels` 回归 |
| **串口与中断分期** | Phase 1 采用 `uart16550` 轮询模式（TX 已由 `uart_tfifo.v` 输出）+ CLINT timer/msip；UART RX 注入与 PLIC/外部中断延后到 Checkpoint 5 | 降低首次启动变量数；需对齐 `--uart-bit-cycles` 避免 `npc/csrc/uart.cpp` 波特率校验误报 |
| **NEMU 策略** | 先在 NEMU 建立**独立可启动 Linux 的 SoC 黄金基线（Checkpoint 0，`nemu-ysyxsoc`）**，同时保持 DiffTest 参考库 `nemu-ysyxsoc-ref.so` 在每步演进中与 NPC 同步升级 | 秒级完成软件栈/DTS/内核调试，并在 Checkpoint 1~4 持续提供黄金 DiffTest 对拍基准 |

---

## 3. 物理地址空间演进（目标态）

| 地址区间 | 大小 | 设备/存储器 | 权限与访问规则 | 启用里程碑 |
| --- | --- | --- | --- | --- |
| `0x0200_0000` | 64 KiB | CPU-local CLINT（`msip @ +0x0`, `mtimecmp @ +0x4000`, `mtime @ +0xbff8`） | 32-bit 对齐读写；其余偏移 `SLVERR` | 已有 `mtime/mtimecmp`；Checkpoint 3 补 `msip` |
| `0x0f00_0000` | 8 KiB | 片内 SRAM | R/W/X，1/2/4B | 已有 |
| `0x1000_0000` | 4 KiB（有效寄存器 `+0..+7`） | APB UART16550 | 1B 对齐 R/W；Checkpoint 4 对齐 guard 与 NEMU 地址窗口 | 已有（Checkpoint 4 补波特率适配） |
| `0x1000_1000` | 28 B（`+0..+0x18`） | APB SPI Master | 4B 对齐 R/W | 已有 |
| `0x2000_0000` | 4 KiB | AXI4 MROM | R/X（写 `SLVERR`）；存放 Linux 极简启动 stub | 已有 |
| `0x3000_0000` | 16 MiB（物理镜像上限） | SPI XIP Flash | R/X（写 `SLVERR`） | 已有 |
| `0x8000_0000` | 4 MiB | APB QSPI PSRAM | R/W/X，1/2/4B（保持 AM 兼容） | 已有 |
| `0xa000_0000` | **32 MiB** | **AXI4 SDRAM**（`sdram_top_axi` + `sdram.v` DPI） | R/W/X，1/2/4B；`--sdram` 仿真预加载 | **Checkpoint 0（NEMU）/ Checkpoint 4（SoC+NPC）** |

---

## 4. 里程碑总览与双机分工

| 里程碑 | 目录 | 核心范围 | MacBook 侧（规划 + 无阻塞 RTL/UT） | Ubuntu 22.04 侧（集成 + 系统仿真） | 关键接口变更 |
| --- | --- | --- | --- | --- | --- |
| **Checkpoint 0** | [checkpoint-0-nemu-baseline/](checkpoint-0-nemu-baseline/spec.md) | 修复 NEMU 隐藏 Bug（CSR 符号扩展、`srl`、`div/rem`、精确 trap）；建立独立 NEMU SoC 模拟器 `nemu-ysyxsoc` 并跑通 RV32IMA NOMMU Linux + bFLT `/init` | 规格定稿、DTS/内核配置清单审阅 | 实现 `nemu-ysyxsoc`、构建冻结 Linux+initramfs 镜像并跑通启动与 timer IRQ | 原 `scripts/ysyxsoc.mk` 改名 `scripts/ysyxsoc-ref.mk`（产出 `nemu-ysyxsoc-ref.so`，保持 `0x534f4317` ABI 不变）；新 `scripts/ysyxsoc.mk` 产出独立可执行 `nemu-ysyxsoc` |
| **Checkpoint 1** | `checkpoint-1-rv32i-zifencei-wfi/`（待展开） | NPC 升级 RV32I（32 GPR）、`Zifencei`（`fence.i` 冲刷 IFQ+在途取指）、`WFI`（NOP）、跳转目标不对齐精确 trap、DiffTest ABI 升级到 `0x534f4327` | 修改 `npc/vsrc/` 核心模块与 `npc/tests/` UT，跑通 `gmake -C npc lint`、`synthesis_scope_check.py` 与 `gmake -C npc/tests all` | 同步升级 `nemu-ysyxsoc-ref.so` 与 `npc/csrc/`，对新增功能做定向 DiffTest。完整回归见[后续安排](#后续-npc-完整回归) | `SOC_REF_ABI`: `0x534f4317` → `0x534f4327`（32 GPR + PC + 6 CSR = 39 words） |
| **Checkpoint 2** | `checkpoint-2-rv32m-rv32a/`（待展开） | 1 拍乘法 + 迭代式多拍除法；单核 `LR.W`/`SC.W` reservation + LSU 原子 RMW（9 条 `AMO*.W`） | 独立编写 `ysyx_muldiv` 与 reservation/AMO 逻辑及 Verilator UT | 核内集成、跑 `rv32um`/`rv32ua` 及中断并发 LR/SC DiffTest | 核内无顶层引脚变更；NEMU/NPC 同步对齐 LR/SC 与中断清 reservation 契约 |
| **Checkpoint 3** | `checkpoint-3-priv-csr-clint/`（待展开） | M+U 双特权级、`mstatus.MPP`、U-mode 中断无视 `MIE`、补齐 `mscratch`/`mtval`/`misa`/`mhartid`/`mvendorid`/`marchid`/`mimpid`/`mcounteren`、只读 CSR 写保护、CLINT `msip`、`ebreak` 架构化 | 完善 `ysyx_csr`/`ysyx_clint`/`ysyx_idu` 与特权级/CSR/CLINT UT | 升级 `soc_monitor.sv`/`difftest.cpp`/`nemu` 并通过特权级与 PMP 探测 trap 回归 | `SOC_REF_ABI` 再次升级以纳入新增 CSR 与当前特权级；新增 `--linux-mode` |
| **Checkpoint 4** | `checkpoint-4-sdram-linux-boot/`（待展开） | `sdram.v` 行为模型、`Config.sdramUseAXI=true`、`npc_axi4_guard.v` 放行 SDRAM、`--sdram`/`--dtb` 加载器、UART 波特率适配、NPC 首次 Linux Boot | 实现并单测 `sdram.v`（对接 `sdram_axi_core`）与 `npc_axi4_guard` UT | 重新生成 `ysyxSoCFull.v`、跑通 Checkpoint 0 冻结 Linux 镜像（先裸跑再开 DiffTest） | 新增 simulator `--sdram`（及可选 `--dtb`/`--uart-check`）；重新生成 `ysyxSoCFull.v` |
| **Checkpoint 5** | `checkpoint-5-icache-interactive/`（后续延伸） | I-Cache（加速 RTL 启动与 BusyBox）、UART RX 注入、UART IRQ + 极简 PLIC + 开放 `io_interrupt` | I-Cache / PLIC Spec 与模块 UT | 集成验证，启动交互式 BusyBox `/bin/sh` | 解除 `ysyx_25030087` `io_interrupt` 禁用断言；扩展 `npc_axi4_guard` burst 支持 |

---

## 5. 跨阶段不变量与防回归规则

1. **按阶段验证 AM 兼容性**。~~Checkpoint 0～4 沿用同一套全量回归。~~ Checkpoint 0 仅用 [`dummy` 检查 NPC 与 RV32E 参考库的接口](checkpoint-0-nemu-baseline/verification-plan.md#l1-npc-接口冒烟)。后续 NPC 功能补齐并与参考库对齐后，再执行[完整回归](#后续-npc-完整回归)。
2. **禁止隐式接口漂移**：每个里程碑改动外部接口（Makefile 目标/变量、simulator CLI、`SOC_REF_ABI`、`ysyx_25030087` 端口或 `ysyxSoC` 地址图）前，必须在对应 `spec.md` 的**接口增删表**中明确登记。
3. **NEMU 与 RTL 同源契约**：同一里程碑涉及的异常 cause、`mtval`、只读 CSR 写保护、LR/SC reservation 清空条件必须在 `spec.md` 中写死，确保 NEMU 与 NPC 不出现“各自实现但语义漂移”。
4. **不在主干留兼容垫片**：升级完成并通过回归后，删除旧 ABI 常量或过渡脚本，保持 `npc/vsrc/`、`npc/csrc/` 与 `nemu/src/memory/ysyxsoc.c` 简洁可读。
5. **代码可读性与增量修改红线**：所有编码任务严格遵守[开发约定](../../workflow/README.md)第 3、4 节——保留正常缩进与分行（禁止高密度单行压缩代码）、禁止大范围重构或顺手改写无关模块；**每完成一个 Slice 后必须独立做一次 `git diff` 可读性 Review**，避免堆砌不可维护代码，确认人类可轻松通读后再推进下一步。

### 后续 NPC 完整回归

~~三个布局下所有用例均应可编译、可运行。~~ 当前 [cpu-tests](../../../am-kernels/tests/cpu-tests/Makefile) 共 35 项，`hello-str` 超出两种小容量布局的限制。使用 `ARCH=riscv32e-ysyxsoc`、`DIFF=1`，按布局分别执行 `run`。正例必须正常退出且零失配。

| `SOC_BOOT` | 正例 | `hello-str` 的预期结果 |
| --- | --- | --- |
| `flash-psram` | 35/35，含 `hello-str` | 成功运行 |
| `flash-sram` | 34/34，除 `hello-str` 外全部 | 链接失败，[静态区侵入保留栈](../../../abstract-machine/scripts/ysyxsoc-flash-sram.ld) |
| `mrom` | 34/34，除 `hello-str` 外全部 | 链接失败，[镜像超过 4 KiB](../../../abstract-machine/scripts/ysyxsoc.ld) |

两个链接负例分别用 `ALL=hello-str` 单独执行，须返回非零并命中对应的链接器诊断。意外成功、编译错误、仿真超时和差分失配均判失败。
