task("lxos")
    set_category("plugin")
    on_run("main")
    set_menu {
        usage = "xmake lxos [-t target] show [key.path]",
        description = "Show the merged lxos configuration and where each value comes from.",
        options = {
            {'t', "target", "kv", nil, "The target with the lxos.config rule (default: the only one)."},
            {nil, "action", "v", nil, "The action: show."},
            {nil, "key", "v", nil, "The key path, such as kernel.tick_hz or threads.blinky.priority."},
        }
    }
