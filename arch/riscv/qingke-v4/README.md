# QingKe V4 移植

实现 `kernel/include/lxos/port.h`，支持 QingKe V4B、V4C（rv32imac，例如 CH32V203、CH32X035）和 V4F（rv32imafc，例如 CH32V303、CH32V307）。HPE 的结论和待板上确认的问题见 `docs/port-qingke-hpe.md`。

| 文件 | 内容 |
| --- | --- |
| `lx_port_arch.h` | `LX_PORT_STACK_ALIGN`（16）、`LX_ISR`、`LXOS_ARCH_*` 选项的默认值和检查。汇编文件也包含它，所以只放宏。 |
| `lx_frame.h` | 切换时线程栈上的帧布局，`lx_port.c` 和 `lx_switch.S` 共用。 |
| `lx_port.c` | 临界区、栈帧初始化、触发切换、SysTick tick、启动第一个线程。 |
| `lx_switch.S` | `SW_Handler`：软件中断（IRQ 14）中的上下文切换。 |
| `lx_startup.S` | 向量表第 0 项（`.lx_reset` 中的 `j Reset_Handler`）和 `Reset_Handler`：设置 `corecfgr`、`INTSYSCR`、`mstatus`、`mtvec`，初始化 `.data`/`.bss`，在机器模式下调用 `main()`。 |
| `lxos_sections.ld` | 链接脚本 `SECTIONS` 模板。flash 开头依次是 `.lx_reset` 和生成的 `.vectors`。 |
| `qingke-v4f.yaml`、`qingke-v4c.yaml` | `arch` 层。 |
| `test/` | QEMU 测试和板上测试，见下文。 |

## 设计

- **切换**：`lx_port_pend_switch()` 写 `PFIC_IPSR0` 挂起软件中断。`SW_Handler` 优先级最低（`0xE0`），是 naked 汇编：先把 `sp` 下移一个帧，置 `INTSYSCR.GIHWSTKNEN`，保存 `mepc`、`x1`、`x5`–`x31`（V4F 再加 `f0`–`f31` 和 `fcsr`），切换 `lx_cur_thread`，恢复后 `mret`。HPE 只是把寄存器复制到内部栈，进入时寄存器仍是线程的值，所以有无 HPE 保存的内容相同；`GIHWSTKNEN` 让这次 `mret` 不从内部栈恢复，并在切换期间关闭中断，`mret` 时硬件自动清除。
- **栈帧**（从保存的 `sp` 向上，字）：`mepc`、`x1`、`x5`–`x31`、`fcsr`、2 个空位、`f0`–`f31`。无 FPU 时 128 字节，有 FPU 时 256 字节。`gp`、`tp` 全局共用，不保存。
- **FPU**：V4F 每次切换都保存全部 FPU 寄存器（Q7）。`LXOS_ARCH_FPU_LAZY`（按 `mstatus.FS` 惰性保存）以后再做，现在设置会编译报错。
- **临界区**：默认用 PFIC 阈值。`lx_port_irq_lock()` 把 `PFIC_ITHRESDR` 设为 `irq_lock_prio << 5`（只会更严格，嵌套不放宽），优先级数值小于 `irq_lock_prio` 的中断不受内核影响，也不能调用任何 `lx_*` 函数。`arch.irq_lock_global: true` 改为清 `mstatus.MIE`，同时启动代码关闭中断嵌套。
- **解锁时完成切换**：内核在持锁时挂起切换，并要求解锁返回时切换已经发生（例如阻塞后读取等待结果）。PFIC 在解除屏蔽后要几个周期才响应，所以线程在完全解锁后等软件中断的挂起位清零；ISR 中不等。
- **tick**：QingKe SysTick（`0xE000F000`），时钟为 HCLK，向上计数到 `CMP` 后自动清零，优先级最低，`arch.systick_clock_hz` 是 HCLK。
- **中断**：线程和中断都运行在机器模式，中断使用被打断线程的栈，所以每个线程栈都要留出中断嵌套所需的空间。启动代码设置 `INTSYSCR`：HPE 开启时 `HWSTKEN`；中断嵌套开启、V4F 配置为 8 级；`HWSTKOVEN = 0`，即需要第 4 层 HPE 的中断会等待，而不是改用软件压栈。
- **HPE**：`arch.hpe` 不设置时，WCH GCC（`-march` 含 `_xw`）开启，标准 GCC 关闭。开启时 `LX_ISR` 是 `interrupt("WCH-Interrupt-fast")`，否则是 `interrupt`。用标准 GCC 设置 `arch.hpe: true` 会编译报错。
- **向量表**由生成器写进 `lxos_gen.c`（`arch.interrupt_model: pfic`，见 `docs/config.md`）：第 0 项是本移植 `.lx_reset` 中的跳转，`mtvec` 为它的地址 | 3（绝对地址，按中断号 × 4 偏移）。

## 配置宏

