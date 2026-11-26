-- Reads one configuration or schema file with the yaml addon.
--
-- The addon keeps the last value of a duplicated key without an error and
-- gives no line numbers in its result, so this module scans the text itself
-- for duplicated keys before decoding it.

import("@addon.yaml.yaml")

-- Returns the text without a trailing comment. A "#" starts a comment at the
-- start of the text or after a space, outside quotes.
function _strip_comment(text)
    local quote
    for i = 1, #text do
        local c = text:sub(i, i)
        if quote then
            if c == quote then
                quote = nil
            end
        elseif c == '"' or c == "'" then
            quote = c
        elseif c == "#" and (i == 1 or text:sub(i - 1, i - 1):match("%s")) then
            return text:sub(1, i - 1)
        end
    end
    return text
end

-- Returns the key of a "key: value" or "key:" line and the text after the
-- colon, or nil when the text is not a mapping entry.
function _split_key(text)
    local key, rest = text:match('^"([^"]*)"%s*:(.*)$')
    if not key then
        key, rest = text:match("^'([^']*)'%s*:(.*)$")
    end
    if not key then
        key, rest = text:match("^([^%s\"'{%[#&*!|>%-][^:]-)%s*:(.*)$")
        if not key then
            -- A plain key may start with "-" when no space follows it.
            key, rest = text:match("^(%-[^%s:][^:]-)%s*:(.*)$")
        end
    end
    if key and (rest == "" or rest:match("^%s")) then
        return key, rest
    end
end

-- Checks the top level of every one-line flow mapping in text.
function _check_flow_mappings(text, lineno, report)
    local start = text:find("{", 1, true)
    while start do
        local depth, quote, entry_start, keys = 0, nil, start + 1, {}
        local stop
        for i = start, #text do
            local c = text:sub(i, i)
            if quote then
                if c == quote then
                    quote = nil
                end
            elseif c == '"' or c == "'" then
                quote = c
            elseif c == "{" or c == "[" then
                depth = depth + 1
            elseif c == "}" or c == "]" or (c == "," and depth == 1) then
                if depth == 1 then
                    local key = _split_key(text:sub(entry_start, i - 1):match("^%s*(.-)%s*$") .. " ")
                    if key then
                        if keys[key] then
                            report(lineno, key, lineno)
                        end
                        keys[key] = true
                    end
                    entry_start = i + 1
                end
                if c ~= "," then
                    depth = depth - 1
                    if depth == 0 then
                        stop = i
                        break
                    end
                end
            end
        end
        if not stop then
            return
        end
        start = text:find("{", stop + 1, true)
    end
end

-- Returns the net number of open flow brackets in text, ignoring quotes.
function _flow_depth(text)
    local depth, quote = 0, nil
    for i = 1, #text do
        local c = text:sub(i, i)
        if quote then
            if c == quote then
                quote = nil
            end
        elseif c == '"' or c == "'" then
            quote = c
        elseif c == "{" or c == "[" then
            depth = depth + 1
        elseif c == "}" or c == "]" then
            depth = depth - 1
        end
    end
    return depth
end

-- Returns a list of "line N: duplicate key ..." messages for the block
-- mappings and one-line flow mappings in text.
function duplicate_keys(text)
    local messages = {}
    local function report(lineno, key, first)
        table.insert(messages, format("line %d: duplicate key \"%s\" (first set on line %d)", lineno, key, first))
    end

    -- Each open block mapping: the column of its keys and the line of each key.
    local stack = {}
    local scalar_parent -- column of the key that opened a block scalar
    local flow_depth = 0
    local lineno = 0
    for line in (text .. "\n"):gmatch("([^\n]*)\n") do
        lineno = lineno + 1
        line = line:gsub("\r$", "")
        local indent = #line:match("^ *")
        local blank = line:match("^%s*$") ~= nil
        if scalar_parent and (blank or indent > scalar_parent) then
            goto continue
        end
        scalar_parent = nil
        if flow_depth > 0 then
            flow_depth = flow_depth + _flow_depth(_strip_comment(line))
            goto continue
        end
        do
            local body = _strip_comment(line:sub(indent + 1)):gsub("%s+$", "")
            if body == "" or body == "---" or body == "..." or body:match("^%%") then
                goto continue
            end
            local column = indent
            -- Every "- " starts a new sequence item; its content starts a new mapping.
            local item = false
            while body:match("^%-%s") or body == "-" do
                while #stack > 0 and stack[#stack].column > column do
                    table.remove(stack)
                end
                local spaces = #body:match("^%-(%s*)")
                column = column + 1 + spaces
                body = body:sub(2 + spaces)
                item = true
            end
            local key, rest = _split_key(body)
            if key then
                while #stack > 0 and stack[#stack].column > column do
                    table.remove(stack)
                end
                local top = stack[#stack]
                if item or not top or top.column ~= column then
                    top = {column = column, keys = {}}
                    table.insert(stack, top)
                end
                if top.keys[key] then
                    report(lineno, key, top.keys[key])
                else
                    top.keys[key] = lineno
                end
                rest = rest:match("^%s*(.-)$")
                if rest:match("^[|>]") then
                    scalar_parent = column
                end
            else
                rest = body
            end
            _check_flow_mappings(rest, lineno, report)
            flow_depth = math.max(_flow_depth(rest), 0)
        end
        ::continue::
    end
    return messages
end

-- Loads a YAML file that holds one mapping. Raises an error that starts with
-- the file name (as given in displayname) and the line when the file cannot be
-- read, is not valid YAML, or holds a duplicated key.
function load(filepath, displayname)
    displayname = displayname or filepath
    local text = io.readfile(filepath)
    if not text then
        raise("%s: cannot read the file", displayname)
    end
    local dups = duplicate_keys(text)
    if #dups > 0 then
        raise("%s: %s", displayname, table.concat(dups, "\n" .. displayname .. ": "))
    end
    local doc
    try
    {
        function ()
            doc = yaml.decode(text)
        end,
        catch
        {
            function (errors)
                local message = tostring(errors):match("yaml: (line %d+: [^\n]*)") or tostring(errors)
                raise("%s: %s", displayname, message)
            end
        }
    }
    if doc == nil or yaml.is_null(doc) then
        return {}
    end
    if type(doc) ~= "table" or (#doc > 0) then
        raise("%s: the file must hold a mapping of keys at the top level", displayname)
    end
    return doc
end

-- Decodes the YAML text of one --lxos-set value, such as "1000" or "[a, b]".
function decode_value(text)
    return yaml.decode("value: " .. text).value
end

function null()
    return yaml.null()
end

function is_null(value)
    return yaml.is_null(value)
end

function is_marked_as_array(value)
    return yaml.is_marked_as_array(value)
end

function mark_as_array(value)
    return yaml.mark_as_array(value)
end

-- Returns value as YAML text with sorted keys, for xmake lxos show.
function encode(value)
    return yaml.encode(value, {sortkeys = true})
end
