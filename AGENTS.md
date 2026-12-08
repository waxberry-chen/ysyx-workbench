# 工程概览

这是“一生一芯”软硬件协同 SoC 工程。处理器 RTL 通过 Verilator 驱动 C++ 仿真，波形使用 GTKWave 查看；软件经 AbstractMachine 可运行于 NEMU 或 NPC。

## 主要目录

- `npc/`：RV32E 处理器 RTL、ysyxSoC 仿真 harness 与构建脚本。日常 Make 入口、镜像、DiffTest 和 FST 波形见 [NPC 使用说明](npc/README.md)。
- `nemu/`：支持多 ISA 的全系统 C 模拟器，包含监视器、设备模型和 DiffTest 参考端接口；不应仅视为 NPC 的差分测试工具。
- `abstract-machine/`：面向不同 ISA/平台的硬件抽象层及 `klib`，涵盖程序运行、I/O、异常/上下文、虚存和多处理扩展；负责连接上层程序与 NEMU/NPC。
- `am-kernels/`：基于 AbstractMachine 的测试、benchmark 和示例 kernel/application，分别位于 `tests/`、`benchmarks/`、`kernels/`。
- `docs/lectures/`：从官方讲义重组的 PA 与 ysyx 学习笔记，用于梳理目标和实现路径；具体接口及验收要求仍以当前官方讲义和代码为准。
- `docs/notes/`：长期目标与面向读者的阶段性总结。

`build/`、Verilator 生成文件和 `*.fst`/`*.vcd` 是构建产物，不是手写源码。

## 开发入口

- 开始或接手改动时阅读[开发约定](docs/workflow/README.md)，按其中的可读性和验证规则检查最终改动。
- 运行 AM workload 时，从程序目录进入。CPU 用例选择见 [cpu-tests Makefile](am-kernels/tests/cpu-tests/Makefile)，当前 SoC 的运行示例见 [NPC 使用说明](npc/README.md)。

## 修改约定

- 先阅读目标目录的 `Makefile`、脚本和相邻实现，避免假设平台、ISA 或生成流程。
- 保持 RTL、仿真 harness、NEMU 参考行为及 AM 平台接口一致；跨层改动需检查所有受影响目录。
- 不编辑或提交构建产物，不覆盖工作区中与当前任务无关的已有改动。
