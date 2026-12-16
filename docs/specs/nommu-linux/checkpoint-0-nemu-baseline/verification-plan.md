# Checkpoint 0 Verification Plan：NEMU 修复与独立 no-MMU Linux 黄金基线

## 1. 分级验证矩阵

| 层级 | 验证目标 | 执行端 | 通过标准 |
| --- | --- | --- | --- |
| **L0 静态与编译检查** | `nemu-ysyxsoc-ref.so` 与 `nemu-ysyxsoc` 均无新增告警编译通过 | Ubuntu 22.04 | `-Wall -Wextra` 零新增 warning，链接无未定义符号 |
| **L1 回归隔离门禁** | 既有 `nemu-ysyxsoc-ref.so`（`0x534f4317`）与 NPC RV32E DiffTest 零回归 | Ubuntu 22.04 | `make -C npc run SOC_BOOT=flash-sram DIFF=1` 与 `cpu-tests` 核心用例全过 |
| **L2 NEMU ISA/特权级定向测试** | 验证 4 处 P0 修复 + RV32A + M/U 特权级 + CSR + CLINT | Ubuntu 22.04 | 全部定向汇编/C 测试在 `nemu-ysyxsoc` 上 100% 通过 |
| **L3 独立 no-MMU Linux 启动验收** | 冻结软件栈在 `nemu-ysyxsoc` 上完整启动至 U-mode `/init` | Ubuntu 22.04 | 输出内核启动日志 + `INIT_STAGE1_WRITE_OK` + `YSYX_LINUX_BOOT`，且记录中断次数 ≥ 2 与总指令数 |

---

## 2. 必测 Corner Cases 清单

### A. P0 修复专项（L2）
1. **高地址只读 CSR 读取**：`csrr a0, mhartid` (`0xf14`)、`mvendorid` (`0xf11`)、`marchid` (`0xf12`)、`mimpid` (`0xf13`) 返回 `0`，不得触发 `assert(0)`。
2. **只读 CSR 写保护**：
   - `csrrw x0, mhartid, x1` / `csrrs x0, mhartid, x1`（`rs1 != 0`）必须触发 `mcause = 2` 且 `mtval = inst`；
   - `csrrs a0, mhartid, x0` / `csrrsi a0, mhartid, 0`（无写意图）必须成功读出 `0` 且不 trap。
3. **PMP 探测精确 trap**：按 Linux `head.S` 逻辑临时设置 `mtvec` 后执行 `csrw pmpaddr0, t0`，必须干净进入 trap（`mcause = 2`）并由 handler 返回继续执行。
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

### C. 独立 no-MMU Linux 全链路验收（L3）
7. 运行 `nemu-ysyxsoc --mrom mrom_stub.bin --sdram Image --dtb board.dtb --dtb-addr 0xa1f00000 --exit-on-str "YSYX_LINUX_BOOT" --max-insts 100000000`：
   - 串口输出包含：
     - `Linux version 6.12` 启动 banner；
     - `earlycon` 与 `ttyS0` 初始化信息；
     - `clint` clocksource / clockevent 注册成功；
     - `Run /init as init process`；
     - `INIT_STAGE1_WRITE_OK`；
     - `YSYX_LINUX_BOOT`。
   - 打印统计摘要：总执行指令数、timer 中断触发次数（必须 `>= 2`）、异常/系统调用次数、启动耗时（预期 `< 5s`）。
8. **RTL 启动预算校准**：记录 `Image` 大小、DTB 大小、从复位到 `YSYX_LINUX_BOOT` 的总指令数（目标尽量压在 `<= 25M` 条指令以内，方便 Checkpoint 4 RTL 仿真）。

---

## 3. 回归命令汇总（Ubuntu 22.04）

```bash
# L0: 编译 DiffTest 参考库与独立 ysyxSoC 模拟器
make -C nemu -f scripts/ysyxsoc-ref.mk
make -C nemu -f scripts/ysyxsoc.mk

# L1: 确认既有 NPC RV32E DiffTest 零回归（经 npc/Makefile 自动调用 ysyxsoc-ref.mk）
make -C am-kernels/tests/cpu-tests ARCH=riscv32e-ysyxsoc SOC_BOOT=flash-sram ALL=dummy image
make -C npc run SOC_BOOT=flash-sram DIFF=1

# L3: 独立启动冻结 Linux 镜像（示例路径按实际构建目录调整）
./nemu/build/ysyxsoc/nemu-ysyxsoc \
  --mrom  build/linux-cp0/mrom_stub.bin \
  --sdram build/linux-cp0/Image \
  --dtb   build/linux-cp0/board.dtb \
  --dtb-addr 0xa1f00000 \
  --exit-on-str "YSYX_LINUX_BOOT" \
  --max-insts 100000000
```
