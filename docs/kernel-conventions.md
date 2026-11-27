# lxos 内核约定

本文记录内核代码的约定，以及内核与配置系统之间的接口。实现计划和决定的来由见 Amp 文档“lxos 内核实现计划（MVP）”第五节。

## 目录

| 路径 | 内容 |
| --- | --- |
| `kernel/include/lxos/` | 公共 API 头文件。应用只包含 `lxos/lxos.h`。 |
| `kernel/include/lxos/port.h` | 内核与架构移植之间的接口。 |
| `kernel/src/` | 可移植的内核实现，每种对象一个文件。 |
| `components/<name>/schema.yaml` | 组件的配置 schema。内核的是 `components/kernel/schema.yaml`。 |
| `xmake/` | 配置系统：YAML 加载、合并、校验和生成器（`xmake/modules/lxos/config/`）、`lxos.config` 规则和 `xmake lxos` 插件。见 `docs/config.md`。 |
| `arch/<isa>/<core>/` | 一种内核的移植：`arch` 层 YAML、移植 C 代码和汇编、`lx_port_arch.h` 放在同一目录。例如 `arch/riscv/qingke-v4/`。 |
| `arch/host/` | 在 Linux 上运行内核单元测试的移植，只用于开发。 |
| `soc/`、`boards/` | 同样把 YAML 和对应的 C 代码放在同一目录。 |
| `third_party/` | 厂商的 CMSIS 设备头文件。 |
| `tests/kernel/` | host 单元测试，文件名为 `test_*.c`，由 `xmake test` 运行。 |

## 命名

- 线程上下文中调用的 API 用 `lx_` 前缀，例如 `lx_sem_take`。
- ISR 中调用的 API 用 `lx_isr_` 前缀，例如 `lx_isr_sem_give`。`lx_isr_*` 函数从不阻塞。ISR 只能调用 `lx_isr_*` 函数和 `lxos/tick.h` 中的只读函数。
- 移植层函数用 `lx_port_` 前缀。
- 配置宏用 `LXOS_` 前缀：内核选项是 `LXOS_KERNEL_*`，组件开关是 `LXOS_COMPONENT_*`，架构选项是 `LXOS_ARCH_*`。
- 类型用 `struct lx_xxx`，不用 typedef 隐藏结构体。函数指针和整数类型用 `lx_xxx_t`。

## 语义

- **优先级**：0 最高。优先级个数由 `LXOS_KERNEL_MAX_PRIORITIES` 配置，软件不设下限，实际限制由 RAM 决定。MVP 的就绪位图是一个 32 位字，所以上限是 32。空闲线程使用最低优先级。
- **时间**：所有超时和延时都以 tick 为单位。`lx_ms_to_ticks()` 向上取整，`lx_ticks_to_ms()` 向下取整。`LX_NO_WAIT` 表示不等待，`LX_WAIT_FOREVER` 表示一直等待。tick 计数会回绕，比较时用 `lx_tick_before()`。
- **错误码**：`LX_OK` 为 0，错误为负数，见 `lxos/types.h`。
- **内存**：内核不使用堆。所有对象和线程栈由调用方提供，通常是静态变量或生成的 `lxos_gen.c`。
- **上下文切换**：总是延迟执行。内核设置 `lx_next_thread` 后调用 `lx_port_pend_switch()`，由最低优先级的切换中断（Cortex-M 的 PendSV、QingKe 的软件中断）完成切换。所以 `lx_isr_*` 函数不需要中断进入和退出钩子。
- **临界区**：`lx_port_irq_lock()` 在有优先级阈值的硬件上只屏蔽内核阈值及以下的中断（Cortex-M3 及以上用 `BASEPRI`，QingKe 用 PFIC 阈值）。高于阈值的中断不受内核影响，也不能调用任何内核 API。

## 与配置系统的接口

### 内核选项

生成器为 `kernel` 组件的每个键输出一个宏，使用 schema 中的默认值，所以内核不自己提供默认值。`lxos/config.h` 检查必需的宏，缺少时报错。

| 宏 | 含义 |
| --- | --- |
| `LXOS_KERNEL_TICK_HZ` | tick 频率。 |
| `LXOS_KERNEL_MAX_PRIORITIES` | 优先级个数，1 到 32。 |
| `LXOS_KERNEL_TIMESLICE_MS` | 同优先级时间片长度，0 表示关闭时间片轮转。 |
| `LXOS_KERNEL_IDLE_STACK_SIZE` | 空闲线程栈的字节数。 |

### 组件开关

`components` 列表中的每个对象类型生成一个 `LXOS_COMPONENT_<NAME>` 宏，值为 0 或 1：`SEM`、`MUTEX`、`QUEUE`、`EVENT`、`TIMER`。值为 0 时，对应的头文件声明和源文件都不参与编译。生成器不输出某个开关时，内核按 0 处理。

### 静态线程表

生成器根据 `app` 层的 `threads:` 列表在 `lxos_gen.c` 中输出每个线程的 TCB、栈数组，以及：

```c
const struct lx_thread_desc lx_static_threads[];
const unsigned lx_static_thread_count;
```

`struct lx_thread_desc` 的定义见 `lxos/thread.h`。栈数组按 `LX_PORT_STACK_ALIGN` 对齐。为 `tests/kernel/lxos.yaml` 生成的文件是一个示例。`lx_kernel_start()` 按表的顺序创建线程。

### 中断表

生成器输出的向量表或 PFIC 中断表引用移植层导出的切换中断和 tick 中断处理函数。处理函数的符号名写在 `arch` 层 YAML 中，由各移植自己决定。应用和驱动的 ISR 一律用 `LX_ISR` 声明。使用 WCH GCC 时它展开为 `interrupt("WCH-Interrupt-fast")`，使用标准 GCC 时展开为 `interrupt`。

### 链接脚本

内核只需要 `lxos.ld` 提供主栈（中断栈）的栈顶和大小，符号名由各移植的链接脚本模板决定。生成器根据 `soc.memory` 写 `MEMORY` 区段和 `__lx_main_stack_size`，再 `INCLUDE` 移植目录中的模板，见 `docs/config.md`。

## 以后作为选项提供的做法

MVP 先实现简单的做法。下面的宏名已经预留，以后作为配置选项实现：

| 宏 | MVP 的做法 | 选项开启后的做法 |
| --- | --- | --- |
| `LXOS_KERNEL_MUTEX_PI_CHAIN`（已实现，YAML 键 `kernel.mutex_pi_chain`，默认 false） | 优先级只继承一层。释放互斥锁时，优先级恢复为基础优先级与仍持有的各锁最高等待者中最高的一个。 | 沿着“持有者又在等另一把锁”的链继续提升。 |
| `LXOS_KERNEL_TIMER_THREAD` | 定时器回调在 tick 中断中运行，只能调用 `lx_isr_*`。 | 回调在专用定时器线程中运行。 |
| `LXOS_ARCH_FPU_LAZY` | QingKe V4F 每次切换都保存 FPU 寄存器。 | 按 `mstatus.FS` 惰性保存。 |
| `LXOS_ARCH_IRQ_LOCK_GLOBAL`（YAML 键 `arch.irq_lock_global`，默认 false） | 临界区使用优先级阈值。 | 关闭全部中断。Cortex-M0+ 只能用这种方式。 |
