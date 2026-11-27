-- Tests of the configuration system: layer merging, validation messages,
-- xmake lxos show, and the generated files. Each case writes its layers to a
-- temporary project and runs the same pipeline as the lxos.config rule.

import("lxos.config.pipeline")
import("lxos.config.gen")

local failures = 0
local count = 0

-- A test component with bool options, requires and implies.
local TEST_SCHEMA = [[
components:
  shell:
    requires: [components.sem]
  log:
    implies: [components.queue]
keys:
  demo:
    type: map
    keys:
      fast:
        type: bool
        default: false
        implies: [demo.cache]
      cache:
        type: bool
        default: false
      trace:
        type: bool
        default: false
        requires: [demo.cache]
      mode:
        type: string
        values: [a, b]
        default: a
]]

local BOARD = [[
soc: test/chip
kernel:
  tick_hz: 100
  timeslice_ms: 20
components: [sem, mutex]
threads:
  - {name: a, entry: a_main, priority: 3, stack_size: 512}
]]

local SOC = "arch: test/core\n"
local ARCH = [[
kernel:
  max_priorities: 16
arch:
  isa: armv7-m
  port: arch/test
  interrupt_model: nvic
  handlers: {reset: Reset_Handler, switch: PendSV_Handler, tick: SysTick_Handler}
  nvic_prio_bits: 3
  systick_clock_hz: 8000000
]]

-- A soc memory map and interrupt lines; with it lxos also writes lxos.ld and the vector table.
local SOC_MAP = [[
soc:
  memory:
    - {name: FLASH, origin: 0x08000000, length: 0x20000, access: rx}
    - {name: RAM, origin: 0x20000000, length: 20480}
  irq_count: 4
  irqs:
    - {name: USART1, irq: 2}
    - {name: TIM2, irq: 0, handler: tim2_isr}
]]

-- Writes files (path -> text) to a fresh project and returns its root.
function _project(files)
    local rootdir = path.join(os.tmpdir(), "lxos-config-test", tostring(count))
    os.tryrm(rootdir)
    local all = {
        ["boards/b1/board.yaml"] = BOARD,
        ["soc/test/chip.yaml"] = SOC,
        ["arch/test/core.yaml"] = ARCH,
        ["components/test/schema.yaml"] = TEST_SCHEMA,
    }
    for file, text in pairs(files or {}) do
        all[file] = text or nil
    end
    for file, text in pairs(all) do
        if text then
            io.writefile(path.join(rootdir, file), text)
        end
    end
    return rootdir
end

function _load(opt)
    local rootdir = _project(opt.files)
    local core = path.join(os.projectdir(), "xmake", "modules", "lxos", "config", "core.yaml")
    local schema_files = {
        {path = core, display = "lxos core schema"},
        {path = path.join(os.projectdir(), "arch", "schema.yaml"), display = "arch/schema.yaml"},
        {path = path.join(os.projectdir(), "soc", "schema.yaml"), display = "soc/schema.yaml"},
        {path = path.join(os.projectdir(), "components", "kernel", "schema.yaml"), display = "components/kernel/schema.yaml"},
        {path = path.join(rootdir, "components", "test", "schema.yaml"), display = "components/test/schema.yaml"},
    }
    return pipeline.load({
        rootdir = rootdir,
        board = opt.board == nil and "b1" or opt.board,
        app = opt.app and "app/lxos.yaml",
        overlays = opt.overlays,
        sets = opt.sets,
        schema_files = schema_files,
    })
end

function _app(text, extra)
    local files = extra or {}
    files["app/lxos.yaml"] = text
    return files
end

function _case(name, fn)
    count = count + 1
    local ok, message = true, nil
    try
    {
        function () fn() end,
        catch { function (errors) ok, message = false, tostring(errors) end }
    }
    if not ok then
        failures = failures + 1
        print("FAIL %s\n    %s", name, (message:gsub("\n", "\n    ")))
    end
end

function _eq(actual, expected, what)
    if actual ~= expected then
        raise("%s: expected %s, got %s", what, tostring(expected), tostring(actual))
    end
end

