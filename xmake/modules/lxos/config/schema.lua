-- Loads schema files and checks a merged configuration against them.
--
-- A schema file holds:
--   doc:        what the component is.
--   keys:       the top-level keys it owns, each a schema node.
--   components: names it adds to the configuration's components list, each
--               with optional doc, requires and implies.
--
-- A schema node has a type (bool, int, string, ident, list or map) and
-- optional doc, default, required, min, max, values (allowed values),
-- less_than (key path of an int the value must stay below), items (node of
-- each list item), keys (nodes of a map's keys), and for bool nodes requires
-- and implies. requires and implies name a bool key path, such as
-- kernel.timer_thread, or a component, such as components.mutex.

import("lxos.config.loader")
import("lxos.config.merge")

local TYPES = {bool = true, int = true, string = true, ident = true, list = true, map = true}
local NODE_KEYS = {
    type = true, doc = true, default = true, required = true, min = true, max = true,
    values = true, less_than = true, items = true, keys = true, requires = true, implies = true,
}
local FILE_KEYS = {doc = true, keys = true, components = true}
local COMPONENT_KEYS = {doc = true, requires = true, implies = true}

function _check_keys(map, allowed, where)
    for _, key in ipairs(merge.sorted_keys(map)) do
        if not allowed[key] then
            raise("%s: unknown schema key \"%s\"", where, tostring(key))
        end
    end
end

function _check_node(node, file, path)
    local where = file .. ": " .. path
    if not merge.is_map(node) then
        raise("%s: a schema node must be a mapping with a type", where)
    end
    _check_keys(node, NODE_KEYS, where)
    if not TYPES[node.type] then
        raise("%s: type must be one of bool, int, string, ident, list or map", where)
    end
    if node.type == "map" then
        node.keys = node.keys or {}
        for _, key in ipairs(merge.sorted_keys(node.keys)) do
            _check_node(node.keys[key], file, path .. ".keys." .. key)
        end
    elseif node.type == "list" then
        if node.items == nil then
            raise("%s: a list needs items", where)
        end
        _check_node(node.items, file, path .. ".items")
    end
    if (node.requires or node.implies) and node.type ~= "bool" then
        raise("%s: only bool keys take requires and implies", where)
    end
    node.file = file
end

-- Collects the bool nodes outside lists that have requires or implies.
function _collect_sources(node, path, sources)
    if node.type == "map" then
        for _, key in ipairs(merge.sorted_keys(node.keys)) do
            _collect_sources(node.keys[key], merge.join(path, key), sources)
        end
    elseif node.requires or node.implies then
        table.insert(sources, {path = path, requires = node.requires or {}, implies = node.implies or {}})
    end
end

-- Returns the node of a dotted key path outside lists, or nil.
function node_at(schema, path)
    local node = schema.root
    for key in path:gmatch("[^%.]+") do
        if node.type ~= "map" or not node.keys[key] then
            return nil
        end
        node = node.keys[key]
    end
    return node
end

-- files: list of {path = ..., display = ...}. The first file is the core
-- schema, which declares the components list.
function load(files)
    local schema = {root = {type = "map", keys = {}}, components = {}, files = {}}
    for _, file in ipairs(files) do
        local doc = loader.load(file.path, file.display)
        _check_keys(doc, FILE_KEYS, file.display)
        for _, key in ipairs(merge.sorted_keys(doc.keys or {})) do
            local owner = schema.root.keys[key]
            if owner then
                raise("%s: keys.%s: already declared in %s", file.display, key, owner.file)
            end
            _check_node(doc.keys[key], file.display, "keys." .. key)
            schema.root.keys[key] = doc.keys[key]
        end
        for _, name in ipairs(merge.sorted_keys(doc.components or {})) do
            local component = doc.components[name]
            if loader.is_null(component) then
                component = {}
            end
            local where = file.display .. ": components." .. name
            if schema.components[name] then
                raise("%s: already declared in %s", where, schema.components[name].file)
            end
            if not merge.is_map(component) and not merge.is_empty(component) then
                raise("%s: must be a mapping", where)
            end
            _check_keys(component, COMPONENT_KEYS, where)
            component.file = file.display
            schema.components[name] = component
        end
        table.insert(schema.files, file.display)
    end

    local names = merge.sorted_keys(schema.components)
    local list = schema.root.keys.components
    if list then
        list.items.values = names
    end

    -- Sources of requires and implies, in a fixed order.
    schema.sources = {}
    for _, name in ipairs(names) do
        local component = schema.components[name]
        if component.requires or component.implies then
            table.insert(schema.sources, {path = "components." .. name, component = name,
                requires = component.requires or {}, implies = component.implies or {}})
        end
    end
    _collect_sources(schema.root, "", schema.sources)
    for _, source in ipairs(schema.sources) do
        for _, ref in ipairs(table.join(source.requires, source.implies)) do
            local name = type(ref) == "string" and ref:match("^components%.(.+)$")
            local ok
            if name then
                ok = schema.components[name] ~= nil
            else
                local node = type(ref) == "string" and node_at(schema, ref)
                ok = node and node.type == "bool"
            end
            if not ok then
                raise("%s: %s refers to %s, which is not a declared component or bool key",
                    source.component and schema.components[source.component].file or node_at(schema, source.path).file,
                    source.path, tostring(ref))
            end
        end
    end
    return schema
end

function _show(value)
    if type(value) == "string" then
        return "\"" .. value .. "\""
    elseif type(value) == "table" then
        return merge.is_list(value) and "a list" or "a mapping"
    elseif loader.is_null(value) then
        return "null"
    end
    return tostring(value)
end

function _distance(a, b)
    local prev = {}
    for j = 0, #b do
        prev[j] = j
    end
    for i = 1, #a do
        local cur = {[0] = i}
        for j = 1, #b do
            local cost = a:sub(i, i) == b:sub(j, j) and 0 or 1
            cur[j] = math.min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost)
        end
        prev = cur
    end
    return prev[#b]
end

function _suggest(key, candidates)
    local best, best_distance
    for _, candidate in ipairs(candidates) do
        local d = _distance(key, candidate)
        if d <= math.max(2, #key // 3) and (not best_distance or d < best_distance) then
            best, best_distance = candidate, d
        end
    end
    return best and format("; did you mean \"%s\"?", best) or ""
end

function _copy(value)
    if type(value) ~= "table" then
        return value
    end
    local result = {}
    for k, v in pairs(value) do
        result[k] = _copy(v)
    end
    if merge.is_list(value) or loader.is_marked_as_array(value) then
        loader.mark_as_array(result)
    end
    return result
end

function _default(node)
    if node.default ~= nil then
        return _copy(node.default)
    end
    if node.type == "map" then
        local result = {}
        for _, key in ipairs(merge.sorted_keys(node.keys)) do
            result[key] = _default(node.keys[key])
        end
        return result
    elseif node.type == "list" then
        return loader.mark_as_array({})
    end
end

local BOOL_WORDS = {yes = true, no = true, on = true, off = true, ["true"] = true, ["false"] = true, y = true, n = true}

-- Returns the checked value, with defaults filled in, and adds messages to ctx.errors.
function _check(node, value, path, ctx)
    local function err(fmt, ...)
        table.insert(ctx.errors, format("%s: %s: %s", merge.where(ctx.state, path), path, format(fmt, ...)))
    end
    if value == nil then
        if node.required then
            err("missing; this key is required")
        end
        return _default(node)
    end

    local t = node.type
    if t == "map" then
        if not merge.is_map(value) then
            err("must be a mapping, got %s", _show(value))
            return _default(node)
        end
        local names = merge.sorted_keys(node.keys)
        for _, key in ipairs(merge.sorted_keys(value)) do
            if not node.keys[key] then
                table.insert(ctx.errors, format("%s: %s: unknown key%s", merge.where(ctx.state, merge.join(path, key)),
                    merge.join(path, key), _suggest(key, names)))
            end
        end
        local result = {}
        for _, key in ipairs(names) do
            result[key] = _check(node.keys[key], value[key], merge.join(path, key), ctx)
        end
        return result
    elseif t == "list" then
        if not (merge.is_list(value) or merge.is_empty(value)) then
            err("must be a list, got %s", _show(value))
            return _default(node)
        end
        local named = node.items.type == "map" and node.items.keys.name ~= nil
        local result, seen = {}, {}
        for i, item in ipairs(value) do
            local p = format("%s[%d]", path, i)
            if named and type(item) == "table" and type(item.name) == "string" then
                p = merge.join_item(path, item.name)
            end
            result[i] = _check(node.items, item, p, ctx)
            if type(item) ~= "table" then
                if seen[item] then
                    err("lists %s twice", _show(item))
                end
                seen[item] = true
            end
        end
        return loader.mark_as_array(result)
    elseif t == "bool" then
        if type(value) ~= "boolean" then
            if type(value) == "string" and BOOL_WORDS[value:lower()] then
                err("%s is a string in YAML 1.2; write true or false", _show(value))
            else
                err("must be true or false, got %s", _show(value))
            end
            return _default(node)
        end
    elseif t == "int" then
        if math.type(value) ~= "integer" then
            err("must be an integer, got %s", _show(value))
            return _default(node)
        end
        if node.min and value < node.min then
            err("must be at least %d, got %d", node.min, value)
        end
        if node.max and value > node.max then
            err("must be at most %d, got %d", node.max, value)
        end
        if node.less_than then
            table.insert(ctx.deferred, {path = path, value = value, ref = node.less_than})
        end
    elseif t == "string" or t == "ident" then
        if type(value) ~= "string" then
            err("must be a string, got %s", _show(value))
            return _default(node)
        end
        if t == "ident" and not value:match("^[%a_][%w_]*$") then
            err("must be a C identifier (letters, digits and _, not starting with a digit), got %s", _show(value))
        end
    end
    if node.values and not table.contains(node.values, value) then
        local shown = {}
        for _, v in ipairs(node.values) do
            table.insert(shown, tostring(v))
        end
        err("must be one of %s, got %s", table.concat(shown, ", "), _show(value))
    end
    return value
end

-- Returns the value at a dotted key path outside lists.
function _get(config, path)
    local value = config
    for key in path:gmatch("[^%.]+") do
        if type(value) ~= "table" then
            return nil
        end
        value = value[key]
    end
    return value
end

function _set(config, path, new)
    local keys = path:split(".", {plain = true})
    local value = config
    for i = 1, #keys - 1 do
        value = value[keys[i]]
    end
    value[keys[#keys]] = new
end

function _is_on(final, ref)
    local name = ref:match("^components%.(.+)$")
    if name then
        return table.contains(final.components or {}, name)
    end
    return _get(final, ref) == true
end

function _removed(state, name)
    for _, remove in ipairs(state.removes) do
        if remove.path == "components" and remove.value == name then
            return true
        end
    end
    return false
end

-- Applies implies: turns on each implied option that no layer set (an
-- implied component is added unless a layer removed it with $remove).
function _apply_implies(schema, state, final)
    local changed = true
    while changed do
        changed = false
        for _, source in ipairs(schema.sources) do
            if _is_on(final, source.path) then
                for _, ref in ipairs(source.implies) do
                    local name = ref:match("^components%.(.+)$")
                    if name then
                        if not _is_on(final, ref) and not _removed(state, name) then
                            table.insert(final.components, name)
                            state.origins[merge.join_item("components", name)] = {implied_by = source.path}
                            changed = true
                        end
                    elseif _get(final, ref) ~= true and not state.origins[ref] then
                        _set(final, ref, true)
                        state.origins[ref] = {implied_by = source.path}
                        changed = true
                    end
                end
            end
        end
    end
end

-- Checks state.config against schema. Returns the final configuration with
-- defaults filled in, or raises one error that lists every problem.
function validate(schema, state)
    local ctx = {state = state, errors = {}, deferred = {}}
    local final = _check(schema.root, state.config, "", ctx)

    -- Keys removed with $delete must exist, so that a typo is not silently ignored.
    for _, delete in ipairs(state.deletes) do
        if not delete.path:find("[", 1, true) then
            local up = node_at(schema, merge.parent(delete.path))
            local key = delete.path:match("([^%.]+)$")
            if up and up.type == "map" and not up.keys[key] then
                table.insert(ctx.errors, format("%s: %s: $delete names an unknown key%s",
                    merge.describe(delete.origin), delete.path, _suggest(key, merge.sorted_keys(up.keys))))
            end
        end
    end
    local components = schema.root.keys.components
    for _, remove in ipairs(state.removes) do
        if remove.path == "components" and components and not table.contains(components.items.values, remove.value) then
            table.insert(ctx.errors, format("%s: components: $remove names an unknown component %s%s",
                merge.describe(remove.origin), _show(remove.value),
                type(remove.value) == "string" and _suggest(remove.value, components.items.values) or ""))
        end
    end

    for _, check in ipairs(ctx.deferred) do
        local limit = _get(final, check.ref)
        if math.type(limit) == "integer" and check.value >= limit then
            table.insert(ctx.errors, format("%s: %s: must be less than %s (%d), got %d", merge.where(state, check.path),
                check.path, check.ref, limit, check.value))
        end
    end

    if #ctx.errors == 0 then
        _apply_implies(schema, state, final)
        for _, source in ipairs(schema.sources) do
            if _is_on(final, source.path) then
                for _, ref in ipairs(source.requires) do
                    if not _is_on(final, ref) then
                        local path = source.component and "components" or source.path
                        local what = source.component and ("component " .. source.component) or "this option"
                        local need = ref:match("^components%.(.+)$")
                        table.insert(ctx.errors, format("%s: %s: %s requires %s; %s", merge.where(state, path), path,
                            what, ref, need and ("add " .. need .. " to components") or ("set " .. ref .. " to true")))
                    end
                end
            end
        end
    end

    if #ctx.errors > 0 then
        raise(table.concat(ctx.errors, "\n"))
    end
    return final
end
