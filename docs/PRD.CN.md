# lxos 产品需求

lxos 是一个面向内部项目的小型实时操作系统（RTOS）。它运行在两类微控制器上：带 Cortex-M 内核的 STM32，以及带 QingKe RISC-V 内核的 WCH CH32V。第一个目标芯片是 CH32V307。

lxos 由 xmake 构建。一组分层的 YAML 文件是唯一的配置来源，它同时取代 Kconfig 和 Devicetree。xmake 的 `yaml` addon 负责读取这些文件，所以构建只需要 xmake 和 GCC 14 及以上版本。

英文版见 [PRD.md](PRD.md)。两个版本内容相同。

## 为什么要做 lxos

现有 RTOS 的配置系统需要太多工具。Zephyr 需要 CMake、Kconfig、Devicetree 和 Python。RT-Thread 需要 SCons 和 Kconfig。我们的项目需要的是一个小内核，加上一种简单的配置格式。

我们的项目还需要完整支持 CH32V 的三项特性：

- HPE（硬件压栈），即进出中断时由硬件保存和恢复寄存器。
- PFIC 中断控制器。
- CH32V003 使用的 RV32EC 内核。

lxos 让内核和板级支持代码保持很小。七层 YAML 保存所有选项、硬件描述和内存布局。xmake 的 Lua 脚本合并并校验这些层，然后生成一个宏定义头文件、一个链接脚本和少量 C 代码。

## MVP 满足五项指标即算完成

| 指标 | 要求 |
| --- | --- |
| 外部工具 | 在干净的机器上构建，只需要 xmake、`yaml` addon 和 GCC 14 及以上版本。构建过程不运行 Python、CMake 或 dtc。 |
| 内核大小 | 在 CH32V003（16 KB Flash，2 KB RAM）上运行两个线程和一个信号量。内核最多占用 4 KB ROM 和 512 B RAM。线程栈不计入。 |
| 输出可复现 | 相同的 YAML 输入总是生成逐字节相同的文件。 |
| 错误定位 | YAML 语法错误给出文件和行号。校验错误给出文件、键路径和所在层。 |
| 移植成本 | 为已支持的 SoC 新增一块板，只需要一个 `board.yaml` 文件，不需要修改 C 代码或 Lua 代码。 |

## 用户与用户故事

lxos 有三类用户：

- **应用开发者**在已支持的板子上写代码。他们只编辑 `app` 层和覆盖文件。
- **板级维护者**编写 `board` 层。有时也编写 `device` 文件。
- **移植者**增加新的 SoC 或 CPU 架构。他们编写 `arch`、`soc` 和 `peripheral` 层，以及对应的 C 代码。

### 故事 1：一条命令选板并构建

作为应用开发者，我想用一条命令为某块板构建，这样我不需要了解层的结构。

- `xmake f --board=ch32v307-evt && xmake` 生成一个 `.elf` 文件、一个 `.bin` 文件和一个 `.map` 文件。
- 如果板名不存在，命令失败，并列出所有可用的板名。

### 故事 2：不改板级文件即可覆盖任意选项

作为应用开发者，我想只为一次构建修改任意选项，这样我可以测试某个值，而不用改共享文件。

- `--lxos-overlay=a.yaml,b.yaml` 按给出的顺序叠加一个或多个覆盖文件。
- `--lxos-set=kernel.tick_hz=1000` 设置单个键。
- `xmake lxos show <key.path>` 输出最终值。它同时输出最后一次设置该值的文件和层。

### 故事 3：对继承来的配置做增加和删除

作为板级维护者，我想增加或删除前面的层设置的值，这样我可以复用 SoC 的默认值。

