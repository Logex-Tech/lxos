# QingKe HPE 与线程切换（计划 3.0）

本文记录 QingKe V4 移植（`arch/riscv/qingke-v4/`）对 HPE 的处理方式和依据。依据是 WCH 的《QingKeV4 微处理器手册》和《CH32FV2x_V3x 参考手册》第 9.5 节，以及 MounRiver 自带 FreeRTOS 移植的做法。标为“待板上确认”的项还没有在真板子上验证。

## 手册给出的事实

- HPE 在进入中断时用一个周期把 16 个调用者保存的整数寄存器（`x1`、`x5`–`x7`、`x10`–`x17`、`x28`–`x31`）压入用户不可见的内部栈，`mret` 时再恢复。V4F 最多 3 层，V4B/V4C 2 层。HPE 不保存 FPU 寄存器。
- `INTSYSCR`（CSR `0x804`）：bit0 `HWSTKEN` 开启 HPE，bit1 `INESTEN` 开启嵌套，bit[3:2] `PMTCFG` 嵌套深度（只对 V4F 有效），bit4 `HWSTKOVEN` 控制 HPE 用满后是否继续响应中断，bit5 `GIHWSTKNEN` “关闭全局中断和硬件出栈”，手册说明它用于实时系统在中断中切换上下文，`mret` 后由硬件清除。
- PFIC 优先级用 `IPRIOR` 的 bit[7:5]（V4B/C/F），数值越小越优先。`PFIC_ITHRESDR` 的 bit[7:5] 是阈值：优先级数值不小于阈值的中断挂起后不执行，写 0 关闭阈值。`PFIC_GISR` bit8 表示正在执行中断，bit[7:0] 是当前嵌套层数（`0x01`、`0x03`、`0x07`……）。

## 移植的做法

1. **切换在软件中断中进行**，`SW_Handler` 优先级最低，只会打断线程。它是 naked 汇编，不使用 `WCH-Interrupt-fast`。
2. **进入时寄存器仍是线程的值**：HPE 只是复制，所以 `SW_Handler` 把全部寄存器保存到线程栈，保存内容与有无 HPE 无关，线程栈上不需要为 HPE 预留空间。
3. **置 `GIHWSTKNEN`**：`SW_Handler` 第二条指令后置位，使结尾的 `mret` 不从内部栈恢复被打断线程的寄存器（否则会覆盖新线程刚恢复的值），同时在切换期间关闭中断。无 HPE 时也置位，仅用于关中断。
4. **嵌套**：启动代码写 `INTSYSCR = 0x0F`（HPE、嵌套、V4F 8 级、`HWSTKOVEN = 0`）。HPE 用满 3 层后不再响应更高优先级的中断，直到有一层返回，所以所有 ISR 都可以用 `WCH-Interrupt-fast`，不需要把高优先级中断改成软件压栈。代价是第 4 层中断会被推迟。
5. **FPU**：HPE 不管 FPU。WCH GCC 为 `WCH-Interrupt-fast` 的 ISR 在软件中保存用到的 FPU 寄存器（已从反汇编确认：`SysTick_Handler` 只保存 `ft0`–`ft11`、`fa0`–`fa7`），`SW_Handler` 每次保存 `f0`–`f31` 和 `fcsr`。
6. **全局临界区选项**：手册只用 `INTSYSCR` 和优先级描述嵌套，没有说明 ISR 中清 `mstatus.MIE` 能否阻止更高优先级的中断嵌套进来。为避免依赖这一点，`arch.irq_lock_global: true` 时启动代码关闭嵌套（`INESTEN = 0`），ISR 之间不会互相打断，线程中用 `MIE` 加锁。

## 待板上确认

板上测试（`arch/riscv/qingke-v4/README.md` 的“在板子上运行”）覆盖以下各项：

- `GIHWSTKNEN` 确实让 `mret` 丢弃 HPE 帧，且内部栈层数正确回退：测试中发生数千次切换，若层数不回退，几次切换后就会出错。
- `PFIC_ITHRESDR` 能屏蔽 SysTick（IRQ 12）和软件中断（IRQ 14）：`test_lock` 检查加锁时两者保持挂起、解锁后执行。
- 阈值以上的中断在临界区内照常执行：`test_threshold`。
- 3 层嵌套（SysTick → `TEST_MID` → `TEST_HI`）与线程切换同时进行时寄存器不被破坏，并输出实际的最深嵌套层数。
- 解锁后等待软件中断挂起位清零的做法在硬件上有效（否则阻塞调用会读到错误的等待结果，测试会失败）。
