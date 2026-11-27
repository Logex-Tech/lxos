# lxos 配置系统

本文说明配置系统的用法和实现位置。需求见 `PRD.CN.md` 的“配置系统”一节，内核与配置的接口见 `kernel-conventions.md`。

## 用法

```sh
xmake f --board=ch32v307-evt                       # 选板；板名不存在时列出所有板
xmake f --lxos-overlay=a.yaml,b.yaml               # 按顺序叠加覆盖文件
xmake f --lxos-set=kernel.tick_hz=500,threads.blinky.priority=3
xmake                                              # 生成 lxos_config.h、lxos_gen.c（和 lxos.ld）并构建
xmake lxos show kernel.tick_hz                     # 最终值和设置它的文件与层
```

使用配置的目标加 `add_rules("lxos.config")` 和 `set_values("lxos.app", "<app>/lxos.yaml")`。生成的文件写到该目标的 `build/.gens/<target>/<plat>/<arch>/<mode>/lxos/`，这个目录是公开的头文件目录。每次 `xmake` 都会重新计算配置，内容不变的文件不改写，所以只有配置变化时依赖它的代码才重新编译。

目标再加 `set_values("lxos.link", true)` 时，规则把生成的 `lxos_gen.c` 加入编译，并在有 `lxos.ld` 时加上 `-L<arch.port> -T<lxos.ld>`。自带链接脚本和向量表的目标（例如 Cortex-M 移植测试）不设这个值。

`--board`、`--lxos-overlay` 和 `--lxos-set` 只作用于应用目标。`tests` 组中的目标（host 单元测试的 `lxos_api` 和 Cortex-M 移植测试）只用自己的固定层，不受这三个选项影响，所以一次构建的覆盖不会让测试失败。`xmake lxos show` 默认选唯一的应用目标；查看测试目标时写 `xmake lxos -t <target> show <key>`（选项要写在 `show` 前面）。

`--lxos-set` 的值按 YAML 解析，例如 `components=[sem, timer]`。逗号只在后面跟着 `key=` 时才分隔两项。

## 层

顺序：`arch`、`soc`、`board`、`app`、`--lxos-overlay` 文件、`--lxos-set`。后面的层覆盖前面的层。

- `--board=<b>` 读 `boards/<b>/board.yaml`。
- `board.yaml` 的 `soc: <s>` 读 `soc/<s>.yaml` 或 `soc/<s>/soc.yaml`。
- soc 层的 `arch: <a>` 读 `arch/<a>.yaml` 或 `arch/<a>/arch.yaml`。
- 不传 `--board` 时只有 `app` 层和覆盖层，host 单元测试就是这样。
- 目标可以用 `set_values("lxos.arch", "arm/cortex-m/cortex-m4f")` 直接指定 arch 层，不经过 board 和 soc，Cortex-M 的 QEMU 移植测试就是这样。

board 层的 `soc:` 和 soc 层的 `arch:` 只用来找文件，不参与合并。所以 arch 层可以有自己的 `arch:` 映射，soc 层可以有自己的 `soc:` 映射，生成 `LXOS_ARCH_*` 和 `LXOS_SOC_*` 宏。宏名来自完整键路径，例如 `arch.nvic_prio_bits` 生成 `LXOS_ARCH_NVIC_PRIO_BITS`，`arch.options.nvic_prio_bits` 则生成 `LXOS_ARCH_OPTIONS_NVIC_PRIO_BITS`。

`soc:` 映射的键由 `soc/schema.yaml` 声明：`soc.memory`（按 `name` 合并的区域列表：`origin`、`length`、`access`）、`soc.irq_count` 和 `soc.irqs`（按 `name` 合并：`irq`、可选 `handler`）。校验时，内存区域重叠、两条中断线使用同一个中断号、中断号不小于 `soc.irq_count`（非 0 时）都会报错。

