# lxos 配置系统

本文说明配置系统的用法和实现位置。需求见 `PRD.CN.md` 的“配置系统”一节，内核与配置的接口见 `kernel-conventions.md`。

## 用法

```sh
xmake f --board=ch32v307-evt                       # 选板；板名不存在时列出所有板
xmake f --lxos-overlay=a.yaml,b.yaml               # 按顺序叠加覆盖文件
xmake f --lxos-set=kernel.tick_hz=500,threads.blinky.priority=3
xmake                                              # 生成 lxos_config.h、lxos_gen.c 并构建
xmake lxos show kernel.tick_hz                     # 最终值和设置它的文件与层
```

使用配置的目标加 `add_rules("lxos.config")` 和 `set_values("lxos.app", "<app>/lxos.yaml")`。生成的文件写到该目标的 `build/.gens/<target>/<plat>/<arch>/<mode>/lxos/`，这个目录是公开的头文件目录。每次 `xmake` 都会重新计算配置，内容不变的文件不改写，所以只有配置变化时依赖它的代码才重新编译。

`--lxos-set` 的值按 YAML 解析，例如 `components=[sem, timer]`。逗号只在后面跟着 `key=` 时才分隔两项。

## 层

顺序：`arch`、`soc`、`board`、`app`、`--lxos-overlay` 文件、`--lxos-set`。后面的层覆盖前面的层。

- `--board=<b>` 读 `boards/<b>/board.yaml`。
- `board.yaml` 的 `soc: <s>` 读 `soc/<s>.yaml` 或 `soc/<s>/soc.yaml`。
- soc 层的 `arch: <a>` 读 `arch/<a>.yaml` 或 `arch/<a>/arch.yaml`。
- 不传 `--board` 时只有 `app` 层和覆盖层，host 单元测试就是这样。
- 目标可以用 `set_values("lxos.arch", "arm/cortex-m/cortex-m4f")` 直接指定 arch 层，不经过 board 和 soc，Cortex-M 的 QEMU 移植测试就是这样。

board 层的 `soc:` 和 soc 层的 `arch:` 只用来找文件，不参与合并。所以 arch 层可以有自己的 `arch:` 映射，soc 层可以有自己的 `soc:` 映射，生成 `LXOS_ARCH_*` 和 `LXOS_SOC_*` 宏。宏名来自完整键路径，例如 `arch.nvic_prio_bits` 生成 `LXOS_ARCH_NVIC_PRIO_BITS`，`arch.options.nvic_prio_bits` 则生成 `LXOS_ARCH_OPTIONS_NVIC_PRIO_BITS`。

`arch:` 映射的键由 `arch/schema.yaml` 声明，例如 `arch.systick_clock_hz`（必填，通常由 board 层给出）、`arch.nvic_prio_bits` 和 `arch.irq_lock_prio`（默认 4）。只有某一层设置了 `arch:` 映射时才检查必填键。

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

`xmake/modules/lxos/config/core.yaml` 声明 `components` 列表，`arch/schema.yaml` 声明 `arch:` 映射。每个 `components/<name>/schema.yaml` 增加它拥有的顶层键和组件名：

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
- `lxos_gen.c`：`threads` 列表中每个线程的 TCB、栈数组和 `lx_static_threads[]` 表。

宏按键名排序，线程按列表顺序输出。文件头注释列出各层的相对路径，不含时间和绝对路径，所以相同输入生成逐字节相同的文件。

## 错误信息

- YAML 语法错误：`<file>: line N: <addon 的信息>`。
- 重复键（addon 不报，lxos 按行扫描）：`<file>: line N: duplicate key "k" (first set on line M)`。
- 校验错误：`<file> (<layer> layer): <key.path>: <问题>`，所有问题一次列出。未知键给出最接近的键名，`yes`/`on` 等写在布尔字段时提示 YAML 1.2 中它们是字符串。

## 测试

`xmake test` 运行全部测试。`tests/config/test.lua` 在临时目录中写入各层，检查合并、来源记录、校验信息和生成结果；`tests/kernel/test_gen.c` 编译为 `tests/kernel/lxos.yaml` 生成的文件并检查其中的值。

## 尚未实现

以下 PRD 要求留给后续工作，它们依赖还不存在的 arch、soc 和板级 YAML：

- `peripheral`/`device` 类型默认值层，外设基地址、IRQ 号、引脚宏，外设实例表。
- `lxos_gen.c` 中的向量表/PFIC 表，以及 `lxos.ld`。
- 内存区域重叠和 IRQ 号冲突的校验。
- 合并结果缓存（PRD 风险表中“`xmake f` 超过 2 秒”时再做）。
