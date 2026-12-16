# Checkpoint 0 Runbook：Ubuntu 端分步执行手册

> 本手册面向 Ubuntu 22.04 端的实现与验证执行者。
>
> **强制执行红线（每个 Slice 必须遵守）**：
> 1. **可读性优先**：保持正常缩进、空行与单行单语句，禁止高密度单行压缩写法（如多个赋值/`if` 挤一行、多层嵌套三元表达式）；
> 2. **禁止大范围重构**：只改本 Slice 列出的目标文件与相关函数，禁止顺手重写无关模块或改动既有风格；
> 3. **每步必做可读性 Review**：每个 Slice 跑通验收命令后，**先执行 `git diff` 通读本步改动做一次可读性 Review**（清理冗余、整理晦涩逻辑、确认无无关改动），确认人类可直接看懂后再进入下一个 Slice。

---

## Slice 1：规整 NEMU 构建脚本命名并修复 4 处 P0 隐藏 Bug（不改既有 DiffTest ABI）

- **涉及文件**：
  - `nemu/scripts/ysyxsoc.mk` → 重命名为 `nemu/scripts/ysyxsoc-ref.mk`（`OUT := $(ROOT)/build/ysyxsoc-ref`，产出 `nemu-ysyxsoc-ref.so`）
  - `npc/Makefile`（`NEMU_REF` 改为 `../nemu/build/ysyxsoc-ref/nemu-ysyxsoc-ref.so`，`soc-ref` 改为 `-f scripts/ysyxsoc-ref.mk`）
  - `docs/workflow/README.md`（同步脚本名引用）
  - `nemu/src/isa/riscv32/inst.c`
  - `nemu/src/isa/riscv32/system/intr.c`
- **实现要点**：
  1. 先完成 `ysyxsoc.mk` → `ysyxsoc-ref.mk` 与 `nemu-ysyxsoc-ref.so` 的命名规整。
  2. `csrrw`/`csrrs`/`csrrc` 改为直接用 `BITS(s->isa.inst, 31, 20)` 提取无符号 12-bit CSR 地址，不再使用符号扩展的 `immI()`。
  3. `srl` 改为 `src1 >> BITS(src2, 4, 0)`。
  4. `div`/`divu`/`rem`/`remu` 按 `spec.md` §3 补全除零与 `INT32_MIN / -1` 处理。
  5. `isa_raise_intr()` 强制 `cpu.csr.mepc = epc & ~3u`；在 `CONFIG_YSYXSOC` 下将未知指令与未知/无权限 CSR 统一转为精确非法指令 trap（`mcause = 2`），不再触发 `assert(0)` / `INV()`。
- **验收命令**：
  ```bash
  make -C nemu -f scripts/ysyxsoc-ref.mk
  make -C npc run SOC_BOOT=flash-sram DIFF=1
  ```
- **停止条件**：若既有 `cpu-tests` DiffTest 任一用例失败，先排查 `inst.c` 改动，禁止跳过进入 Slice 2。

---

## Slice 2：在 NEMU 补齐 RV32A、Zifencei、WFI、M/U 特权级与目标 CSR 组

- **涉及文件**：
  - `nemu/src/isa/riscv32/include/isa-def.h`
  - `nemu/src/isa/riscv32/inst.c`
  - `nemu/src/isa/riscv32/system/intr.c`
  - `nemu/configs/ysyxsoc.h`（新建）
  - `nemu/scripts/ysyxsoc.mk`（新建，产出独立可执行 `nemu/build/ysyxsoc/nemu-ysyxsoc`）
- **实现要点**：
  1. 用独立宏（如 `CONFIG_YSYXSOC_STANDALONE`）隔离新增 CPU 状态字段（`priv`、reservation、`mscratch`/`mtval`/`misa`/`mcounteren` 等），**保证 `make -C nemu -f scripts/ysyxsoc-ref.mk` 编译出的 `sizeof(CPU_state)` 仍严格等于 `23 * 4`**。
  2. 实现 `lr.w`/`sc.w` 与 9 条 `amo*.w`（遵守 `spec.md` §4.1 reservation 失效与 `mcause=4/6/7` 规则）。
  3. 实现 `fence.i`、`wfi`、`ebreak`（`mcause=3`）与 M/U 双特权级切换、U-mode 无视 `mstatus.MIE` 的 M-mode 中断使能、以及 §4.3 完整 CSR 读写与只读保护。
  4. 完善 `mtval` 在每类异常中的赋值（§4.4）。
