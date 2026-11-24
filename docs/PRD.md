# lxos Product Requirements

lxos is a lightweight RTOS for internal projects. It targets STM32 (Cortex-M) and WCH CH32V (QingKe RISC-V) MCUs, starting with the CH32V307. xmake builds the project. Layered YAML files are the single source of configuration and replace both Kconfig and Devicetree. The xmake `yaml` addon parses them, so a build needs only xmake and GCC 14 or later.

## 1. Summary

**Problem**: Existing RTOS configuration systems are heavy. Zephyr needs CMake, Kconfig, Devicetree, and Python; RT-Thread needs SCons and Kconfig. Internal projects need a small kernel with simple configuration, and first-class support for CH32V features such as HPE (hardware prologue/epilogue), the PFIC interrupt controller, and RV32EC cores.

**Solution**: A minimal kernel and board support package. All options, hardware descriptions, and memory layouts live in seven YAML layers. xmake Lua scripts merge and validate them, then generate a macro header, a linker script, and a small amount of C code.

**Success criteria (MVP acceptance)**

| Metric | Target |
| --- | --- |
| External dependencies | A clean build needs only xmake, the `yaml` addon, and GCC ≥ 14. No Python, CMake, or dtc. |
| Kernel footprint | On CH32V003 (16 KB flash, 2 KB RAM), 2 threads plus a semaphore run with the kernel at ≤ 4 KB ROM and ≤ 512 B RAM, excluding thread stacks. |
| Reproducible output | The same YAML inputs produce byte-identical generated files. |
| Locatable errors | YAML syntax errors report file and line. Validation errors report file, key path, and layer. |
| Porting cost | A new board on a supported SoC needs only a `board.yaml`, with no C or Lua changes. |

## 2. Users and Stories

**Users**

- **Application developers** write code for supported boards and edit only the `app` layer and overlays.
- **Board maintainers** write `board` layers and occasionally `device` descriptions.
- **Porters** add SoCs or CPU architectures by writing `arch`, `soc`, and `peripheral` layers and the matching C code.

**Story 1**: As an application developer, I select a board and build with one command.

- `xmake f --board=ch32v307-evt && xmake` produces `.elf`, `.bin`, and `.map` files.
- An unknown board name fails and lists the available boards.

**Story 2**: As an application developer, I override any option without editing board files.

- `--lxos-overlay=a.yaml,b.yaml` applies one or more overlay files in the given order.
- `--lxos-set=kernel.tick_hz=1000` sets a single key.
- `xmake lxos show <key.path>` prints the final value and the file and layer that last set it.

**Story 3**: As a board maintainer, I add to and remove from inherited configuration instead of replacing it.

- Keys defined by earlier layers can be deleted.
- Lists support append, prepend, remove by value, and full replacement (syntax in section 4.3).

**Story 4**: As a porter, I describe peripherals, interrupts, and memory in one YAML model.

- The vector table, linker `MEMORY` regions, and peripheral base-address macros all come from the same merged configuration.
- Overlapping memory regions and duplicate IRQ numbers fail validation.

**Non-goals**

- SMP, MMU, Cortex-A, and RV64.
- Compilers other than GCC (Clang, IAR, Keil) and GCC older than 14, including WCH GCC 8.2 and 12.
- Devicetree or Kconfig syntax compatibility or conversion tools.
- Graphical or TUI configuration (menuconfig).
- Networking, file systems, USB stacks, and OTA in the first release.
- MISRA compliance and functional safety certification.
- External release and community processes.

## 3. Configuration System

### 3.1 Layers

| Order | Layer | Describes | Example path |
| --- | --- | --- | --- |
| 1 | `arch` | CPU core: ISA, `-march`/`-mabi`, interrupt model, context switch method | `arch/riscv/qingke-v4f.yaml` |
| 2 | `soc` | Chip: flash/RAM addresses and sizes, IRQ table, peripheral instances and base addresses | `soc/wch/ch32v307.yaml` |
| 3 | `peripheral` | On-chip peripheral types: driver defaults, optional features | `peripheral/wch-usart.yaml` |
| 4 | `device` | Off-chip device types, such as SPI flash or sensors | `device/w25q.yaml` |
| 5 | `board` | Pin muxing, clock tree, enabled instances, attached devices | `boards/ch32v307-evt/board.yaml` |
| 6 | `app` | Kernel options, components, threads and stack sizes | `<app>/lxos.yaml` |
| 7 | Overlay | Files from `--lxos-overlay` and values from `--lxos-set` | Command line |