`arch:` 映射的键由 `arch/schema.yaml` 声明，例如 `arch.systick_clock_hz`（必填，通常由 board 层给出）、`arch.nvic_prio_bits` 和 `arch.irq_lock_prio`（默认 4；阈值为 `irq_lock_prio << (8 - prio_bits)`，QingKe 的 prio_bits 由移植固定）、`arch.irq_lock_global`（默认 false，临界区改为关闭全部中断）、`arch.hpe`（没有默认值：不设置时不定义 `LXOS_ARCH_HPE`，由 QingKe 移植按编译器是否为 WCH GCC 决定）。只有某一层设置了 `arch:` 映射时才检查必填键。

`peripheral` 和 `device` 层还没有实现，见下文“尚未实现”。

## 合并规则

- 映射按键合并；标量和列表替换前面的值。
- `key: null`（或 `~`）删除该键。被删除的键回到 schema 默认值。
- 元素全是带 `name` 的映射的列表按 `name` 合并，新名字追加在末尾，顺序保持不变。
- 保留键：

```yaml
kernel:
  $delete: [timeslice_ms]     # 删除键
components:
  $remove: [timer]            # 按值删除；带 name 的列表按 name 删除
  $prepend: [event]           # 插到开头
  $append: [queue]            # 追加到末尾
```

`$remove`、`$prepend`、`$append` 按这个顺序执行，不能和普通键混用。`$delete` 和 `$remove` 中的键名或组件名不存在时报错，避免拼写错误被忽略。

## schema

`xmake/modules/lxos/config/core.yaml` 声明 `components` 列表，`arch/schema.yaml` 和 `soc/schema.yaml` 声明 `arch:`、`soc:` 映射。每个 `components/<name>/schema.yaml` 增加它拥有的顶层键和组件名：

```yaml
components:            # 可以出现在 components 列表中的名字
  timer:
    doc: Software timers.
    requires: [components.sem]   # 可选
    implies: [components.queue]  # 可选
keys:                  # 顶层键，每个都是一个 schema 节点
  kernel:
    type: map
    keys:
      tick_hz: {type: int, min: 1, max: 100000, default: 1000, doc: ...}
```

节点的键：

| 键 | 含义 |
| --- | --- |
| `type` | `bool`、`int`、`string`、`ident`（C 标识符）、`list`、`map`。 |
| `default`、`required` | 默认值；必须由某一层设置。 |
| `min`、`max`、`values` | 整数范围；允许的值。 |
| `less_than` | 必须小于另一个整数键的最终值，例如线程优先级小于 `kernel.max_priorities`。 |
| `items`、`keys` | 列表元素的节点；映射各键的节点。 |
| `requires`、`implies` | 只用于 `bool`，引用 bool 键路径或 `components.<name>`。 |
| `doc` | 说明。 |

`implies` 只在没有任何层设置目标键时把它设为 `true`；被 implies 加入的组件可以用 `$remove` 去掉。`requires` 在 implies 之后检查。

## 生成的文件

- `lxos_config.h`：每个标量键一个 `LXOS_<KEY_PATH>` 宏（`kernel.tick_hz` → `LXOS_KERNEL_TICK_HZ`），布尔为 0/1，字符串带引号；每个声明过的组件一个 `LXOS_COMPONENT_<NAME>`，值为 0 或 1。列表不生成宏。
- `lxos_config.h` 还为 `soc.irqs` 中每条中断线输出 `LXOS_IRQ_<NAME>`（中断号）。
- `lxos_gen.c`：`threads` 列表中每个线程的 TCB、栈数组和 `lx_static_threads[]` 表。`arch.interrupt_model` 为 `nvic` 且配置有 `soc.memory` 时，再加上 `.vectors` 段中的 Cortex-M 向量表：
  - 第 0 项为 `__lx_main_stack_top`，复位、PendSV、SysTick 槽位取自 `arch.handlers.reset/switch/tick`。
  - 其他系统异常使用 CMSIS 名字（`NMI_Handler`、`HardFault_Handler`、`MemManage_Handler`、`BusFault_Handler`、`UsageFault_Handler`、`SVC_Handler`、`DebugMon_Handler`）；`arch.isa: armv6-m` 时 MemManage、BusFault、UsageFault、DebugMon 槽位为 0。
  - 外部中断共 `max(soc.irq_count, 最大 irq + 1)` 个槽位。`soc.irqs` 中的线使用 `handler`，没写时为 `<name>_IRQHandler`；其余槽位为 `lx_default_handler`（死循环）。
  - 所有非移植层的处理函数都是 `lx_default_handler` 的弱别名，应用定义同名函数即可覆盖。覆盖的函数不能和 `lxos_gen.c` 在同一个编译单元中（GCC 会报重复定义），所以应通过 `lxos.link` 单独编译 `lxos_gen.c`，不要 `#include` 它。
