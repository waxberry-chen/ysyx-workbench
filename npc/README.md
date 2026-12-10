# NPC

RV32E 处理器（`ysyx_core → AXI4 adapter/arbiter → router/CLINT → ysyx_25030087`）接入 `ysyxSoC` 的 Verilator 仿真与验证目录。

## 目录结构

- `vsrc/`：在役处理器 RTL，完整源闭包见 [filelist-soc.f](filelist-soc.f)
- `csrc/`：Verilator C++ 仿真框架（`main.cpp`、MROM/Flash/PSRAM 模型、实时 UART 解码、CLINT 参考模型与 NEMU DiffTest）
- `sim/`：仿真专用被动绑定（[soc_monitor.sv](sim/soc_monitor.sv)，不进入综合）
- `tests/`：独立模块单测（UT），入口见 [tests/Makefile](tests/Makefile)
- `flow/`：CPU 子系统综合与 STA（DC/PrimeTime）脚本
- `build/`：全部可随时重建的编译产物（`make clean` 直接清理）

## 日常构建

在 `npc/` 下运行：

```sh
make help
make build                                # 默认 SOC_BOOT=flash-sram
make run                                  # 跑默认 AM dummy 镜像（需先由 AM 生成）
make run DIFF=1 TRACE=1                   # 开启 NEMU DiffTest 并生成 build/flash/wave.fst
make run IMG=/path/to/app.bin DIFF=1      # 指定自定义 raw .bin 镜像
make lint                                 # 检查 filelist-soc.f RTL 闭包
make clean                                # 清理 npc/build
```

### 启动布局参数 `SOC_BOOT`

AM 与 NPC 共用同一个 `SOC_BOOT` 变量（默认 `flash-sram`）：

| `SOC_BOOT` | 硬件复位地址 | 构建目录 | 默认运行存储 |
| --- | --- | --- | --- |
| `flash-sram`（默认） | `0x30000000`（Flash） | `build/flash/` | 从 Flash 启动并搬运到 SRAM |
| `flash-psram` | `0x30000000`（Flash） | `build/flash/`（与上共用） | 从 Flash 启动并搬运到 PSRAM |
| `mrom` | `0x20000000`（MROM） | `build/mrom/` | 从 MROM 启动，使用 SRAM |

## 从 AbstractMachine 运行程序

在主仓库根目录或对应 workload 目录运行（默认 `SOC_BOOT=flash-sram`，默认开启 DiffTest，可用 `DIFF=0` 关闭）：

```sh
# 跑单个 CPU test（默认 flash-sram + DiffTest）
make -C am-kernels/tests/cpu-tests ARCH=riscv32e-ysyxsoc ALL=dummy run

# 指定 flash-psram 或 mrom
make -C am-kernels/tests/cpu-tests ARCH=riscv32e-ysyxsoc SOC_BOOT=flash-psram ALL=dummy run
make -C am-kernels/tests/cpu-tests ARCH=riscv32e-ysyxsoc SOC_BOOT=mrom ALL=dummy run

# 透传仿真器参数（例如导出 FST 波形或 commit trace）
make -C am-kernels/tests/cpu-tests ARCH=riscv32e-ysyxsoc ALL=hello-str \
  ARGS="--trace $PWD/npc/build/flash/hello.fst --commit-trace $PWD/npc/build/flash/hello.csv" run
```

运行期间，UART TX 引脚的串行输出会**实时打印到终端**。波形可用 `gtkwave npc/build/flash/wave.fst` 查看。

## 直接调用仿真器

编译完成后可直接运行二进制查看全部 CLI 选项：

```sh
./build/flash/VysyxSoCFull --help
```

常用参数：`--flash FILE` / `--mrom FILE`、`--diff REF.so`、`--trace FILE.fst`、`--commit-trace FILE`、`--max-cycles N`（默认 `0` 不限周期）、`--uart-bit-cycles N`（默认 `16`）。

## 模块单测（UT）

模块单测与顶层仿真构建解耦，独立在 `npc/tests/` 下运行：

```sh
make -C tests            # 查看所有模块单测目标
make -C tests all        # 运行全部 13 项模块单测
make -C tests ifu exu    # 运行指定模块单测
```