The `board` layer names its SoC with a `soc:` key, and the `soc` layer names its core with an `arch:` key, so users select only a board.

**Precedence**: `arch`, `soc`, `board`, `app`, and overlays stack in that order; later layers override earlier ones. `peripheral` and `device` layers only supply type defaults:

- Each `soc` peripheral instance names a `type` (such as `wch-usart`). The matching `peripheral` file provides that instance's lowest-priority defaults. Device instances declared in `board` take defaults from the `device` layer the same way.
- For any instance field, the effective order is: type defaults < `soc` < `board` < `app` < overlay.
- Only type files referenced by `soc` or `board` are loaded.
- Example: `wch-usart` defaults to 115200 baud and the board sets `usart1` to 921600, so the result is 921600. A `soc` layer can disable a type-default feature the chip lacks, such as a FIFO.
- Each type file also carries the schema for its instances (section 4.4).

### 3.2 Parsing with the xmake `yaml` addon

- Declare `add_addons("yaml 1.0.0")` with a pinned version and use `import("@addon.yaml.yaml")` in Lua scripts.
- Each file holds exactly one YAML document, read with `yaml.loadfile`.
- Anchors, aliases, and `<<:` merge keys may be used within a file. Reuse across files happens only through layer merging; there is no `include` directive.
- The addon follows the YAML 1.2 core schema, so `yes`/`no`/`on`/`off` are strings. Schema validation rejects them in boolean fields.
- The addon supports only standard tags, so merge operations use reserved keys instead of custom tags (section 4.3).

Verified behavior of xmake v3.1.2 with `yaml` 1.0.0:

| Behavior | Design consequence |
| --- | --- |
| Unquoted `$delete`, `$append`, `$remove` parse as plain string keys in block and flow mappings | The reserved-key merge syntax works |
| `key: null` and `key: ~` keep the key with a `yaml.null()` value | Deleting a node is distinguishable from an absent key |
| Duplicate keys in one mapping silently keep the last value | A separate duplicate-key check is needed (see Risks) |
| Syntax errors report a line number | Syntax errors are locatable |
| Decoded values are plain Lua tables with no line numbers and no key order | Provenance records file, layer, and key path only. Generators sort keys for reproducible output. Ordered data, such as interrupt tables, uses lists or explicit indices. |

### 3.3 Generated outputs

| Output | Contents |
| --- | --- |
| `lxos_config.h` | Macros for all scalar options (for example `LXOS_KERNEL_TICK_HZ`), peripheral base addresses, IRQ numbers, pins |
| `lxos.ld` | `MEMORY` regions and stack/heap sizes; `SECTIONS` come from a fixed per-architecture template |
| `lxos_gen.c` | Vector table or PFIC interrupt table, peripheral and device instance tables (`const` struct arrays), static thread table |

Generated files go in a per-configuration directory under `build/` and are not committed. They are regenerated only when YAML inputs change, using xmake dependency tracking.

## 4. Technical Specification

### 4.1 Kernel MVP scope

- Preemptive fixed-priority scheduling with at least 32 priorities; optional round-robin time slicing within a priority.
- Threads, semaphores, mutexes with priority inheritance, message queues, event flags, software timers.
- Static allocation by default with no heap dependency; dynamic allocation is an optional component.
- Separate API names for interrupt context; blocking calls are not allowed in ISRs.

### 4.2 Architecture ports

| Core | Example chips | Context switch | Notes |
| --- | --- | --- | --- |
| Cortex-M0+/M3 | STM32G0 / STM32F1 | PendSV | No FPU |
| Cortex-M4F/M7 | STM32F4 / STM32H7 | PendSV, lazy FPU stacking | |
| QingKe V2A (RV32EC) | CH32V003 | Software interrupt + PFIC | 16 GPRs, `-mabi=ilp32e` |
| QingKe V4B/V4F (RV32IMAC/F) | CH32V203 / CH32V307 | Software interrupt + PFIC | V4F saves FP registers |

**HPE support (MVP)**

- With WCH GCC 15.2 (`riscv32-wch-elf`), HPE and the `xw` compressed-instruction extension are enabled, and ISRs use `__attribute__((interrupt("WCH-Interrupt-fast")))`.
- With standard RISC-V GCC, the WCH attribute is only a warning and the ISR returns with `ret` instead of `mret`. lxos therefore disables HPE and `xw` in that case, uses `__attribute__((interrupt))`, and checks the compiler kind at configure time.
- Context switching must cooperate with HPE. QingKe V4 uses an internal hardware stack nested up to 3 levels; V2A pushes to the user stack, nested up to 2 levels. Thread switches use the relevant `INTSYSCR` bits. V2A and V4 ports are implemented separately.

