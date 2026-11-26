-- Finds the layers of one build, merges and validates them, and writes the
-- generated files. Used by the lxos.config rule and by xmake lxos show.

import("lxos.config.loader")
import("lxos.config.merge")
import("lxos.config.schema")
import("lxos.config.gen")

function _display(rootdir, file)
    return path.relative(path.absolute(file, rootdir), rootdir):gsub("\\", "/")
end

-- Returns the file of a layer reference: <dir>/<ref>.yaml or <dir>/<ref>/<name>.yaml.
function _find_layer(rootdir, dir, ref, name)
    local candidates = {path.join(rootdir, dir, ref .. ".yaml"), path.join(rootdir, dir, ref, name .. ".yaml")}
    for _, candidate in ipairs(candidates) do
        if os.isfile(candidate) then
            return candidate
        end
    end
    return nil, format("%s/%s.yaml or %s/%s/%s.yaml", dir, ref, dir, ref, name)
end

function _boards(rootdir)
    local names = {}
    for _, file in ipairs(os.files(path.join(rootdir, "boards", "*", "board.yaml"))) do
        table.insert(names, path.filename(path.directory(file)))
    end
    table.sort(names)
    return names
end

-- Splits a --lxos-set value into "path=value" items. A comma separates two
-- items only when the next item starts with "path=", so values such as
-- "[a, b]" keep their commas.
function split_sets(text)
    local items, start, from = {}, 1, 1
    while true do
        local comma = text:find(",", from, true)
        if not comma then
            break
        end
        if text:sub(comma + 1):match("^%s*[%w_%-][%w_%-%.%[%]]*%s*=") then
            table.insert(items, text:sub(start, comma - 1))
            start = comma + 1
        end
        from = comma + 1
    end
    table.insert(items, text:sub(start))
    local result = {}
    for _, item in ipairs(items) do
        item = item:trim()
        if item ~= "" then
            table.insert(result, item)
        end
    end
    return result
end

function _split_list(text)
    local result = {}
    for item in (text or ""):gmatch("[^,]+") do
        item = item:trim()
        if item ~= "" then
            table.insert(result, item)
        end
    end
    return result
end

-- Splits a key path such as "threads.blinky.priority" or
-- "threads[blinky].priority" into segments.
function _segments(key)
    local segments = {}
    for part in key:gsub("%[([^%]]*)%]", ".%1"):gmatch("[^%.]+") do
        table.insert(segments, part)
    end
    return segments
end

-- Returns a layer document that sets the value at segments. A segment after a
-- list of named mappings names an item of it.
function _set_doc(config, segments, i, value, item)
    local key = segments[i]
    local node = type(config) == "table" and merge.is_map(config) and config[key] or nil
    if i == #segments then
        return {[key] = value}
    end
    if merge.is_list(node) and merge.is_named_list(node) then
        if i + 1 == #segments then
            raise("--lxos-set: %s: name a key of the item, such as %s.%s.priority=3", table.concat(segments, "."),
                key, segments[i + 1])
        end
        local name = segments[i + 1]
        local current
        for _, entry in ipairs(node or {}) do
            if entry.name == name then
                current = entry
            end
        end
        local fields = _set_doc(current, segments, i + 2, value)
        fields.name = name
        return {[key] = {fields}}
    end
    return {[key] = _set_doc(node, segments, i + 1, value)}
end

-- Returns the options of a target: rootdir, board, app, overlays and sets.
function options(target)
    import("core.project.config")
    return {
        rootdir = os.projectdir(),
        board = config.get("board"),
        app = target:values("lxos.app"),
        arch = target:values("lxos.arch"),
        overlays = _split_list(config.get("lxos-overlay")),
        sets = split_sets(config.get("lxos-set") or ""),
    }
end

