# Cortex-M 移植

实现 `kernel/include/lxos/port.h`，支持 ARMv7-M / ARMv7E-M（M3、M4、M4F、M7）和 ARMv6-M（M0、M0+）。内核种类由编译参数（`-mcpu`、`-mfloat-abi`）决定，不需要额外的宏。

| 文件 | 内容 |
| --- | --- |
| `lx_port_arch.h` | `LX_PORT_STACK_ALIGN`（8）、`LX_ISR`（空）、`LXOS_ARCH_*` 选项的默认值。 |
| `lx_port.c` | 临界区、栈帧初始化、PendSV 切换、SysTick tick、启动第一个线程。 |
| `lx_startup.c` | `Reset_Handler`：初始化 `.data`/`.bss`，有 FPU 时打开 CP10/CP11，调用 `main()`。 |
| `lxos_sections.ld` | 链接脚本的 `SECTIONS` 模板。生成的 `lxos.ld` 定义 `FLASH`、`RAM` 和可选的 `__lx_main_stack_size`，然后 `INCLUDE` 它。 |
| `cortex-*.yaml` | `arch` 层草稿，键名等配置系统的 schema 确定后再对齐。 |
| `test/` | QEMU 测试，见下文。 |

## 设计

- **切换**：PendSV，优先级最低。线程运行在 PSP 上（特权模式），中断和启动代码用 MSP。`lx_port_start_first()` 把 MSP 复位到向量表中的初始值，所以 `main()` 的栈在启动后被中断复用。
- **栈帧**（从保存的 `sp` 向上）：`r4-r11`，有 FPU 时再加 `EXC_RETURN` 和（线程用过 FPU 时）`s16-s31`，然后是硬件压栈的帧。FPU 采用惰性保存：`EXC_RETURN` 位 4 为 0 时才保存 `s16-s31`，`s0-s15` 由硬件按 `FPCCR.LSPEN` 惰性压栈。
- **临界区**：ARMv7-M 用 `BASEPRI`（`msr basepri_max`，嵌套时只升不降）。优先级数值小于 `LXOS_ARCH_IRQ_LOCK_PRIO` 的中断不受内核影响，也不能调用任何 `lx_*` 函数。ARMv6-M 没有 `BASEPRI`，用 `PRIMASK`。
- **tick**：SysTick，时钟源为 CPU 时钟，优先级最低。
- **向量表**由生成器写进 `lxos_gen.c` 的 `.vectors` 段：初始 SP 为 `__lx_main_stack_top`，再引用 `Reset_Handler`、`PendSV_Handler`、`SysTick_Handler`。

## 配置宏

这些宏由生成器从 `arch:` 映射写入 `lxos_config.h`，键名见 `arch/schema.yaml`：`arch.systick_clock_hz`、`arch.nvic_prio_bits`、`arch.irq_lock_prio`。

| 宏 | 默认值 | 含义 |
| --- | --- | --- |
| `LXOS_ARCH_SYSTICK_CLOCK_HZ` | 无，必须给出 | SysTick 输入时钟，来自 board 层的时钟树。时钟除以 `LXOS_KERNEL_TICK_HZ` 必须在 1 到 2^24 之间，否则编译报错（例如 216 MHz 时 tick 不能低于 13 Hz）。 |
| `LXOS_ARCH_NVIC_PRIO_BITS` | 4 | NVIC 实现的优先级位数（STM32 为 4），来自 soc 层。 |
| `LXOS_ARCH_IRQ_LOCK_PRIO` | 4 | 内核临界区屏蔽的最高中断优先级（1 到 2^bits - 1）。 |
| `LXOS_ARCH_IRQ_LOCK_GLOBAL` | 未实现 | 以后的选项：ARMv7-M 上也用 `PRIMASK`。 |

## 测试

`xmake test` 在 QEMU 上运行 `test_port_cortex_{m0,m3,m4f,m7}`（`microbit`、`mps2-an385`、`mps2-an386`、`mps2-an500`），需要 `arm-none-eabi-gcc` 和 `qemu-system-arm`。`xmake f` 检查这两个程序（`cortex_m_qemu` 选项），缺少任何一个时不创建这 4 个目标，`xmake test` 只运行 host 测试。每个测试把移植和 `kernel/src` 一起编译，并用 `lxos.link` 编译生成的 `lxos_gen.c`（线程表和向量表）、链接生成的 `lxos.ld`。这些文件来自 `cortex-*.yaml` 和 `test/<machine>.yaml`（SysTick 时钟、`soc.memory`、测试用的 `soc.irqs`、内核选项和线程）。`test/port_test.c` 定义 `HardFault_Handler` 等 CMSIS 名字，覆盖向量表中的弱别名。它检查

- 临界区嵌套、屏蔽 SysTick 和 PendSV，以及阈值以上的中断仍然运行（`ctl` 线程，优先级 2；中断是 `mps2.yaml` 中的 `TEST_HI`、`TEST_LO`）；
- 四个同优先级的 worker 共享 CPU：`kernel.timeslice_ms` 不为 0 时靠时间片轮转，为 0 时 worker 在被抢占后自己 `lx_thread_yield()`；同时 `ctl` 每 3 tick 被软件定时器回调中的 `lx_isr_sem_give` 唤醒、抢占它们。被抢占时 `r0-r12`、`lr`、`s0-s31` 保持不变（`test/regcheck.S`），FPU 线程和非 FPU 线程混合运行；
- 定时器唤醒次数与经过的 tick 一致，每个 worker 至少被抢占 5 次，worker 入口返回后线程正常退出。

结果通过 semihosting 输出，退出码 0 表示通过。
