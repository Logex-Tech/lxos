# lxos product requirements

lxos is a small real-time operating system (RTOS) for internal projects. It runs on STM32 microcontrollers with Cortex-M cores and on WCH CH32V microcontrollers with QingKe RISC-V cores. The first target is the CH32V307.

xmake builds lxos. A set of layered YAML files is the only source of configuration. The YAML files replace both Kconfig and Devicetree. The xmake `yaml` addon reads the files, so a build needs only xmake and GCC 14 or later.

## Why lxos exists

The configuration systems of current RTOS projects need too many tools. Zephyr needs CMake, Kconfig, Devicetree, and Python. RT-Thread needs SCons and Kconfig. Our projects need a small kernel with one simple configuration format.

Our projects also need full support for three CH32V features:

- HPE (hardware prologue and epilogue), which saves and restores registers in hardware on interrupt entry and exit.
- The PFIC interrupt controller.
- The RV32EC core in the CH32V003.

lxos keeps the kernel and the board support code small. Seven YAML layers hold all options, hardware descriptions, and memory layouts. xmake Lua scripts merge and validate the layers. Then the scripts generate a header with macros, a linker script, and a small amount of C code.

## The MVP is done when it meets five targets

| Target | Requirement |
| --- | --- |
| External tools | A build on a clean machine needs only xmake, the `yaml` addon, and GCC 14 or later. It does not run Python, CMake, or dtc. |
| Kernel size | On the CH32V003 (16 KB flash, 2 KB RAM), two threads and one semaphore run. The kernel uses at most 4 KB of ROM and 512 B of RAM. Thread stacks are not counted. |
| Reproducible output | The same YAML input always generates byte-identical files. |
| Error location | A YAML syntax error gives the file and the line. A validation error gives the file, the key path, and the layer. |
| Porting cost | A new board for a supported SoC needs only a `board.yaml` file. It needs no change to C code or Lua code. |

## Users and user stories

lxos has three kinds of users:

- **Application developers** write code for supported boards. They edit only the `app` layer and overlay files.
- **Board maintainers** write `board` layers. Sometimes they also write `device` files.
- **Porters** add SoCs or CPU architectures. They write `arch`, `soc`, and `peripheral` layers and the matching C code.

### Story 1: select a board and build with one command

As an application developer, I want to build for a board with one command, so that I do not need to know the layer structure.

- `xmake f --board=ch32v307-evt && xmake` produces an `.elf` file, a `.bin` file, and a `.map` file.
- If the board name is unknown, the command fails and lists the available boards.

### Story 2: override any option without editing board files

As an application developer, I want to change any option for one build, so that I can test a value without editing shared files.

- `--lxos-overlay=a.yaml,b.yaml` applies one or more overlay files in the given order.
- `--lxos-set=kernel.tick_hz=1000` sets one key.
- `xmake lxos show <key.path>` prints the final value. It also prints the file and the layer that set the value last.

### Story 3: add to and remove from inherited configuration

As a board maintainer, I want to add and remove values that earlier layers set, so that I can reuse the SoC defaults.

