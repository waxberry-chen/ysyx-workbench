# 规格与双机协同开发流程（Specs）

本目录存放各阶段微架构演进的规格文档、验证计划与执行手册。核心原则与[开发约定](../workflow/README.md)一致：**文档交付后，无需依赖聊天记录，人和 coding agent 只读源码、Makefile 与本目录文档即可独立实现、集成和验收。**

## 1. 双机分工模型

本工程采用 **MacBook（设计、规格与模块级单测端）+ Ubuntu 22.04（全系统集成、实现与验证端）** 的双机异步开发流：

| 维度 | MacBook 端（Apple Silicon） | Ubuntu 22.04 端（系统仿真主机） |
| --- | --- | --- |
| **核心职责** | 架构设计、Spec / Verification Plan / Runbook 收敛；无阻塞的独立模块 RTL 撰写与模块级单测 | Coding agent 按文档完成核内集成、跨层实现、全系统仿真、DiffTest 与综合/STA 验收 |
| **可用本地验证** | `gmake -C npc lint`<br>`gmake -C npc/tests <target>` / `all`<br>`python3 npc/tests/synthesis_scope_check.py` | 上述全部 + `make -C npc build/run`、AM 交叉编译、`am-kernels` + NEMU DiffTest、`npc/flow/`（DC/PT） |
| **明确边界** | 不依赖 `ysyxSoCFull.v`、NEMU `nemu-ref.so` 或 DC/PT；**不**为适配 macOS 修改主干 Makefile | 负责所有需要全系统联调、跨层对齐和最终合并主干前的完整门禁 |

### MacBook 端可承担的无阻塞工作

只要改动不依赖外部 SoC 生成产物或 NEMU 参考库，均可在 MacBook 端直接推进到绿灯再交接：

1. **规格与契约收敛**：对照 `npc/vsrc/` 与 `docs/ref-design-src/core/`，敲死模块边界、状态机、握手规则、异常/重定向优先级及跨层契约。
2. **独立 RTL 模块撰写与 SVA 断言**：编写新增子模块及其 `ifndef SYNTHESIS` 接口断言，确保 `gmake -C npc lint` 通过。
3. **模块级单测（UT）**：在 `npc/tests/` 编写或扩充纯 Verilator SV/C++ testbench（含边界场景与随机背压/延迟测试），用 `gmake -C npc/tests <target>` 提前跑通。

> **平台隔离提醒**：macOS 系统自带 `/usr/bin/make` 为 GNU Make 3.81，本地运行请显式使用 Homebrew 的 `gmake`；不要为了迁就 macOS 去改动主干 `Makefile` 或 `abstract-machine/` 的工具链配置。

## 2. 单个特性目录结构

每项独立演进在 `docs/specs/<topic>/` 下维护，推荐包含三份可执行文档：

```text
docs/specs/
├── README.md
└── <topic>/
    ├── spec.md               # 架构、接口与精确语义规格
    ├── verification-plan.md  # 分级验证计划与 Pass/Fail 门禁
    └── runbook.md            # 面向 Ubuntu 端 coding agent 的分步执行手册
```

简单改动可酌情合并，但以下关键要素不得省略：

### `spec.md`（架构与接口契约）

- **目标与 Non-goals**：明确本次引入什么、参考了 `docs/ref-design-src/core/` 的哪些思路，以及**明确不做什么**（防止实现阶段范围蔓延）。
- **接口增删表**：遵循[开发约定](../workflow/README.md)第 2 节，显式列出 RTL 顶层端口、DPI、Makefile、AM/NEMU 跨层契约的新增、删除与影响面（无变更则明确写“无”）。
- **微架构与精确语义**：
  - 模块划分、关键状态机与 `valid/ready` 握手/背压保持规则；
  - `redirect / flush` 与在途事务的交互、过期响应丢弃策略；
  - 异常、中断、`mret` 与分支误预测同时发生时的优先级定义；
  - 复位行为及对 `nemu/`、`abstract-machine/` 的同步要求。
- **必写 SVA 断言清单**：提前列出每个模块边界必须内嵌的协议与安全不变量。

### `verification-plan.md`（分级验证计划）

按四层给出可执行命令、覆盖场景与通过标准：

- **L0 静态门禁**：`make -C npc lint`、`python3 npc/tests/synthesis_scope_check.py`。
- **L1 模块单测**：`npc/tests/` 新增/回归目标，明确必测 corner cases（单周期/多周期背压、同周期满队列读写、flush 撞响应等）；MacBook 端已跑通的项标注状态。
- **L2 系统级功能与 DiffTest**：`am-kernels/tests/cpu-tests`（按需覆盖 `flash-sram` / `flash-psram` / `mrom`）、异常/中断及 `klib` 专项用例的具体运行命令。
- **L3 性能与 PPA（按需）**：`microbench` 周期/IPC 基线、以及 `npc/flow/` 综合面积与时序回归目标。

### `runbook.md`（Ubuntu 端执行手册）

- **垂直切片拆分**：将实现拆分为 3～6 个可独立编译验收的小步（Slice），每步写明：`涉及文件 -> 实现要点 -> 本步验收命令 -> 失败排查/停止条件`。
- **编码可读性与范围红线**：严格遵守[开发约定](../workflow/README.md)第 3、4 节——保留正常缩进与分行（禁止多语句挤一行或高密度压缩代码）、禁止借题发挥做大范围无关重构；**每完成一个 Slice 通过验收后，立即通读该步 `git diff` 做一次可读性 Review，确认清晰可控后再进入下一 Slice**。
- **交付与清理检查**：对齐[开发约定](../workflow/README.md)第 3、4 节——不留试错残留、不保留兼容层或临时对比开关、交付前通读完整 `git diff` 并记录实际执行的验证命令与结果。

## 3. 跨机同步与交接约定

1. **以 Git 为唯一交接载体**：MacBook 端完成 Spec/Plan 以及已通过 L0/L1 的独立模块与 UT 后提交到特性分支；Ubuntu 端拉取分支继续集成与 L2/L3 验证。
2. **保持保守的 SV 子集**：MacBook 与 Ubuntu 22.04 的 Verilator 版本可能存在差异，新增 RTL 与 testbench 沿用 `npc/vsrc/` 和 `npc/tests/` 中已验证过的 SystemVerilog 写法。
3. **验证结论回填**：Ubuntu 端完成最终验证后，如涉及架构取舍变更或 PPA 对比结论，将最终结果简洁回填到对应 `docs/specs/<topic>/` 或 `docs/notes/`，确保文档与主干代码长期一致。