-- Runs fn, which must fail, and checks that the message holds every part.
function _fails(fn, parts)
    local message
    try
    {
        function () fn() end,
        catch { function (errors) message = tostring(errors) end }
    }
    if not message then
        raise("expected an error containing %s", parts[1])
    end
    for _, part in ipairs(parts) do
        if not message:find(part, 1, true) then
            raise("error message lacks \"%s\":\n%s", part, message)
        end
    end
end

function _names(threads)
    local names = {}
    for _, t in ipairs(threads) do
        table.insert(names, t.name .. ":" .. t.priority)
    end
    return table.concat(names, ",")
end

function main()
    _case("later layers override earlier ones; unset keys take schema defaults", function ()
        local r = _load({app = true, files = _app("kernel:\n  tick_hz: 1000\n")})
        _eq(r.config.kernel.tick_hz, 1000, "tick_hz from app")
        _eq(r.config.kernel.timeslice_ms, 20, "timeslice_ms from board")
        _eq(r.config.kernel.max_priorities, 16, "max_priorities from arch")
        _eq(r.config.kernel.idle_stack_size, 512, "idle_stack_size default")
        local shown = table.concat(pipeline.show(r, "kernel"), "\n")
        for _, part in ipairs({"kernel.tick_hz = 1000\n    from app/lxos.yaml (app layer)",
                "kernel.timeslice_ms = 20\n    from boards/b1/board.yaml (board layer)",
                "kernel.max_priorities = 16\n    from arch/test/core.yaml (arch layer)",
                "kernel.idle_stack_size = 512\n    from schema default"}) do
            if not shown:find(part, 1, true) then
                raise("show lacks %q:\n%s", part, shown)
            end
        end
    end)

    _case("$delete and null bring back the schema default", function ()
        local r = _load({app = true, files = _app("kernel:\n  $delete: [timeslice_ms]\n  tick_hz: null\n")})
        _eq(r.config.kernel.timeslice_ms, 10, "timeslice_ms default")
        _eq(r.config.kernel.tick_hz, 1000, "tick_hz default")
        _eq(pipeline.show(r, "kernel.timeslice_ms")[2], "    from schema default", "show source")
    end)

    _case("list edits: $remove, $prepend, $append, and plain replacement", function ()
        local r = _load({app = true, files = _app("components:\n  $remove: [sem]\n  $prepend: [timer]\n  $append: [event]\n")})
        _eq(table.concat(r.config.components, ","), "timer,mutex,event", "edited list")
        r = _load({app = true, files = _app("components: [queue]\n")})
        _eq(table.concat(r.config.components, ","), "queue", "replaced list")
    end)

    _case("named list items merge by name and keep their order", function ()
        local r = _load({app = true, overlays = {"o.yaml"}, files = _app([[
threads:
  - {name: b, entry: b_main, priority: 1, stack_size: 256}
  - {name: a, priority: 5}
]], {["o.yaml"] = "threads:\n  $prepend: [{name: c, entry: c_main, priority: 2, stack_size: 128}]\n"})})
        _eq(_names(r.config.threads), "c:2,a:5,b:1", "threads")
        _eq(r.config.threads[2].entry, "a_main", "entry kept from board")
        _eq(pipeline.show(r, "threads.a.priority")[2], "    from app/lxos.yaml (app layer)", "item source")
        _eq(pipeline.show(r, "threads.a.entry")[2], "    from boards/b1/board.yaml (board layer)", "item source")
    end)

    _case("--lxos-set sets scalars, named items and lists after the overlays", function ()
        local r = _load({app = true, overlays = {"o.yaml"}, files = _app("kernel:\n  tick_hz: 1000\n",
            {["o.yaml"] = "kernel:\n  tick_hz: 250\n"}),
            sets = pipeline.split_sets("kernel.tick_hz=500,threads.a.priority=7,components=[sem, timer]")})
        _eq(r.config.kernel.tick_hz, 500, "tick_hz")
        _eq(r.config.threads[1].priority, 7, "thread priority")
        _eq(table.concat(r.config.components, ","), "sem,timer", "components")
        _eq(pipeline.show(r, "kernel.tick_hz")[2], "    from --lxos-set kernel.tick_hz=500 (overlay layer)", "source")
    end)

    _case("implies turns options and components on; requires reports what is missing", function ()
        local r = _load({app = true, files = _app("demo:\n  fast: true\ncomponents:\n  $append: [log]\n")})
        _eq(r.config.demo.cache, true, "implied bool")
        _eq(table.contains(r.config.components, "queue"), true, "implied component")
        _eq(pipeline.show(r, "demo.cache")[2], "    from implied by demo.fast", "implied source")
        -- A later layer may turn the implied option off again.
        r = _load({app = true, files = _app("demo:\n  fast: true\n  cache: false\ncomponents:\n  $append: [log]\n  $remove: [queue]\n")})
        _eq(r.config.demo.cache, false, "implied bool turned off")
        _eq(table.contains(r.config.components, "queue"), false, "implied component removed")
        _fails(function () _load({app = true, files = _app("demo:\n  trace: true\n")}) end,
            {"app/lxos.yaml (app layer): demo.trace: this option requires demo.cache; set demo.cache to true"})
        _fails(function () _load({app = true, files = _app("components: [shell]\n")}) end,
            {"app/lxos.yaml (app layer): components: component shell requires components.sem; add sem to components"})
    end)

    _case("validation errors name the file, layer and key path", function ()
        _fails(function () _load({app = true, files = _app("kernel:\n  tick_hzz: 10\n")}) end,
            {"app/lxos.yaml (app layer): kernel.tick_hzz: unknown key; did you mean \"tick_hz\"?"})
        _fails(function () _load({app = true, files = _app("demo:\n  fast: yes\n")}) end,
            {"app/lxos.yaml (app layer): demo.fast: \"yes\" is a string in YAML 1.2; write true or false"})
        _fails(function () _load({app = true, files = _app("kernel:\n  tick_hz: 0\n")}) end,
            {"kernel.tick_hz: must be at least 1, got 0"})
        _fails(function () _load({app = true, files = _app("kernel:\n  tick_hz: 1.5\n")}) end,
            {"kernel.tick_hz: must be an integer, got 1.5"})
        _fails(function () _load({app = true, files = _app("components: [sem, semm]\n")}) end,
            {"components[2]: must be one of", "got \"semm\""})
        _fails(function () _load({app = true, files = _app("demo:\n  mode: c\n")}) end,
            {"demo.mode: must be one of a, b, got \"c\""})
        -- Priority 16 is valid in the kernel schema but not with the arch's 16 priorities.
        _fails(function () _load({app = true, files = _app("threads:\n  - {name: a, priority: 16}\n")}) end,
            {"app/lxos.yaml (app layer): threads[a].priority: must be less than kernel.max_priorities (16), got 16"})
        _fails(function () _load({app = true, files = _app("threads:\n  - {name: x, entry: x_main, priority: 1}\n")}) end,
            {"threads[x].stack_size: missing; this key is required"})
        _fails(function () _load({app = true, files = _app("threads:\n  - {name: 9x, entry: x, priority: 1, stack_size: 64}\n")}) end,
            {"threads[9x].name: must be a C identifier"})
        _fails(function () _load({app = true, files = _app("kernel:\n  $delete: [tick_hzz]\n")}) end,
            {"app/lxos.yaml (app layer): kernel.tick_hzz: $delete names an unknown key; did you mean \"tick_hz\"?"})
    end)

    _case("several errors are reported together", function ()
        _fails(function () _load({app = true, files = _app("kernel:\n  tick_hz: 0\n  bogus: 1\n")}) end,
            {"kernel.tick_hz: must be at least 1", "kernel.bogus: unknown key"})
    end)

    _case("YAML syntax errors and duplicate keys give the file and line", function ()
        _fails(function () _load({app = true, files = _app("kernel:\n  tick_hz: [1, 2\nthreads: []\n")}) end,
            {"app/lxos.yaml: line ", "the flow node is not closed"})
        _fails(function () _load({app = true, files = _app("kernel:\n  tick_hz: 1\n  timeslice_ms: 2\n  tick_hz: 3\n")}) end,
            {"app/lxos.yaml: line 4: duplicate key \"tick_hz\" (first set on line 2)"})
        _fails(function () _load({app = true, files = _app("threads:\n  - {name: a, priority: 1, name: b}\n")}) end,
            {"app/lxos.yaml: line 2: duplicate key \"name\""})
    end)

    _case("the same key in different mappings and list items is not a duplicate", function ()
        local r = _load({app = true, files = _app([[
threads:
  - name: a
    priority: 1
  - name: b
    entry: b_main
    priority: 2
    stack_size: 64
demo:
  mode: b # comment with name: x
]])})
        _eq(_names(r.config.threads), "a:1,b:2", "threads")
    end)

    _case("the arch: and soc: links are not merged, so the layers can own those mappings", function ()
        local r = _load({})
        _eq(r.config.arch.nvic_prio_bits, 3, "arch.nvic_prio_bits from the arch layer")
        _eq(r.config.soc.memory and #r.config.soc.memory, 0, "soc link is not merged")
        if not gen.config_h(r):find("#define LXOS_ARCH_NVIC_PRIO_BITS%s+3\n") then
            raise("lxos_config.h lacks LXOS_ARCH_NVIC_PRIO_BITS:\n%s", gen.config_h(r))
        end
    end)

    _case("the board chain is found from --board, and unknown boards are listed", function ()
        _fails(function () _load({board = "nope"}) end, {"unknown board \"nope\"; available boards: b1"})
        _fails(function () _load({files = {["soc/test/chip.yaml"] = "arch: test/gone\n"}}) end,
            {"soc/test/chip.yaml (soc layer): arch: no file arch/test/gone.yaml or arch/test/gone/arch.yaml"})
    end)

    _case("generated files: macros, switches and thread table", function ()
        local r = _load({app = true, files = _app("components: [sem, timer]\ndemo:\n  mode: b\n")})
        local h = gen.config_h(r)
        for _, part in ipairs({"#define LXOS_KERNEL_TICK_HZ         100\n", "#define LXOS_KERNEL_MAX_PRIORITIES  16\n",
                "#define LXOS_COMPONENT_SEM   1\n", "#define LXOS_COMPONENT_MUTEX 0\n", "#define LXOS_COMPONENT_TIMER 1\n",
                "#define LXOS_DEMO_MODE  \"b\"\n", "#define LXOS_DEMO_FAST  0\n", " *   board: boards/b1/board.yaml\n"}) do
            if not h:find(part, 1, true) then
                raise("lxos_config.h lacks %q:\n%s", part, h)
            end
        end
        local c = gen.gen_c(r)
        for _, part in ipairs({"void a_main(void *arg);", "static unsigned char lx_stack_a[512]", ".prio = 3,",
                "const unsigned lx_static_thread_count = 1;"}) do
            if not c:find(part, 1, true) then
                raise("lxos_gen.c lacks %q:\n%s", part, c)
            end
        end
        local empty = gen.gen_c(_load({app = true, files = _app("threads: []\n")}))
        if not empty:find("lx_static_thread_count = 0;", 1, true) then
            raise("empty thread table:\n%s", empty)
        end
    end)

    _case("kernel.mutex_pi_chain maps to LXOS_KERNEL_MUTEX_PI_CHAIN and requires the mutex component", function ()
        local r = _load({app = true, files = _app("kernel:\n  mutex_pi_chain: true\n")})
        if not gen.config_h(r):find("#define LXOS_KERNEL_MUTEX_PI_CHAIN%s+1\n") then
            raise("lxos_config.h lacks LXOS_KERNEL_MUTEX_PI_CHAIN 1:\n%s", gen.config_h(r))
        end
        r = _load({app = true, files = _app("components: [sem]\n")})
        if not gen.config_h(r):find("#define LXOS_KERNEL_MUTEX_PI_CHAIN%s+0\n") then
            raise("lxos_config.h lacks LXOS_KERNEL_MUTEX_PI_CHAIN 0:\n%s", gen.config_h(r))
        end
        _fails(function () _load({app = true, files = _app("components: [sem]\nkernel:\n  mutex_pi_chain: true\n")}) end,
            {"kernel.mutex_pi_chain: this option requires components.mutex; add mutex to components"})
    end)

    _case("without soc.memory there is no lxos.ld and no vector table", function ()
        local r = _load({})
        _eq(gen.lxos_ld(r), nil, "lxos.ld")
        if gen.gen_c(r):find(".vectors", 1, true) then
            raise("lxos_gen.c has a vector table without a memory map")
        end
    end)

    _case("soc.memory gives lxos.ld; the nvic vector table puts handlers in their slots", function ()
        local r = _load({app = true, files = _app(SOC_MAP .. "arch:\n  main_stack_size: 2048\n")})
        _eq(gen.lxos_ld(r), [[
/* Generated by lxos from the layers below, in merge order. Do not edit.
 *   arch: arch/test/core.yaml
 *   soc: soc/test/chip.yaml
 *   board: boards/b1/board.yaml
 *   app: app/lxos.yaml
 */
MEMORY
{
	FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 128K
	RAM (rwx)  : ORIGIN = 0x20000000, LENGTH = 20K
}

__lx_main_stack_size = 2048;

INCLUDE lxos_sections.ld
]], "lxos.ld")
        local c = gen.gen_c(r)
        local table_text = c:match("lx_vectors%[%]%)%(void%) = {\n(.-)};")
        if not table_text then
            raise("lxos_gen.c has no vector table:\n%s", c)
        end
        local slots = {}
        for slot in table_text:gmatch("\t([^,]+),") do
            table.insert(slots, slot)
        end
        -- Slot 1 is the stack top, then exceptions 1-15, then IRQ 0-3.
        _eq(#slots, 20, "vector count")
        _eq(slots[1], "(void (*)(void))__lx_main_stack_top", "initial SP")
        _eq(slots[2], "Reset_Handler", "reset")
        _eq(slots[4], "HardFault_Handler", "hard fault")
        _eq(slots[5], "MemManage_Handler", "MemManage on armv7-m")
        _eq(slots[8], "0", "reserved")
        _eq(slots[15], "PendSV_Handler", "switch")
        _eq(slots[16], "SysTick_Handler", "tick")
        _eq(slots[17], "tim2_isr", "IRQ 0")
        _eq(slots[18], "lx_default_handler", "IRQ 1")
        _eq(slots[19], "USART1_IRQHandler", "IRQ 2")
        _eq(slots[20], "lx_default_handler", "IRQ 3")
        for _, part in ipairs({"void tim2_isr(void) __attribute__((weak, alias(\"lx_default_handler\")));",
                "void USART1_IRQHandler(void) __attribute__((weak, alias(\"lx_default_handler\")));"}) do
            if not c:find(part, 1, true) then
                raise("lxos_gen.c lacks %q", part)
            end
        end
        local h = gen.config_h(r)
        if not h:find("#define LXOS_IRQ_USART1 2\n", 1, true) or not h:find("#define LXOS_IRQ_TIM2   0\n", 1, true) then
            raise("lxos_config.h lacks the IRQ numbers:\n%s", h)
        end
        -- ARMv6-M has no MemManage, BusFault, UsageFault or DebugMon.
        c = gen.gen_c(_load({app = true, files = _app(SOC_MAP .. "arch:\n  isa: armv6-m\n")}))
        if c:find("MemManage_Handler", 1, true) or c:find("DebugMon_Handler", 1, true) then
            raise("armv6-m vector table names v7-only exceptions:\n%s", c)
        end
    end)

    _case("pfic: absolute IRQn slots after the port's reset jump; port handlers are not weak", function ()
        local pfic = [[
soc:
  memory:
    - {name: FLASH, origin: 0x0, length: 0x4000, access: rx}
    - {name: RAM, origin: 0x20000000, length: 0x800}
  irq_count: 20
  irqs:
    - {name: USART1, irq: 18}
arch:
  interrupt_model: pfic
  isa: rv32ec
  handlers: {reset: Reset_Handler, switch: SW_Handler, tick: SysTick_Handler}
  hpe: true
  irq_lock_global: true
]]
        local r = _load({app = true, files = _app(pfic)})
        local c = gen.gen_c(r)
        local table_text = c:match("lx_vectors%[%]%)%(void%) = {\n(.-)};")
        if not table_text then
            raise("lxos_gen.c has no vector table:\n%s", c)
        end
        local slots = {}
        for slot in table_text:gmatch("\t([^,]+),") do
            table.insert(slots, slot)
        end
        -- slots[i] is PFIC slot i; slot 0 is the port's jump, so 19 entries.
        _eq(#slots, 19, "slot count")
        _eq(slots[2], "NMI_Handler", "NMI")
        _eq(slots[3], "HardFault_Handler", "HardFault")
        _eq(slots[5], "0", "no Ecall on V2A")
        _eq(slots[12], "SysTick_Handler", "tick")
        _eq(slots[14], "SW_Handler", "switch")
        _eq(slots[16], "lx_default_handler", "IRQ 16")
        _eq(slots[18], "USART1_IRQHandler", "IRQ 18")
        for _, part in ipairs({"void SysTick_Handler(void);\n", "void SW_Handler(void);\n",
                "void USART1_IRQHandler(void) __attribute__((weak"}) do
            if not c:find(part, 1, true) then
                raise("lxos_gen.c lacks %q:\n%s", part, c)
            end
        end
        if c:find("SysTick_Handler(void) __attribute__((weak", 1, true) then
            raise("port handler is weak:\n%s", c)
        end
        local h = gen.config_h(r)
        for _, pat in ipairs({"#define LXOS_ARCH_HPE%s+1\n", "#define LXOS_ARCH_IRQ_LOCK_GLOBAL%s+1\n",
                "#define LXOS_IRQ_USART1 18\n"}) do
            if not h:find(pat) then
                raise("lxos_config.h lacks %s:\n%s", pat, h)
            end
        end
        -- V4 has the Ecall and Break_Point slots.
        c = gen.gen_c(_load({app = true, files = _app((pfic:gsub("rv32ec", "rv32imafc")))}))
        if not c:find("\tEcall_M_Mode_Handler,\n", 1, true) or not c:find("\tBreak_Point_Handler,\n", 1, true) then
            raise("V4 table lacks Ecall/Break_Point:\n%s", c)
        end
        -- Cortex-M configs do not define LXOS_ARCH_HPE.
        if gen.config_h(_load({})):find("LXOS_ARCH_HPE", 1, true) then
            raise("LXOS_ARCH_HPE defined without a QingKe arch")
        end
        _fails(function () _load({app = true, files = _app((pfic:gsub("irq: 18", "irq: 12")))}) end,
            {"soc.irqs[USART1].irq: PFIC external lines start at 16, got 12"})
    end)

    _case("overlapping memory, shared IRQ numbers and IRQs past irq_count are errors", function ()
        _fails(function () _load({app = true, overlays = {"o.yaml"}, files = _app(SOC_MAP, {["o.yaml"] = [[
soc:
  memory:
    - {name: CCM, origin: 0x20004000, length: 0x2000}
  irqs:
    - {name: TIM3, irq: 2}
    - {name: SPI1, irq: 4}
]]})}) end, {"o.yaml (overlay layer): soc.memory[CCM]: overlaps RAM (0x20000000-0x20004FFF)",
            "soc.irqs[TIM3].irq: IRQ 2 is already used by USART1",
            "soc.irqs[SPI1].irq: must be less than soc.irq_count (4), got 4"})
    end)

    _case("the same input gives byte-identical output", function ()
        local text = "kernel: {tick_hz: 1000}\ncomponents: [timer, sem, queue]\n"
        local a, b = _load({app = true, files = _app(text)}), _load({app = true, files = _app(text)})
        _eq(gen.config_h(a), gen.config_h(b), "lxos_config.h")
        _eq(gen.gen_c(a), gen.gen_c(b), "lxos_gen.c")
    end)

    print("config tests: %d of %d passed", count - failures, count)
    return failures == 0
end