- A layer can delete a key that an earlier layer set.
- A layer can append to a list, prepend to a list, remove list items by value, or replace the whole list.
- The [merge rules](#merge-rules-use-reserved-keys-for-additions-and-deletions) define the syntax.

### Story 4: describe all hardware in one YAML model

As a porter, I want peripherals, interrupts, and memory in one YAML model, so that the generated files always agree.

- The vector table, the linker `MEMORY` regions, and the peripheral base-address macros come from the same merged configuration.
- Validation fails if two memory regions overlap.
- Validation fails if two peripheral instances use the same IRQ number.

### Non-goals

lxos does not support these items:

- SMP, MMU, Cortex-A cores, and RV64 cores.
- Compilers other than GCC, such as Clang, IAR, and Keil.
- GCC versions older than 14. This includes WCH GCC 8.2 and WCH GCC 12.
- Devicetree syntax, Kconfig syntax, and tools that convert them.
- Graphical or text-based configuration menus, such as menuconfig.
- Network stacks, file systems, USB stacks, and OTA updates in the first release.
- MISRA compliance and functional safety certification.
- Public releases and community processes.

## Configuration system

### Seven layers build one configuration

| Order | Layer | Contents | Example path |
| --- | --- | --- | --- |
| 1 | `arch` | The CPU core: ISA, `-march` and `-mabi` flags, interrupt model, and context switch method. | `arch/riscv/qingke-v4f.yaml` |
| 2 | `soc` | The chip: flash and RAM addresses and sizes, the IRQ table, and peripheral instances with base addresses. | `soc/wch/ch32v307.yaml` |
| 3 | `peripheral` | On-chip peripheral types: driver defaults and optional features. | `peripheral/wch-usart.yaml` |
| 4 | `device` | Off-chip device types, such as SPI flash chips and sensors. | `device/w25q.yaml` |
| 5 | `board` | Pin muxing, the clock tree, enabled instances, and attached devices. | `boards/ch32v307-evt/board.yaml` |
| 6 | `app` | Kernel options, components, threads, and stack sizes. | `<app>/lxos.yaml` |
| 7 | Overlay | Files from `--lxos-overlay` and values from `--lxos-set`. | Command line |

The `board` layer names its SoC in a `soc:` key. The `soc` layer names its core in an `arch:` key. So you select only the board, and lxos finds the other layers.

### Type defaults have the lowest priority

The `arch`, `soc`, `board`, `app`, and overlay layers stack in that order. A later layer overrides an earlier layer.

The `peripheral` and `device` layers are different. They supply only default values for instances:

- Each peripheral instance in the `soc` layer has a `type` key, such as `wch-usart`. The matching file in the `peripheral` layer gives the defaults for that instance.
- Each device instance in the `board` layer gets its defaults from the `device` layer in the same way.
- lxos loads only the type files that the `soc` layer or the `board` layer refers to.
- Each type file also holds the schema for its instances. See [Schemas](#schemas-declare-every-allowed-key).

For a field of an instance, the priority order from lowest to highest is type defaults, `soc`, `board`, `app`, and overlay.

For example, the `wch-usart` type sets 115200 baud, and the CH32V307 EVT board sets `usart1` to 921600 baud. The final value is 921600. If a chip has no USART FIFO, its `soc` layer can turn off the FIFO option that the type enables.

### The xmake yaml addon reads all files

lxos uses the `yaml` addon with these rules:

- `xmake.lua` declares `add_addons("yaml 1.0.0")` with a fixed version. Lua scripts load the addon with `import("@addon.yaml.yaml")`.
- Each file holds one YAML document. Scripts read it with `yaml.loadfile`.
- A file can reuse content with anchors, aliases, and `<<:` merge keys. Files share content only through layer merging. There is no `include` directive.
- The addon follows the YAML 1.2 core schema. So `yes`, `no`, `on`, and `off` are strings. Validation rejects these strings in Boolean fields.
- The addon supports only standard tags. So the merge syntax uses reserved keys, not custom tags such as `!delete`.

We tested xmake v3.1.2 with `yaml` 1.0.0. The results set these design rules:

| Addon behavior | Design rule |
| --- | --- |
| `$delete`, `$append`, and `$remove` parse as plain string keys without quotes, in block mappings and flow mappings. | The reserved-key merge syntax works. |
| `key: null` and `key: ~` keep the key, with the value `yaml.null()`. | A deleted node is different from a missing key. |
| If a mapping has the same key twice, the addon keeps the last value and gives no error. | lxos needs its own duplicate-key check. See [Risks](#risks). |
| A syntax error message includes the line number. | lxos can report the line of a syntax error. |
| Decoded values are plain Lua tables. They have no line numbers and no key order. | Provenance records the file, the layer, and the key path. Generators sort keys. Ordered data, such as interrupt tables, uses lists or explicit indices. |

### lxos generates three files

| File | Contents |
| --- | --- |
| `lxos_config.h` | One macro for each scalar option, such as `LXOS_KERNEL_TICK_HZ`. It also holds peripheral base addresses, IRQ numbers, and pins. |
| `lxos.ld` | The `MEMORY` regions and the stack and heap sizes. The `SECTIONS` part comes from a fixed template for each architecture. |
| `lxos_gen.c` | The vector table or the PFIC interrupt table, the instance tables for peripherals and devices as `const` struct arrays, and the static thread table. |

Generated files go in a directory under `build/` for each configuration. They are not committed. xmake dependency tracking regenerates them only when a YAML input changes.

## Technical specification

### Kernel scope for the MVP

The MVP kernel has these features:

- Preemptive scheduling with at least 32 fixed priorities.
- Optional round-robin time slices for threads that share a priority.
- Threads, semaphores, mutexes with priority inheritance, message queues, event flags, and software timers.
- Static allocation by default, with no heap. Dynamic allocation is an optional component.
- A separate set of API names for interrupt context. ISRs cannot call functions that block.

### Architecture ports

| Core | Example chips | Context switch | Notes |
| --- | --- | --- | --- |
| Cortex-M0+ and Cortex-M3 | STM32G0 and STM32F1 | PendSV | No FPU. |
| Cortex-M4F and Cortex-M7 | STM32F4 and STM32H7 | PendSV with lazy FPU stacking | |
| QingKe V2A (RV32EC) | CH32V003 | Software interrupt and PFIC | 16 general-purpose registers. Uses `-mabi=ilp32e`. |
| QingKe V4B and V4F (RV32IMAC and RV32IMACF) | CH32V203 and CH32V307 | Software interrupt and PFIC | V4F also saves the FPU registers. |

### HPE is part of the MVP

HPE support depends on the compiler:

- With WCH GCC 15.2 (`riscv32-wch-elf-gcc`), lxos enables HPE and the `xw` compressed-instruction extension. ISRs use `__attribute__((interrupt("WCH-Interrupt-fast")))`.
- With standard RISC-V GCC, lxos disables HPE and `xw`. ISRs use `__attribute__((interrupt))`.

Standard RISC-V GCC does not know the WCH attribute. It gives only a warning and compiles the ISR to return with `ret` instead of `mret`. After that ISR runs once, the CPU stays in interrupt state and no more interrupts arrive. So lxos checks the compiler kind when you run `xmake f`.

The context switch must work with HPE. The two QingKe cores store the saved registers in different places:

- QingKe V4 saves registers in an internal hardware stack, up to 3 nesting levels.
- QingKe V2A saves registers on the user stack, up to 2 nesting levels.

A thread switch uses the related bits in the `INTSYSCR` register. The V2A port and the V4 port are separate implementations.

### Merge rules use reserved keys for additions and deletions

The merge follows these rules:

- Mappings merge key by key, at every depth.
- A scalar in a later layer replaces the earlier value.
- A list in a later layer replaces the whole earlier list, unless the layer uses a reserved key.
- If list items are mappings with a `name` field, items with the same `name` merge. The list is not replaced.
- Each final value records its file, its layer, and its key path. `xmake lxos show` and error messages use this record.

This example uses each reserved key:

```yaml
kernel:
  $delete: [timeslice_ms]        # Delete keys that earlier layers set.
components:
  $append: [shell, log]          # Append items to the list.
  $remove: [cpp_runtime]         # Remove list items by value.
uart1: null                      # Delete the whole node.
```

YAML does not allow tabs for indentation, so the example uses spaces.

### Schemas declare every allowed key

Each component, peripheral type, and device type has a schema file in YAML. The schema gives the type, the range, the default, and a description for each field.

Validation treats an undeclared key as an error. This check finds typos in key names.

The schema supports two kinds of dependency:

- `requires` gives an error if the required option is off.
- `implies` turns on another option. An overlay can turn that option off again.

There is no expression language like the one in Kconfig.

### Toolchains, headers, and flashing

All toolchains must be GCC 14 or later. If the version is older, `xmake f` fails with an error that names the required version.

- Cortex-M targets use `arm-none-eabi-gcc` from the Arm GNU Toolchain or from xPack.
- RISC-V targets use WCH GCC 15.2 from the MounRiver toolchain first. If WCH GCC is not installed, lxos falls back to standard RISC-V GCC and disables HPE and `xw`.
- Register definitions come from the CMSIS device headers that ST and WCH supply.
- For flashing and debugging, the MVP gives only a small `xmake run` wrapper around OpenOCD or wlink.

## Risks

| Risk | First sign | Response |
| --- | --- | --- |
| The `yaml` addon has had one release, 1.0.0. It can have parser bugs. | Valid YAML decodes to the wrong value. | Pin the version. Keep a set of parser regression tests. Copy the addon into the repository if needed. |
| The first build downloads the addon from xmake-repo. Offline builds fail. | A CI or intranet build fails on its first run. | Install the addon from a path in the repository with `xmake addon --install /path`. |
| The addon is written in Lua and parses about 2.75 MB/s. Many files slow down `xmake f`. | `xmake f` takes more than 2 s. | Cache the merged result. Parse a file again only when it changes. |
| WCH GCC comes only with MounRiver. Its download URLs are signed and expire, and its license is a vendor license. | CI cannot download the toolchain. | Keep a pinned copy on an internal mirror. Let users set a local toolchain path. |
| A developer uses `WCH-Interrupt-fast` with standard GCC. The ISR returns with `ret`, and the CPU handles only one interrupt. | GCC warns that it ignored an attribute. | Check the compiler kind in `xmake f`. Make the warning an error. |
| The addon keeps the last of two duplicate keys without an error. | A value differs from what the file shows. | Add a line-based duplicate-key check, or fix the addon upstream. |
| The kernel and the thread stacks do not fit in the 2 KB RAM of the CH32V003. | The minimal example fails to link. | Use the CH32V003 as the first size target. |
| The merge syntax and the schemas become one more language to learn. | Maintainers often ask where a value came from. | Keep the syntax small. Use `xmake lxos show` to report where each value came from. |

## Open questions

The first chips are not final. The CH32V307 comes first, then the other CH32V parts that projects use. The STM32 series will be chosen when a project needs them.

## Roadmap

### MVP

- [ ] Configuration: seven-layer loading, merging, schema validation, provenance, and `xmake lxos show`.
- [ ] Generators: `lxos_config.h`, `lxos.ld`, and `lxos_gen.c`.
- [ ] Kernel: scheduler, threads, semaphores, mutexes, message queues, event flags, and software timers.
- [ ] Toolchains: WCH GCC 15.2 with HPE and `xw`, the standard RISC-V GCC fallback, and `arm-none-eabi-gcc`.
- [ ] Ports: QingKe V4F and QingKe V2A with HPE, and the Cortex-M cores for the chosen STM32 series.
- [ ] Drivers: GPIO, USART, and SysTick.
- [ ] Boards: CH32V307 EVT first, CH32V003 EVT to check the size target, and STM32 boards after the series is chosen.

### Version 1.1

- [ ] Tickless idle, stack overflow detection, and MPU and PMP isolation.
- [ ] SPI, I2C, and DMA drivers.
- [ ] Kernel unit tests on QEMU, for cores that QEMU can emulate.

### Version 2.0

- [ ] More STM32 families (G0 and H7) and more CH32V families (CH32V203 and CH32X035).
- [ ] Optional components: shell, logging, and dynamic memory.
