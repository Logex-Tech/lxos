import("core.base.option")
import("core.project.config")
import("core.project.project")
import("lxos.config.pipeline")

function _target()
    local name = option.get("target")
    if name then
        local target = project.target(name)
        if not target then
            raise("unknown target %s", name)
        end
        return target
    end
    local found = {}
    for _, target in pairs(project.targets()) do
        if target:values("lxos.app") and not pipeline.is_test(target) then
            table.insert(found, target)
        end
    end
    table.sort(found, function (a, b) return a:name() < b:name() end)
    if #found ~= 1 then
        local names = {}
        for _, target in ipairs(found) do
            table.insert(names, target:name())
        end
        raise("pick a target with -t: %s", #names > 0 and table.concat(names, ", ") or
            "no app target sets lxos.app (test targets need -t and ignore --lxos-set and --lxos-overlay)")
    end
    return found[1]
end

function main()
    if option.get("action") ~= "show" then
        raise("usage: xmake lxos show [key.path]")
    end
    config.load()
    local result = pipeline.load(pipeline.options(_target()))
    for _, line in ipairs(pipeline.show(result, option.get("key"))) do
        print(line)
    end
end
