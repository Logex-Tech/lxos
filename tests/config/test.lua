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
  arch:
    type: map
    keys:
      prio_bits: {type: int, default: 8}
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
local ARCH = "kernel:\n  max_priorities: 16\narch:\n  prio_bits: 4\n"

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
        _eq(r.config.arch.prio_bits, 4, "arch.prio_bits from the arch layer")
        _eq(r.config.soc, nil, "soc link")
        if not gen.config_h(r):find("#define LXOS_ARCH_PRIO_BITS 4\n", 1, true) then
            raise("lxos_config.h lacks LXOS_ARCH_PRIO_BITS:\n%s", gen.config_h(r))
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

    _case("the same input gives byte-identical output", function ()
        local text = "kernel: {tick_hz: 1000}\ncomponents: [timer, sem, queue]\n"
        local a, b = _load({app = true, files = _app(text)}), _load({app = true, files = _app(text)})
        _eq(gen.config_h(a), gen.config_h(b), "lxos_config.h")
        _eq(gen.gen_c(a), gen.gen_c(b), "lxos_gen.c")
    end)

    print("config tests: %d of %d passed", count - failures, count)
    return failures == 0
end