- `arch.interrupt_model: pfic`（QingKe）且配置有 `soc.memory` 时，`lxos_gen.c` 中是 PFIC 向量表：
  - 第 0 槽是移植层自己的复位跳转（`.lx_reset` 段中 4 字节的 `j Reset_Handler`，norvc），移植的 SECTIONS 模板把 `KEEP(*(.lx_reset)) KEEP(*(.vectors))` 紧挨着放在 FLASH 开头。生成的 `.vectors` 从第 1 槽开始，每槽一个绝对地址，`mtvec` = 跳转地址 | 3。
  - 系统槽：2 `NMI_Handler`、3 `HardFault_Handler`、5 `Ecall_M_Mode_Handler`、8 `Ecall_U_Mode_Handler`、9 `Break_Point_Handler`、12 `arch.handlers.tick`、14 `arch.handlers.switch`，其余为 0。`arch.isa: rv32ec`（V2A）时 5、8、9 为 0。
  - `soc.irqs[].irq` 是 WCH 头文件中的绝对 IRQn，外部中断从 16 开始，小于 16 报错；`soc.irq_count` 是包括 0–15 在内的总槽数（CH32V003 为 39）。
- 两种向量表中，`arch.handlers` 的三个处理函数只声明为普通外部函数，不做弱别名：移植从静态库链接时，弱定义会让链接器不再拉入移植层的强定义。
- `lxos.ld`：只在配置有 `soc.memory` 时生成。内容为按 `soc.memory` 生成的 `MEMORY` 区段、`__lx_main_stack_size = <arch.main_stack_size>;`，以及 `INCLUDE <arch.ld_template>`（默认 `lxos_sections.ld`，在移植目录中）。Cortex-M 模板需要 `FLASH` 和 `RAM` 两个区域。

宏按键名排序，线程按列表顺序输出。文件头注释列出各层的相对路径，不含时间和绝对路径，所以相同输入生成逐字节相同的文件。

## 错误信息

- YAML 语法错误：`<file>: line N: <addon 的信息>`。
- 重复键（addon 不报，lxos 按行扫描）：`<file>: line N: duplicate key "k" (first set on line M)`。
- 校验错误：`<file> (<layer> layer): <key.path>: <问题>`，所有问题一次列出。未知键给出最接近的键名，`yes`/`on` 等写在布尔字段时提示 YAML 1.2 中它们是字符串。

## 测试

`xmake test` 运行全部测试。`tests/config/test.lua` 在临时目录中写入各层，检查合并、来源记录、校验信息和生成结果；`tests/kernel/test_gen.c` 编译为 `tests/kernel/lxos.yaml` 生成的文件并检查其中的值。

## 尚未实现

以下 PRD 要求留给后续工作，它们依赖还不存在的 arch、soc 和板级 YAML：

- `peripheral`/`device` 类型默认值层，外设基地址、引脚宏，外设实例表。
- 合并结果缓存（PRD 风险表中“`xmake f` 超过 2 秒”时再做）。
