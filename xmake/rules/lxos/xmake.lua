-- Generates lxos_config.h and lxos_gen.c for a target from its layers:
-- the board chain chosen with --board, the app layer named by
-- set_values("lxos.app", "<app>/lxos.yaml"), and the --lxos-overlay and
-- --lxos-set overlays. A target without a board, such as a port test, may
-- name its arch layer with set_values("lxos.arch", "arm/cortex-m/cortex-m4f"). The files go to the target's autogen directory, which
-- is per platform, architecture and mode, and is a public include directory.
rule("lxos.config")
    on_load(function (target)
        target:add("includedirs", path.join(target:autogendir(), "lxos"), {public = true})
    end)
    on_config(function (target)
        import("lxos.config.pipeline")
        local result = pipeline.load(pipeline.options(target))
        pipeline.generate(result, path.join(target:autogendir(), "lxos"))
    end)
