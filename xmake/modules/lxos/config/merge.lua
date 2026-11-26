-- Merges configuration layers and records where every value comes from.
--
-- Rules (docs/config.md):
--   - Mappings merge key by key; a scalar or a list replaces the earlier value.
--   - "key: null" (or "key: ~") deletes the key and everything below it.
--   - A list whose items are all mappings with a "name" merges item by item
--     by name; new names are appended in order.
--   - Reserved keys: "$delete: [k, ...]" in a mapping deletes keys; a mapping
--     of "$remove", "$prepend" and "$append" in place of a list edits the
--     earlier list, in that order. "$remove" matches items by value, or named
--     items by name.
--
-- Every value records its origin {file, layer} under its key path, such as
-- "kernel.tick_hz" or "threads[blinky].priority".

import("lxos.config.loader")

local LIST_OPS = {["$append"] = true, ["$prepend"] = true, ["$remove"] = true}

function is_list(value)
    if type(value) ~= "table" then
        return false
    end
    if loader.is_marked_as_array(value) then
        return true
    end
    local n = #value
    if n == 0 then
        return false
    end
    local count = 0
    for _ in pairs(value) do
        count = count + 1
    end
    return count == n
end

-- An empty table is both an empty mapping and an empty list.
function is_empty(value)
    return type(value) == "table" and table.empty(value)
end

function is_map(value)
    return type(value) == "table" and not is_list(value)
end

-- True when every item of list is a mapping with a string name.
function is_named_list(list)
    if #list == 0 then
        return false
    end
    for _, item in ipairs(list) do
        if not is_map(item) or type(item.name) ~= "string" then
            return false
        end
    end
    return true
end

function join(path, key)
    if path == "" then
        return key
    end
    return path .. "." .. key
end

function join_item(path, name)
    return path .. "[" .. name .. "]"
end

-- Returns the path one level up, or nil at the top.
function parent(path)
    local up = path:match("^(.*)%[[^%]]*%]$") or path:match("^(.*)%.[^%.%[]*$")
    if up then
        return up
    end
    if path ~= "" then
        return ""
    end
end

function sorted_keys(map)
    local keys = {}
    for key in pairs(map) do
        table.insert(keys, key)
    end
    table.sort(keys, function (a, b) return tostring(a) < tostring(b) end)
    return keys
end

function describe(origin)
    if origin.implied_by then
        return "implied by " .. origin.implied_by
    end
    return format("%s (%s layer)", origin.file, origin.layer)
end

-- Returns where the value at path came from: its own origin or the origin of
-- the nearest key above it that a layer set, else "schema default".
function where(state, path)
    local p = path
    while p do
        local origin = state.origins[p]
        if origin and p ~= "" then
            return describe(origin)
        end
        p = parent(p)
    end
    return "schema default"
end

function _fail(origin, path, message, ...)
    raise("%s: %s: %s", describe(origin), path == "" and "(top level)" or path, format(message, ...))
end