- 一个层可以删除前面的层设置的键。
- 一个层可以向列表末尾追加、向列表开头插入、按值删除列表元素，或者替换整个列表。
- 具体语法见[合并规则用保留键表达增删](#合并规则用保留键表达增删)。

### 故事 4：用一套 YAML 模型描述全部硬件

作为移植者，我想用一套 YAML 模型描述外设、中断和内存，这样生成的各个文件始终一致。

- 向量表、链接脚本的 `MEMORY` 区段和外设基地址宏都来自同一份合并后的配置。
- 两个内存区域重叠时，校验失败。
- 两个外设实例使用同一个 IRQ 号时，校验失败。

### 非目标

lxos 不支持以下内容：

- SMP、MMU、Cortex-A 内核和 RV64 内核。
- GCC 以外的编译器，例如 Clang、IAR 和 Keil。
- 14 以下的 GCC 版本，包括 WCH GCC 8.2 和 WCH GCC 12。
- Devicetree 语法、Kconfig 语法，以及转换它们的工具。
- 图形或文本界面的配置菜单，例如 menuconfig。
- 首版中的网络协议栈、文件系统、USB 协议栈和 OTA 升级。
- MISRA 合规和功能安全认证。
- 对外发布和社区流程。

## 配置系统

### 七层合成一份配置

| 顺序 | 层 | 内容 | 示例路径 |
| --- | --- | --- | --- |
| 1 | `arch` | CPU 内核：ISA、`-march` 和 `-mabi` 参数、中断模型和上下文切换方式。 | `arch/riscv/qingke-v4f.yaml` |
| 2 | `soc` | 芯片：Flash 和 RAM 的地址与大小、IRQ 表，以及外设实例和它们的基地址。 | `soc/wch/ch32v307.yaml` |
| 3 | `peripheral` | 片上外设类型：驱动默认值和可选功能。 | `peripheral/wch-usart.yaml` |
| 4 | `device` | 板外器件类型，例如 SPI Flash 芯片和传感器。 | `device/w25q.yaml` |
| 5 | `board` | 引脚复用、时钟树、启用的实例和连接的器件。 | `boards/ch32v307-evt/board.yaml` |
| 6 | `app` | 内核选项、组件、线程和栈大小。 | `<app>/lxos.yaml` |
| 7 | 覆盖层 | `--lxos-overlay` 指定的文件和 `--lxos-set` 指定的值。 | 命令行 |

`board` 层在 `soc:` 键中写明所用的 SoC。`soc` 层在 `arch:` 键中写明所用的内核。所以你只需要选择板子，lxos 会找到其余的层。

### 类型默认值的优先级最低

`arch`、`soc`、`board`、`app` 和覆盖层按这个顺序叠加。后面的层覆盖前面的层。

`peripheral` 和 `device` 两层不同。它们只为实例提供默认值：

- `soc` 层中的每个外设实例都有一个 `type` 键，例如 `wch-usart`。`peripheral` 层中对应的文件给出该实例的默认值。
- `board` 层中的每个器件实例用同样的方式从 `device` 层取默认值。
- lxos 只加载 `soc` 层或 `board` 层引用到的类型文件。
- 每个类型文件同时保存其实例的 schema，见 [schema 声明所有允许的键](#schema-声明所有允许的键)。

对实例的某个字段，优先级从低到高依次是：类型默认值、`soc`、`board`、`app`、覆盖层。

举例来说，`wch-usart` 类型设置波特率为 115200，CH32V307 EVT 板把 `usart1` 设为 921600，最终值是 921600。如果某颗芯片的 USART 没有 FIFO，它的 `soc` 层可以关掉类型中默认开启的 FIFO 选项。

### 所有文件都由 xmake yaml addon 读取

lxos 按以下规则使用 `yaml` addon：

- `xmake.lua` 用 `add_addons("yaml 1.0.0")` 声明 addon 并固定版本。Lua 脚本用 `import("@addon.yaml.yaml")` 加载它。
- 每个文件只包含一个 YAML 文档。脚本用 `yaml.loadfile` 读取它。
- 文件内部可以用锚点、别名和 `<<:` 合并键复用内容。文件之间只通过层合并共享内容，不提供 `include` 指令。
- 该 addon 遵循 YAML 1.2 core schema，所以 `yes`、`no`、`on` 和 `off` 都是字符串。校验时，布尔字段中出现这些字符串会报错。
- 该 addon 只支持标准标签，所以合并语法使用保留键，不使用 `!delete` 这类自定义标签。

我们测试了 xmake v3.1.2 和 `yaml` 1.0.0。测试结果决定了以下设计规则：

| addon 的行为 | 设计规则 |
| --- | --- |
| `$delete`、`$append` 和 `$remove` 不加引号即可解析为普通字符串键，在块映射和流映射中都成立。 | 保留键合并语法可行。 |
| `key: null` 和 `key: ~` 保留该键，值为 `yaml.null()`。 | 被删除的节点与不存在的键可以区分。 |
| 同一个映射中出现两次相同的键时，addon 保留后一个值，不报错。 | lxos 需要自己检查重复键，见[风险](#风险)。 |
| 语法错误信息包含行号。 | lxos 可以报告语法错误所在的行。 |
| 解析结果是普通的 Lua table，不带行号，也不保留键的顺序。 | 来源记录只包含文件、层和键路径。生成器对键排序。有顺序要求的数据，例如中断表，用列表或显式编号表达。 |

### lxos 生成三个文件

| 文件 | 内容 |
| --- | --- |
| `lxos_config.h` | 每个标量选项对应一个宏，例如 `LXOS_KERNEL_TICK_HZ`。它还包含外设基地址、IRQ 号和引脚。 |
| `lxos.ld` | `MEMORY` 区段，以及栈和堆的大小。`SECTIONS` 部分来自每种架构固定的模板。 |
| `lxos_gen.c` | 向量表或 PFIC 中断表、以 `const` 结构体数组表示的外设和器件实例表，以及静态线程表。 |

生成的文件放在 `build/` 下按配置区分的目录中，不提交到版本库。xmake 的依赖跟踪只在某个 YAML 输入变化时重新生成它们。

## 技术规格

### MVP 的内核范围

MVP 内核包含以下功能：

- 抢占式调度，至少 32 个固定优先级。
- 同一优先级的线程之间可选时间片轮转。
- 线程、信号量、带优先级继承的互斥锁、消息队列、事件标志和软件定时器。
- 默认全部静态分配，不使用堆。动态分配是可选组件。
- 中断上下文使用一组单独命名的 API。ISR 不能调用会阻塞的函数。

### 架构移植

| 内核 | 示例芯片 | 上下文切换 | 说明 |
| --- | --- | --- | --- |
| Cortex-M0+ 和 Cortex-M3 | STM32G0 和 STM32F1 | PendSV | 没有 FPU。 |
| Cortex-M4F 和 Cortex-M7 | STM32F4 和 STM32H7 | PendSV，惰性保存 FPU 寄存器 | |
| QingKe V2A（RV32EC） | CH32V003 | 软件中断和 PFIC | 16 个通用寄存器。使用 `-mabi=ilp32e`。 |
| QingKe V4B 和 V4F（RV32IMAC 和 RV32IMACF） | CH32V203 和 CH32V307 | 软件中断和 PFIC | V4F 还要保存 FPU 寄存器。 |

### MVP 支持 HPE

HPE 的支持方式取决于编译器：

- 使用 WCH GCC 15.2（`riscv32-wch-elf-gcc`）时，lxos 开启 HPE 和 `xw` 压缩指令扩展。ISR 使用 `__attribute__((interrupt("WCH-Interrupt-fast")))`。
- 使用标准 RISC-V GCC 时，lxos 关闭 HPE 和 `xw`。ISR 使用 `__attribute__((interrupt))`。

标准 RISC-V GCC 不认识 WCH 的这个属性。它只给出一条警告，并把 ISR 编译成用 `ret` 而不是 `mret` 返回。这样的 ISR 运行一次后，CPU 停留在中断状态，后续中断不再触发。所以 lxos 在你运行 `xmake f` 时检查编译器种类。

上下文切换必须配合 HPE。两种 QingKe 内核把寄存器保存在不同的地方：

- QingKe V4 把寄存器保存在内部硬件栈中，最多嵌套 3 层。
- QingKe V2A 把寄存器保存在用户栈中，最多嵌套 2 层。

线程切换会用到 `INTSYSCR` 寄存器中的相关位。V2A 和 V4 的移植代码分开实现。

### 合并规则用保留键表达增删

合并遵循以下规则：

- 映射在每一级都按键合并。
- 后面的层中的标量替换前面的值。
- 后面的层中的列表替换前面的整个列表，除非该层使用了保留键。
- 如果列表元素是带 `name` 字段的映射，`name` 相同的元素会合并，列表不会被整体替换。
- 每个最终值都记录它的文件、层和键路径。`xmake lxos show` 和错误信息使用这份记录。

下面的例子用到了每个保留键：

```yaml
kernel:
  $delete: [timeslice_ms]        # 删除前面的层设置的键。
components:
  $append: [shell, log]          # 向列表追加元素。
  $remove: [cpp_runtime]         # 按值删除列表元素。
uart1: null                      # 删除整个节点。
```

YAML 不允许用 Tab 缩进，所以例子使用空格。

### schema 声明所有允许的键

每个组件、外设类型和器件类型都有一个用 YAML 编写的 schema 文件。schema 为每个字段给出类型、取值范围、默认值和说明。

校验时，未声明的键视为错误。这项检查可以发现键名的拼写错误。

schema 支持两种依赖：

- `requires`：被依赖的选项关闭时报错。
- `implies`：自动开启另一个选项。覆盖层可以再把它关掉。

lxos 不提供 Kconfig 那样的表达式语言。

### 工具链、头文件和下载

所有工具链都必须是 GCC 14 及以上版本。版本过低时，`xmake f` 失败，并在错误信息中给出要求的版本。

- Cortex-M 目标使用 `arm-none-eabi-gcc`，来自 Arm GNU Toolchain 或 xPack。
- RISC-V 目标优先使用 MounRiver 工具链中的 WCH GCC 15.2。如果没有安装 WCH GCC，lxos 退回到标准 RISC-V GCC，并关闭 HPE 和 `xw`。
- 寄存器定义来自 ST 和 WCH 提供的 CMSIS 设备头文件。
- 下载和调试方面，MVP 只提供一个调用 OpenOCD 或 wlink 的 `xmake run` 简单封装。

## 风险

| 风险 | 最早的迹象 | 应对 |
| --- | --- | --- |
| `yaml` addon 只发布过一个版本 1.0.0，可能存在解析缺陷。 | 合法的 YAML 被解析成错误的值。 | 固定版本。维护一组解析回归测试。必要时把 addon 复制到仓库中。 |
| 首次构建要从 xmake-repo 下载 addon，离线构建会失败。 | CI 或内网机器首次构建失败。 | 用 `xmake addon --install /path` 从仓库内的路径安装 addon。 |
| addon 用 Lua 实现，解析速度约 2.75 MB/s。文件很多时 `xmake f` 会变慢。 | `xmake f` 超过 2 秒。 | 缓存合并结果。只在文件变化时重新解析。 |
| WCH GCC 只随 MounRiver 发布。下载地址带签名且会过期，许可证是厂商许可证。 | CI 无法下载工具链。 | 在内部镜像上保存一份固定版本。允许用户指定本地工具链路径。 |
| 开发者在标准 GCC 下使用 `WCH-Interrupt-fast`，ISR 用 `ret` 返回，CPU 只能处理一次中断。 | GCC 警告某个属性被忽略。 | 在 `xmake f` 中检查编译器种类。把这条警告升级为错误。 |
| addon 遇到重复键时保留后一个值，不报错。 | 实际值与文件中看到的不同。 | 增加按行扫描的重复键检查，或在上游修复 addon。 |
| 内核和线程栈放不进 CH32V003 的 2 KB RAM。 | 最小示例链接失败。 | 把 CH32V003 作为第一个尺寸验证目标。 |
| 合并语法和 schema 变成又一种需要学习的语言。 | 维护者经常问某个值是从哪里来的。 | 保持语法很少。用 `xmake lxos show` 报告每个值的来源。 |

## 待定问题

首批芯片尚未最终确定。先做 CH32V307，再做项目用到的其他 CH32V 型号。STM32 系列等有项目需要时再确定。

## 路线图

### MVP

- [ ] 配置：七层加载、合并、schema 校验、来源记录和 `xmake lxos show`。
- [ ] 生成器：`lxos_config.h`、`lxos.ld` 和 `lxos_gen.c`。
- [ ] 内核：调度器、线程、信号量、互斥锁、消息队列、事件标志和软件定时器。
- [ ] 工具链：开启 HPE 和 `xw` 的 WCH GCC 15.2、标准 RISC-V GCC 退回方案，以及 `arm-none-eabi-gcc`。
- [ ] 移植：带 HPE 的 QingKe V4F 和 QingKe V2A，以及所选 STM32 系列的 Cortex-M 内核。
- [ ] 驱动：GPIO、USART 和 SysTick。
- [ ] 板子：先做 CH32V307 EVT，用 CH32V003 EVT 验证尺寸指标，STM32 板子在选定系列后再做。

### 1.1 版

- [ ] tickless 空闲、栈溢出检测，以及 MPU 和 PMP 隔离。
- [ ] SPI、I2C 和 DMA 驱动。
- [ ] 在 QEMU 上运行内核单元测试，范围限于 QEMU 能模拟的内核。

### 2.0 版

- [ ] 更多 STM32 系列（G0 和 H7）和更多 CH32V 系列（CH32V203 和 CH32X035）。
- [ ] 可选组件：shell、日志和动态内存。
