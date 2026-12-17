# Checkpoint 0 Runbook：Ubuntu 端分步执行手册

> 复现实测结果可直接按 [Slice 4](#从仓库根目录准备源码和工具链) 准备镜像，再执行[构建与启动命令](verification-plan.md#3-回归命令汇总ubuntu-2204)，对照[实测基线](verification-plan.md#4-checkpoint-0-实测基线)。
>
> **强制执行红线（每个 Slice 必须遵守）**：
> 1. **可读性优先**：保持正常缩进、空行与单行单语句，禁止高密度单行压缩写法（如多个赋值/`if` 挤一行、多层嵌套三元表达式）；
> 2. **禁止大范围重构**：只改本 Slice 列出的目标文件与相关函数，禁止顺手重写无关模块或改动既有风格；
> 3. **每步必做可读性 Review**：每个 Slice 跑通验收命令后，**先执行 `git diff` 通读本步改动做一次可读性 Review**（清理冗余、整理晦涩逻辑、确认无无关改动），确认人类可直接看懂后再进入下一个 Slice。

---

## 开始前

[接口增删表](spec.md#2-接口增删表) 中的重命名已确认。改动前可用 [L1 的 `dummy`](verification-plan.md#l1-npc-接口冒烟) 记录现有入口的运行结果和编译告警。

## Slice 1：规整 NEMU 构建脚本命名并修复 4 处 P0 隐藏 Bug（不改既有 DiffTest ABI）

- **涉及文件**：
  - `nemu/scripts/ysyxsoc.mk` → 重命名为 `nemu/scripts/ysyxsoc-ref.mk`（`OUT := $(ROOT)/build/ysyxsoc-ref`，产出 `nemu-ysyxsoc-ref.so`）
  - `npc/Makefile`（`NEMU_REF` 改为 `../nemu/build/ysyxsoc-ref/nemu-ysyxsoc-ref.so`，`soc-ref` 改为 `-f scripts/ysyxsoc-ref.mk`）
  - `docs/workflow/README.md`（核对主干核心区中的两个脚本名）
  - `nemu/src/isa/riscv32/inst.c`
  - `nemu/src/isa/riscv32/system/intr.c`
- **实现要点**：
  1. 同步重命名参考库脚本、输出目录和产物，更新 [soc-ref 的构建命令](../../../../npc/Makefile#L93-L94) 与 [NEMU_REF](../../../../npc/Makefile#L10)。保持 `make -C npc soc-ref`、`run DIFF=1` 和 AM 调用方式不变。若怀疑加载了旧库，可在 L1 命令前加 `LD_DEBUG=files` 核对路径。
  2. `csrrw`/`csrrs`/`csrrc` 改为直接用 `BITS(s->isa.inst, 31, 20)` 提取无符号 12-bit CSR 地址，不再使用符号扩展的 `immI()`。
  3. `srl` 改为 `src1 >> BITS(src2, 4, 0)`。
  4. `div`/`divu`/`rem`/`remu` 按 `spec.md` §3 补全除零与 `INT32_MIN / -1` 处理。
  5. 保留已工作的未知 CSR trap，补全非法编码和 RV32E 高寄存器访问检查。按 [spec §3](spec.md#3-nemu-既有-p0-缺陷修复清单) 抑制错误写回、更新 trap 状态并对齐 `mepc`。
- 用 `make -C nemu -f scripts/ysyxsoc-ref.mk` 构建参考库，直接调用 `difftest_*` 单步核对 [L2 A 组的 RV32E 用例](verification-plan.md#a-p0-修复专项l2)。再执行 [L1 接口冒烟](verification-plan.md#l1-npc-接口冒烟)，验证 NPC 能加载重命名后的参考库并跑完 `dummy`。
- ~~若既有 `cpu-tests` DiffTest 任一用例失败，先排查 `inst.c` 改动。~~ 参考库单测或 `dummy` 失败时停止，分别排查指令行为与构建、加载、ABI 或差分错误。Checkpoint 0 不跑三种布局的完整回归。

---

## Slice 2：在 NEMU 补齐 RV32A、Zifencei、WFI、M/U 特权级与目标 CSR 组

- **涉及文件**：
  - `nemu/src/isa/riscv32/include/isa-def.h`
  - `nemu/src/isa/riscv32/inst.c`
  - `nemu/src/isa/riscv32/system/intr.c`
  - `nemu/configs/ysyxsoc.h`（新建）
  - `nemu/src/platform/ysyxsoc.c`（新建独立入口、MROM 与 SDRAM 访问）
  - `nemu/scripts/ysyxsoc.mk`（新建，产出独立可执行 `nemu/build/ysyxsoc/nemu-ysyxsoc`）
- **实现要点**：
  1. 提前提供最小可链接的独立入口与 MROM/SDRAM 模型，复位 PC 为 `0x20000000`。参考库中的 MMIO token、`difftest_*` 和 23-word 静态断言仍只属于参考库。独立版复用解释器，不能把参考库的外设输入当成自治模型。
  2. 用独立宏（如 `CONFIG_YSYXSOC_STANDALONE`）隔离新增 CPU 状态字段（`priv`、reservation、`mscratch`/`mtval`/`misa`/`mcounteren` 等），**保证 `make -C nemu -f scripts/ysyxsoc-ref.mk` 编译出的 `sizeof(CPU_state)` 仍严格等于 `23 * 4`**。
  3. 实现 `lr.w`/`sc.w` 与 9 条 `amo*.w`（遵守 `spec.md` §4.1 reservation 失效与 `mcause=4/6/7` 规则）。
  4. 实现 `fence.i`、`wfi`、`ebreak`（`mcause=3`）与 M/U 双特权级切换、U-mode 无视 `mstatus.MIE` 的 M-mode 中断使能、以及 §4.3 完整 CSR 读写与只读保护。
  5. 按 §4.4 填写 `mtval`，对 JAL/JALR 和 taken 分支的目标错位在源指令报错。独立版允许 32 个 GPR 和 §4.3 的完整 CSR。
- 执行 [L0 两条构建命令](verification-plan.md#3-回归命令汇总ubuntu-2204)，确认两个产物均能链接，参考库的 `sizeof(CPU_state) == 23 * 4` 静态断言通过。复查 Slice 1 的 RV32E 用例，防止独立版的寄存器和 CSR 配置影响参考库。

---

## Slice 3：实现独立模拟器 `nemu-ysyxsoc` 平台外设并跑通 L2 定向测试

- **涉及文件**：
  - `nemu/src/platform/ysyxsoc.c`（在 Slice 2 的入口上补齐外设与加载器）
  - `nemu/src/isa/riscv32/system/intr.c`、`nemu/scripts/ysyxsoc.mk`
- **实现要点**：
  1. 接入 CLINT（`msip`、`mtimecmp`、`mtime`）和 16550 UART，覆盖 DLAB 切换、发送空与 IIR 轮询。映射和访问宽度见 spec §5.1。
  2. 每个指令步令 `mtime` 加 1，`wfi` 不快进。按 `(priv == U || mstatus.MIE) && ((mie & mip) != 0)` 在指令边界仲裁中断，覆盖 `mret` 后立即挂起的情况。
  3. 支持 CLI：`--mrom`、`--sdram`、`--dtb`、`--dtb-addr`、`--max-insts`、`--exit-on-str`。按 spec §5.5 区分 UART 与诊断输出，记录中断来源及返回事件。
- 用独立模拟器运行 [L2 A/B 组](verification-plan.md#2-必测-corner-cases-清单) 的定向用例，逐项核对结果。超限未匹配退出串时必须返回非零。

---

## Slice 4：构建 RV32IMA NOMMU Linux v6.12 + DTB + bFLT `/init` + MROM Stub

本步可在 Slice 1～3 期间独立准备。`linux-ysyxsoc` 子模块维护软件源码和构建规则，NEMU 直接加载 `linux-ysyxsoc/build/images/` 中的三个文件。

### 从仓库根目录准备源码和工具链

首次使用或主仓更新子模块提交号后，检出主仓锁定的 Linux 工程版本。

```bash
git submodule update --init -- linux-ysyxsoc
```

按[首次准备步骤](https://github.com/waxberry-chen/linux-ysyxsoc/blob/08295f78d23f7e868f2bd3865d109c23538be16c/README.md#准备源码和工具链)校验并解压 Linux v6.12 到 `linux-ysyxsoc/linux-6.12/`，按 [SDK 说明](https://github.com/waxberry-chen/linux-ysyxsoc/blob/08295f78d23f7e868f2bd3865d109c23538be16c/toolchain/README.md) 安装用户态工具链。已有同版本源码和 SDK 时直接构建。以下检查需要 `fdtget` 和 `cpio`。

### 构建和检查镜像

从仓库根目录执行 `make -C linux-ysyxsoc -j10`。[子模块 Makefile](https://github.com/waxberry-chen/linux-ysyxsoc/blob/08295f78d23f7e868f2bd3865d109c23538be16c/Makefile) 使用 `configs/linux.config` 和 `board/Kconfig.board` 生成内核配置，将 `initramfs/init.c` 编译成 bFLT，按 `initramfs/initramfs.list` 将它与控制台设备一起打入内核。时间戳和内核构建身份固定。

1. **交叉工具链**。内核使用 `ARCH=riscv CROSS_COMPILE=riscv64-linux-gnu-`。stub 使用 `riscv64-linux-gnu-gcc`，用户态 `/init` 使用 `riscv32-buildroot-linux-uclibc-gcc`，两者都显式指定 `-march=rv32ima_zicsr_zifencei -mabi=ilp32`。镜像构建通过 PATH 查找工具，不依赖 `br/`。
2. **内核和根文件系统**。固定上游标签 `v6.12`。~~确认 `CONFIG_DRAM_BASE=0xa0000000`。~~ 按 [spec §5.4](spec.md#54-内核initramfs-与-init) 生成板级 Kconfig 与包含 `/dev/console`、`/init` 的清单。确认 `CONFIG_INITRAMFS_SOURCE` 指向清单。运行 `olddefconfig` 和 `Image` 时都传入同一个绝对路径的 `KBUILD_KCONFIG`。核对最终 `.config` 中的 `CONFIG_PAGE_OFFSET`、RV32、M-mode、8250 OF 和 CLINT 配置。
3. **检查入口与镜像**。用 `dtc` 编译设备树，用 `fdtget` 回读内存、timebase、CLINT、串口和 bootargs。检查 stub 不超过 4 KiB，复位后 `a0=0`、`a1=0xa1f00000`，跳转到 `0xa0000000`。从仓库根目录执行以下检查。

```bash
(
  set -e
  cd linux-ysyxsoc/build
  riscv64-linux-gnu-readelf -hA kernel/vmlinux obj/mrom_stub.elf
  riscv32-buildroot-linux-uclibc-readelf -hA obj/init.gdb
  riscv64-linux-gnu-nm -n kernel/vmlinux | grep -E ' (_start|_end)$'
  riscv64-linux-gnu-objdump -d obj/mrom_stub.elf
  riscv32-buildroot-linux-uclibc-objdump -d --disassemble=main obj/init.gdb
  riscv32-buildroot-linux-uclibc-flthdr -p obj/init
  test -x obj/init
  cpio -itv < kernel/usr/initramfs_data.cpio
  fdtget -tx images/board.dtb /memory@a0000000 reg
  fdtget -tu images/board.dtb /cpus timebase-frequency
  fdtget -tu images/board.dtb /clint@2000000 interrupts-extended
  fdtget -tu images/board.dtb /serial@10000000 clock-frequency
  fdtget -ts images/board.dtb /chosen bootargs
  sha256sum images/mrom_stub.bin images/board.dtb obj/init images/Image
)
```

4. **停止条件**。要求 ELF32、入口与 `_start` 都为 `0xa0000000`，`_end <= 0xa1f00000`，DTB 末端不越过 `0xa2000000`。~~用 `objdump` 抽查 `vmlinux` 与 `/init`。~~ 检查 bFLT 魔数和执行权限，用 `readelf`、`objdump` 检查转换前的用户态 ELF、stub ELF 及内核可执行代码，排除对 C/F/D/V 的依赖。跳过 Image 头中的数据字段，避免误判成压缩指令。任一检查失败先修正构建输入。

---

## Slice 5：在 `nemu-ysyxsoc` 跑通全链路启动并冻结基线数据

- 从仓库根目录执行 [L3 启动命令](verification-plan.md#l3-独立启动与验收slice-5)。要求同一次运行观察到用户态写入、MTI 抢占 U 态、返回原 PC 并继续执行，以及第二次写入。另跑一次超限负例。
- **排查顺序**
  1. 无输出时，先查 stub 跳转、`fence.i`、`mscratch`、PMP 探测以及 `.Lpmp_done` 读取 `mhartid`。~~前 200 条指令内应出现 earlycon 写。~~ BSS 清零发生在串口初始化前，应继续跟踪 earlycon 分频设置和 THR 写入。
  2. 卡在延时校准时，~~确认 `bootargs` 已带 `lpj=...`~~ 检查 `timebase-frequency`、HZ、`mtime` 推进和 CLINT 时钟源注册，避免固定 `lpj` 掩盖时钟问题。
  3. 停在 CLINT 初始化时检查 CPU 中断控制器、`interrupts-extended` 的 3 和 7、`msip` 与 `mtimecmp`。若只有 M 态 IRQ，查 `mret` 后的中断使能和用户态循环长度。
  4. `/init` 无输出时检查内置清单、bFLT、`/dev/console`、ttyS0 接管、`ecall` 参数及返回值，再查 UART 的 IER/IIR/LSR。
- **交付与清理**。回填内核和工具链版本、配置、实际命令、镜像大小和 SHA256、关键 PC、步数、耗时、分类计数和抢占恢复证据。汇总 L0～L3 结果，L1 只报告 `dummy` 的接口冒烟结果。通读完整 `git diff`，确认 `git status` 不含源码树副本、编译产物或临时调试文件。