function _clear_origins(state, path)
    local dot, bracket = path .. ".", path .. "["
    for p in pairs(state.origins) do
        if p == path or p:sub(1, #dot) == dot or p:sub(1, #bracket) == bracket then
            state.origins[p] = nil
        end
    end
end

function _as_list(value, origin, path, key)
    if value == nil or is_empty(value) then
        return {}
    end
    if not is_list(value) then
        _fail(origin, path, "%s takes a list, such as %s: [a, b]", key, key)
    end
    return value
end

-- Merges item into list by its name, or appends it (prepends when front).
function _merge_named_item(state, list, item, path, origin, front)
    if not is_map(item) or type(item.name) ~= "string" then
        _fail(origin, path, "items added to a list of named mappings need a name")
    end
    local p = join_item(path, item.name)
    for i, old in ipairs(list) do
        if type(old) == "table" and old.name == item.name then
            list[i] = _merge(state, old, item, p, origin)
            return
        end
    end
    local value = _merge(state, nil, item, p, origin)
    if front then
        table.insert(list, front, value)
    else
        table.insert(list, value)
    end
end

function _check_unique_names(list, origin, path)
    local seen = {}
    for _, item in ipairs(list) do
        if seen[item.name] then
            _fail(origin, path, "two items are named \"%s\"", item.name)
        end
        seen[item.name] = true
    end
end

function _merge_list(state, old, new, path, origin)
    local named = is_named_list(new)
    if named and (old == nil or is_empty(old) or (is_list(old) and is_named_list(old))) then
        _check_unique_names(new, origin, path)
        local result = old or {}
        for _, item in ipairs(new) do
            _merge_named_item(state, result, item, path, origin)
        end
        state.origins[path] = origin
        return loader.mark_as_array(result)
    end
    _clear_origins(state, path)
    local result = {}
    for i, item in ipairs(new) do
        result[i] = _merge(state, nil, item, format("%s[%d]", path, i), origin)
    end
    state.origins[path] = origin
    return loader.mark_as_array(result)
end

function _merge_list_ops(state, old, new, path, origin)
    for key in pairs(new) do
        if not LIST_OPS[key] then
            _fail(origin, path, "%s cannot be mixed with other keys; $append, $prepend and $remove edit a list",
                tostring(key))
        end
    end
    local result
    if old == nil or is_empty(old) then
        result = {}
    elseif is_list(old) then
        result = old
    else
        _fail(origin, path, "$append, $prepend and $remove edit a list, but the earlier value is a mapping")
    end

    for _, value in ipairs(_as_list(new["$remove"], origin, path, "$remove")) do
        for i = #result, 1, -1 do
            local item = result[i]
            if item == value or (type(item) == "table" and item.name ~= nil and item.name == value) then
                table.remove(result, i)
                if type(item) == "table" then
                    _clear_origins(state, join_item(path, value))
                end
            end
        end
        table.insert(state.removes, {path = path, value = value, origin = origin})
    end

    for _, op in ipairs({"$prepend", "$append"}) do
        local items = _as_list(new[op], origin, path, op)
        local named = (#result == 0 or is_named_list(result)) and is_named_list(items)
        if named then
            _check_unique_names(items, origin, path)
        end
        for i, item in ipairs(items) do
            local front = op == "$prepend" and i or nil
            if named then
                _merge_named_item(state, result, item, path, origin, front)
            else
                local value = _merge(state, nil, item, format("%s[%d]", path, #result + 1), origin)
                table.insert(result, front or #result + 1, value)
            end
        end
    end
    state.origins[path] = origin
    return loader.mark_as_array(result)
end

-- Returns old merged with new; nil means the key is deleted.
function _merge(state, old, new, path, origin)
    if loader.is_null(new) then
        _clear_origins(state, path)
        return nil
    end
    if type(new) ~= "table" then
        _clear_origins(state, path)
        state.origins[path] = origin
        return new
    end
    if new["$append"] ~= nil or new["$prepend"] ~= nil or new["$remove"] ~= nil then
        return _merge_list_ops(state, old, new, path, origin)
    end
    if is_list(new) then
        return _merge_list(state, old, new, path, origin)
    end
    if is_empty(new) and is_list(old) then
        -- "key: []" empties a list.
        _clear_origins(state, path)
        state.origins[path] = origin
        return loader.mark_as_array({})
    end

    local result
    if is_map(old) then
        result = old
    else
        _clear_origins(state, path)
        result = {}
    end
    state.origins[path] = origin
    local deletes = new["$delete"]
    if deletes ~= nil then
        for _, key in ipairs(_as_list(deletes, origin, path, "$delete")) do
            if type(key) ~= "string" then
                _fail(origin, path, "$delete takes key names, got %s", tostring(key))
            end
            local p = join(path, key)
            result[key] = nil
            _clear_origins(state, p)
            table.insert(state.deletes, {path = p, origin = origin})
        end
    end
    for _, key in ipairs(sorted_keys(new)) do
        if type(key) ~= "string" then
            _fail(origin, path, "key %s must be a string; quote it", tostring(key))
        end
        if key ~= "$delete" then
            if key:sub(1, 1) == "$" then
                _fail(origin, join(path, key), "unknown reserved key; use $delete, $append, $prepend or $remove")
            end
            result[key] = _merge(state, result[key], new[key], join(path, key), origin)
        end
    end
    return result
end

-- Returns an empty merge state.
function new()
    return {config = {}, origins = {}, deletes = {}, removes = {}}
end

-- Merges one layer document into state. origin is {file = ..., layer = ...}.
function apply(state, doc, origin)
    state.config = _merge(state, state.config, doc, "", origin) or {}
    state.origins[""] = nil
end