| 宏 | 默认值 | 含义 |
| --- | --- | --- |
| `LXOS_ARCH_SYSTICK_CLOCK_HZ` | 无，必须给出 | HCLK，来自 board 层。 |
| `LXOS_ARCH_IRQ_LOCK_PRIO` | 4 | 临界区屏蔽的最高优先级数值，1 到 7。 |
| `LXOS_ARCH_IRQ_LOCK_GLOBAL` | 0 | 1：临界区用 `mstatus.MIE`，中断不嵌套。 |
| `LXOS_ARCH_HPE` | 按编译器 | 1：HPE 开启（需要 WCH GCC）。 |

## 测试

`xmake test` 在 QEMU `virt` 上运行 `test_port_qingke_v4f` 和 `test_port_qingke_v4c`，需要 `riscv64-unknown-elf-gcc`（带 picolibc）和 `qemu-system-riscv32`（`qingke_qemu` 选项）。`virt` 没有 PFIC 和 SysTick，这两个测试定义 `LX_PORT_QEMU_VIRT`，改用 CLINT 的软件中断和定时器，临界区为全局方式，HPE 关闭。它们验证切换代码和帧布局：`test/port_test.c` 检查临界区嵌套、加锁时 tick 和切换都被推迟，以及四个同优先级 worker 在 10 tick 时间片轮转和每 3 tick 一次的定时器唤醒下，`x1`、`x5`–`x31`（和 `f0`–`f31`）都保持不变（`test/regcheck.S`）。

`xmake test` 也编译三个板上测试镜像（只编译），`.elf`、`.hex`、`.bin` 在 `build/cross/riscv/release/`：

| 目标 | 编译器 | 适用芯片 | 内容 |
| --- | --- | --- | --- |
| `board_qingke_ch32v30x` | WCH GCC | CH32V303/305/307 | HPE、PFIC 阈值临界区、FPU |
| `board_qingke_ch32v30x_global` | 标准 GCC | CH32V303/305/307 | 无 HPE、全局临界区、FPU |
| `board_qingke_ch32x035` | WCH GCC | CH32X035 | HPE、PFIC 阈值临界区、无 FPU |

板上测试除 QEMU 测试的内容外，还检查阈值以上的中断（`TEST_HI`，IRQ 16，优先级 3）在临界区内照常运行、阈值上的中断（`TEST_LO`，IRQ 17，优先级 4）等到解锁；定时器回调（SysTick，优先级 7）挂起 `TEST_MID`（IRQ 18，优先级 5），`TEST_MID` 挂起 `TEST_HI` 并释放信号量，在 V4F 上形成 3 层嵌套，正好用满 HPE 的 3 层硬件栈，同时在进行线程切换。

### 在板子上运行

1. 编译：`xmake f -y -c && xmake build board_qingke_ch32v30x`（另外两个同理）。需要 PATH 中有 `riscv32-wch-elf-gcc`（MounRiver 工具链 GCC15）；`_global` 镜像需要 `riscv64-unknown-elf-gcc`。
2. 连接 WCH-LinkE（RISC-V 模式）：SWDIO → PA13，SWCLK → PA14，GND，3V3。CH32V30x 的 USART1 TX（PA9）接 WCH-LinkE 的 RX。CH32V307 EVT 板载的 WCH-Link 已经连好这些线。
3. 打开 WCH-LinkE 的串口（115200 8N1），例如 `picocom -b 115200 /dev/ttyACM0`。
4. 烧写并复位，任选一种：
   - `wlink flash build/cross/riscv/release/board_qingke_ch32v30x.elf`（<https://github.com/ch32-rs/wlink>，烧写后自动复位）；
   - MounRiver 的 OpenOCD：`openocd -f wch-riscv.cfg -c "init; halt; program build/cross/riscv/release/board_qingke_ch32v30x.elf verify; reset; exit"`；
   - Windows 的 WCH-LinkUtility：选 CH32V30X 系列，打开 `.hex`，勾选校验，烧写后复位。
5. 程序启动后约 0.4 秒结束。CH32V307 上 `board_qingke_ch32v30x` 的预期输出：

```
lxos qingke-v4 test, HPE, PFIC threshold lock, FPU
ticks 0x0000012c 到 0x0000013f, timer wakeups 0x00000064 左右
worker 0x00000000: checks ..., preempted 不小于 0x00000005
...（共 4 行 worker）
TEST_HI runs ..., deepest nesting (GISR.NESTSTA) 0x00000007
PASS
```

`_global` 镜像第一行为 `lxos qingke-v4 test, global lock, FPU`，嵌套深度为 `0x00000001`（中断不嵌套）。失败时输出 `check failed at line ...` 或 `unexpected trap, mcause ...`，然后是 `FAIL`。

结果同时写在 RAM 的 `test_result` 中（地址用 `riscv32-wch-elf-nm <elf> | grep test_result` 查，目前是 `0x20000000`）。没有串口时（例如 CH32X035 镜像）用调试器读 7 个字：`wlink dump 0x20000000 28`，或 OpenOCD `mdw 0x20000000 7`。依次是：`0x4c58544b`（魔数）、状态（0 运行中，1 通过，2 失败）、失败的行号（`0xffffffff` 表示异常）、失败时的值或 `mcause`、最深嵌套（GISR.NESTSTA）、定时器唤醒次数、`TEST_HI` 次数。