### 4.3 Merge rules

- Mappings merge recursively by key.
- Scalars from later layers replace earlier values.
- Lists are replaced as a whole by default.
- Reserved `$` keys express additions and deletions:

```yaml
kernel:
  $delete: [timeslice_ms]        # delete keys defined by earlier layers
components:
  $append: [shell, log]          # append to the list
  $remove: [cpp_runtime]         # remove list elements by value
uart1: null                      # delete the whole node
```

- List elements that are mappings with a `name` field merge by `name` instead of replacing the whole list.
- Each final value records its source file, layer, and key path for `xmake lxos show` and error messages.

### 4.4 Schemas and dependencies

- Every component, peripheral type, and device type has a YAML schema declaring field types, ranges, defaults, and descriptions.
- Two dependency forms only: `requires` (error when missing) and `implies` (enables another option; overlays can turn it off). There is no Kconfig-style expression language.
- Keys not declared in a schema are errors, to catch typos.

### 4.5 Integration

- **Toolchains**: GCC ≥ 14 for all targets, checked at configure time with a clear error.
  - Cortex-M: `arm-none-eabi-gcc` (Arm GNU Toolchain or xPack).
  - RISC-V: the vendor GCC first (WCH GCC 15.2 from the MounRiver toolchain); standard RISC-V GCC only as a fallback, with HPE and `xw` disabled.
- **Register definitions**: vendor CMSIS device headers from ST and WCH.
- **Flashing and debugging**: the MVP provides only a thin `xmake run` wrapper around OpenOCD or wlink.

## 5. Risks

| Risk | Earliest signal | Mitigation |
| --- | --- | --- |
| The `yaml` addon has a single release (1.0.0) and may have parser bugs | Valid YAML decodes incorrectly | Pin the version; keep parser regression cases; vendor the addon if needed |
| First build downloads the addon from xmake-repo and fails offline | CI or intranet builds fail on first run | Support installing the addon from a repository path (`xmake addon --install /path`) |
| Pure-Lua parsing (~2.75 MB/s) slows configuration with many files | Configure step exceeds 2 s | Cache merged results and re-parse only changed inputs |
| WCH GCC ships only with MounRiver, behind signed, expiring download URLs and a vendor license | CI cannot fetch the toolchain | Mirror a pinned version internally; allow a local toolchain path |
| `WCH-Interrupt-fast` used with standard GCC makes ISRs return with `ret`, so only one interrupt is ever handled | Ignored-attribute warning at compile time | Detect the compiler kind at configure time; promote the warning to an error |
| Duplicate keys in one file are silently overwritten | Values differ from what the file shows | Add a line-based duplicate-key check, or fix upstream |
| CH32V003's 2 KB RAM cannot fit the kernel plus stacks | The minimal example fails to link | Use CH32V003 as the earliest footprint target |
| The merge syntax and schemas become another language to learn | Maintainers often ask where a value came from | Keep the syntax small; `xmake lxos show` reports provenance |

## 6. Open Questions

- **Initial chips**: CH32V307 first, followed by other CH32V parts used by actual projects. The STM32 series will be chosen when projects require them.

## 7. Roadmap

**MVP**

- [ ] Configuration: seven-layer loading, merging, schema validation, provenance, `xmake lxos show`
- [ ] Generators: `lxos_config.h`, `lxos.ld`, `lxos_gen.c`
- [ ] Kernel: scheduler, threads, semaphores, mutexes, message queues, event flags, software timers
- [ ] Toolchains: WCH GCC 15.2 (HPE and `xw`), standard RISC-V GCC fallback, `arm-none-eabi-gcc`
- [ ] Ports: QingKe V4F and V2A with HPE, plus the Cortex-M cores chosen for STM32
- [ ] Drivers: GPIO, USART, SysTick
- [ ] Boards: CH32V307 EVT first; CH32V003 EVT for footprint validation; STM32 boards once chosen

**v1.1**

- [ ] Tickless idle, stack overflow detection, MPU/PMP isolation
- [ ] SPI, I2C, and DMA drivers
- [ ] Kernel unit tests on QEMU, where QEMU covers the target core

**v2.0**

- [ ] More STM32 (G0, H7) and CH32V (CH32V203, CH32X035) families
- [ ] Optional components: shell, logging, dynamic memory
