## 这是人类笔记, coding agent 忽略. 

checkpoint 1 主要需要做 nemu 相关. 实际上现在的 nemu 和当初手动开发时有大不同. 这阶段做完有三个入口: 

- nemu/ 下 make run, 传统 PA 入口, with sdb, monitor, nemu 作为 dut 和 spike 等等 difftest 的 difftest框架, 以及外设方面专有的 uart, timer, keyboard, SDL/VGA. 功能非常全, 非常重. 
- nemu-ysyxsoc-ref.so: dynamic linking 用的动态库, 带有 DiffTest API, 用于 npc 仿真时仿真框架 dlopen()/dlsym() 访问, 和 golden model 进行差分测试. 
- nemu-ysyxsoc 可 native 运行轻量版本, NEMU 的 CPU 解释器复用 + 轻量 SoC 兼容外壳 (内存映射: 必要的 4KiB mrom + 32 MiB SDRAM; CLINT; UART16550), 用于在改造 nemu 到达可运行 linux 程度后 用于测试运行 Linux 内核/DTB/rootfs(根文件系统) workload. 相当于之前手工构建 nemu 调试, 只是感觉现在 ai 时代, 这种简单 emulator 不需要那么多东西来 debug 手搓调试了... 


以及剩下的 nemu bug fix 

- CSR 寄存器地址在 Zicsr 指令中被符号扩展. 
- srl 移位未裁剪 src2 低 5 位. 毕竟 src 是 uint32_t (word_t) 类型. 
- 除法和取模 无除零和溢出处理. (RV32M 定义除 0 和溢出都不触发 exception, 不触发 trap)
- 非法指令精确异常, 而不是暂停仿真. 

和 feature 补充: 

- RV32A: 9 条 AMO, lr.w 和 sc.w
- fence/fence.i 的明确行为. emulator 中应该直接 nop? 不涉及访存前后问题以及前端冲刷. 
- wfi
- ebreak 作为 breakpoint 异常. (~~AM 应该也要对应修改, 加 linux 版本的, nemu_trap() 不编译成 ebreak~~, 实则现在硬件 SoC 已经不依赖 AM. 真实 linux 跑完后不会停机, /init 之后一般空循环. 并且 ebreak 一般被占用位 mcause = 3 的断点异常, 不能当成停机标志. )
- 新的退出机制. --exit-on-str "string". 
- M+U 的 trap, ecall, mret, 中断使能规则. 
- 新 CSRs
- 可运行 NEMU SoC 模型. 
    - SoC 的 平台的内存外设 模型. 
    - mrom_stub.S 简短启动 stub 代码. 
    - 设备树相关文件, DTS, DTB. 
- linux 内核配置. (linux Kconfig)