-- Returns the layer files in merge order: {path, display, layer, link}. link
-- is the key that names the next layer down (soc: in the board layer, arch:
-- in the soc layer); it is used to find the files and is not merged, so the
-- arch and soc layers can own arch: and soc: mappings of their own.
function layers(opt)
    local rootdir = opt.rootdir
    local result = {}
    if opt.arch then
        -- A target that names its arch, such as a port test, has no board or soc layer.
        local arch, tried = _find_layer(rootdir, "arch", opt.arch, "arch")
        if not arch then
            raise("lxos.arch: no file %s", tried)
        end
        table.insert(result, {path = arch, display = _display(rootdir, arch), layer = "arch"})
    elseif opt.board and opt.board ~= "" then
        local board = path.join(rootdir, "boards", opt.board, "board.yaml")
        if not os.isfile(board) then
            local names = _boards(rootdir)
            raise("unknown board \"%s\"; available boards: %s", opt.board,
                #names > 0 and table.concat(names, ", ") or "(none yet)")
        end
        local board_display = _display(rootdir, board)
        local board_doc = loader.load(board, board_display)
        if type(board_doc.soc) ~= "string" then
            raise("%s (board layer): soc: missing; name the SoC, such as soc: wch/ch32v307", board_display)
        end
        local soc, tried = _find_layer(rootdir, "soc", board_doc.soc, "soc")
        if not soc then
            raise("%s (board layer): soc: no file %s", board_display, tried)
        end
        local soc_display = _display(rootdir, soc)
        local soc_doc = loader.load(soc, soc_display)
        if type(soc_doc.arch) ~= "string" then
            raise("%s (soc layer): arch: missing; name the CPU core, such as arch: riscv/qingke-v4f", soc_display)
        end
        local arch, tried_arch = _find_layer(rootdir, "arch", soc_doc.arch, "arch")
        if not arch then
            raise("%s (soc layer): arch: no file %s", soc_display, tried_arch)
        end
        table.insert(result, {path = arch, display = _display(rootdir, arch), layer = "arch"})
        table.insert(result, {path = soc, display = soc_display, layer = "soc", link = "arch"})
        table.insert(result, {path = board, display = board_display, layer = "board", link = "soc"})
    end
    if opt.app then
        local app = path.absolute(opt.app, rootdir)
        if not os.isfile(app) then
            raise("app layer %s not found", _display(rootdir, app))
        end
        table.insert(result, {path = app, display = _display(rootdir, app), layer = "app"})
    end
    for _, overlay in ipairs(opt.overlays or {}) do
        local file = path.absolute(overlay, rootdir)
        if not os.isfile(file) then
            raise("--lxos-overlay: %s not found", overlay)
        end
        table.insert(result, {path = file, display = _display(rootdir, file), layer = "overlay"})
    end
    return result
end

-- Returns the schema files: the core schema, arch/schema.yaml, then
-- components/*/schema.yaml.
function schema_files(rootdir)
    local files = {{path = path.join(os.scriptdir(), "core.yaml")}}
    if os.isfile(path.join(rootdir, "arch", "schema.yaml")) then
        table.insert(files, {path = path.join(rootdir, "arch", "schema.yaml")})
    end
    local found = os.files(path.join(rootdir, "components", "*", "schema.yaml"))
    table.sort(found)
    for _, file in ipairs(found) do
        table.insert(files, {path = file})
    end
    for _, file in ipairs(files) do
        file.display = _display(rootdir, file.path)
        if file.path:startswith(os.scriptdir()) then
            file.display = "lxos core schema"
        end
    end
    return files
end

-- Loads, merges and validates one build's configuration. Returns
-- {config, state, schema, sources, inputs}; raises an error that names the
-- file, layer and key path of each problem.
function load(opt)
    local rootdir = opt.rootdir
    local sch = schema.load(opt.schema_files or schema_files(rootdir))
    local state = merge.new()
    local sources = {}
    for _, layer in ipairs(layers(opt)) do
        local doc = loader.load(layer.path, layer.display)
        if layer.link then
            doc[layer.link] = nil
        end
        merge.apply(state, doc, {file = layer.display, layer = layer.layer})
        table.insert(sources, {layer = layer.layer, file = layer.display})
    end
    for _, item in ipairs(opt.sets or {}) do
        local key, text = item:match("^%s*([^=]-)%s*=(.*)$")
        if not key or key == "" then
            raise("--lxos-set: %s: write key.path=value, such as kernel.tick_hz=1000", item)
        end
        local value
        try
        {
            function ()
                value = loader.decode_value(text)
            end,
            catch
            {
                function (errors)
                    raise("--lxos-set: %s: the value is not valid YAML: %s", item,
                        tostring(errors):match("yaml: line %d+: ([^\n]*)") or tostring(errors))
                end
            }
        }
        if value == nil then
            value = loader.null()
        end
        local doc = _set_doc(state.config, _segments(key), 1, value)
        merge.apply(state, doc, {file = "--lxos-set " .. item:trim(), layer = "overlay"})
        table.insert(sources, {layer = "overlay", file = "--lxos-set " .. item:trim()})
    end
    local config = schema.validate(sch, state)
    return {config = config, state = state, schema = sch, sources = sources}
end

function _write(file, text)
    if not os.isfile(file) or io.readfile(file) ~= text then
        io.writefile(file, text)
    end
end

-- Writes lxos_config.h and lxos_gen.c to outdir. Unchanged files keep their
-- time stamps, so a configuration change rebuilds only what depends on it.
function generate(result, outdir)
    os.mkdir(outdir)
    _write(path.join(outdir, "lxos_config.h"), gen.config_h(result))
    _write(path.join(outdir, "lxos_gen.c"), gen.gen_c(result))
end

-- Returns the canonical path of key and the final value at it, walking named
-- lists by name: "threads.blinky.priority" is "threads[blinky].priority".
function _lookup(config, key)
    local value, canonical = config, ""
    local segments = _segments(key)
    local i = 1
    while i <= #segments do
        local segment = segments[i]
        if merge.is_list(value) then
            local found
            for index, item in ipairs(value) do
                if type(item) == "table" and item.name == segment then
                    found, canonical = item, merge.join_item(canonical, segment)
                end
                if not found and tostring(index) == segment then
                    found, canonical = item, format("%s[%d]", canonical, index)
                end
                if found then
                    break
                end
            end
            value = found
        elseif type(value) == "table" then
            value, canonical = value[segment], merge.join(canonical, segment)
        else
            value = nil
        end
        if value == nil then
            raise("%s: no such key in the configuration", key)
        end
        i = i + 1
    end
    return canonical, value
end

function _value_text(value)
    if type(value) == "table" then
        return loader.encode(value):trim():gsub("\n", " ")
    end
    return tostring(value)
end

function _source(result, path)
    -- The merge records every key a layer sets, so a key without an origin
    -- has its schema default.
    local origin = result.state.origins[path]
    return origin and merge.describe(origin) or "schema default"
end

-- Returns the lines that xmake lxos show prints for key: each value below it
-- and the file and layer that set it.
function show(result, key)
    local lines = {}
    local function walk(path, value)
        if type(value) == "table" and not merge.is_empty(value) and
                (merge.is_map(value) or merge.is_named_list(value)) then
            if merge.is_map(value) then
                for _, k in ipairs(merge.sorted_keys(value)) do
                    walk(merge.join(path, k), value[k])
                end
            else
                for _, item in ipairs(value) do
                    walk(merge.join_item(path, item.name), item)
                end
            end
            return
        end
        table.insert(lines, format("%s = %s", path, _value_text(value)))
        table.insert(lines, format("    from %s", _source(result, path)))
    end
    if key and key ~= "" then
        walk(_lookup(result.config, key))
    else
        for _, k in ipairs(merge.sorted_keys(result.config)) do
            walk(k, result.config[k])
        end
    end
    return lines
end