- **验收命令**：
  - 编译 `nemu-ysyxsoc-ref.so`（确认 `_Static_assert(sizeof(CPU_state) == 23*4)` 仍通过）和 `nemu-ysyxsoc`。

---

## Slice 3：实现独立模拟器 `nemu-ysyxsoc` 平台外设并跑通 L2 定向测试

- **涉及文件**：
  - `nemu/src/platform/ysyxsoc.c`（新建）
  - `nemu/scripts/ysyxsoc.mk`
- **实现要点**：
  1. 映射 4 KiB MROM (`0x2000_0000`)、32 MiB SDRAM (`0xa000_0000`)、CLINT (`0x0200_0000`: `msip`/`mtimecmp`/`mtime`) 与 16550 UART (`0x1000_0000..0x1000_0007`)。
  2. 实现指令循环中的 CLINT 递增与 `isa_query_intr()` 检查（严格遵守 `priv == U || mstatus.MIE`）。
  3. 支持 CLI：`--mrom`、`--sdram`、`--dtb`、`--dtb-addr`、`--max-insts`、`--exit-on-str`，结束时打印执行指令数与中断/异常计数。
- **验收命令**：
  - 编写并运行 `verification-plan.md` §2 中 A/B 类定向测试（`mhartid`/只读 CSR 写/PMP 探测/RV32M 边界/RV32A reservation/U-mode 中断与 `ecall`），全部 PASS。

---

## Slice 4：构建 RV32IMA NOMMU Linux v6.12 + DTB + bFLT `/init` + MROM Stub

- **构建工作目录**：在仓库外或被 `.gitignore` 忽略的 `build/` 目录（如 `build/linux-cp0/`）拉取 Linux v6.12 / Buildroot，避免把数万个内核文件带进 Git。
- **实现要点**：
  1. 使用支持 `rv32ima_zicsr_zifencei` + `ilp32` 的交叉工具链（内核）及 Buildroot NOMMU `BINFMT_FLAT` 工具链（`/init`）。
  2. 按 `spec.md` §5.2~5.4 生成 `mrom_stub.bin`、`board.dtb` 与内嵌 initramfs 的 `Image`（确认 `CONFIG_DRAM_BASE=0xa0000000` 且 `readelf -h vmlinux` 入口地址为 `0xa0000000`）。
  3. 用 `objdump` 抽查 `vmlinux` 与 `/init` 不含 RVC 16-bit 压缩指令与浮点指令。
- **停止条件**：若 `vmlinux` 链接地址不是 `0xa0000000`，或包含非法扩展指令，先修正 `.config` / 工具链参数再运行仿真。

---

## Slice 5：在 `nemu-ysyxsoc` 跑通全链路启动并冻结基线数据

- **验收命令**：执行 `verification-plan.md` §3 的 L3 命令。
- **排查顺序（如卡死或异常）**：
  1. 无任何输出 → 开启 NEMU 指令/异常 trace，检查 MROM 跳转后的前 200 条指令（`fence.i` → `mscratch` → PMP 探测 → `mhartid` → `earlycon` 串口写）。
  2. 卡在 `calibrate_delay` → 确认 `bootargs` 已带 `lpj=...`。
  3. 停在 `clint` 初始化 → 检查 DTS `interrupts-extended` (3 和 7)、`timebase-frequency` 及 CLINT `msip` 写处理。
  4. 启动 `/init` 失败 → 检查 `CONFIG_BINFMT_FLAT=y`、`/init` 是否为有效 bFLT 格式（`file init` 显示 `BFLT executable`）、以及 `mret` 降 U-mode 和 `ecall` (`mcause=8`) 处理。
- **交付与清理检查**：
  - 将冻结结果（内核版本、镜像大小、总启动指令数、timer 中断次数、实测命令与输出摘要）回填到 `docs/specs/nommu-linux/checkpoint-0-nemu-baseline/`；
  - 确认 `git status` 不含内核源码树或大二进制产物，通读完整 `git diff` 并核对既有 `nemu-ysyxsoc-ref.so` 与 `cpu-tests` 回归绿灯。
