-- Generates lxos_config.h, lxos_gen.c and, when the configuration has
-- memory regions, lxos.ld for a target from its layers: the board chain
-- chosen with --board, the app layer named by
-- set_values("lxos.app", "<app>/lxos.yaml"), and the --lxos-overlay and
-- --lxos-set overlays. A target without a board, such as a port test, may
-- name its arch layer with set_values("lxos.arch", "arm/cortex-m/cortex-m4f").
-- The files go to the target's autogen directory, which is per platform,
-- architecture and mode, and is a public include directory.
--
-- With set_values("lxos.link", true) the target also compiles lxos_gen.c
-- (thread table and vector table) and links with lxos.ld, which INCLUDEs the
-- SECTIONS template from the arch's port directory.
rule("lxos.config")
    on_load(function (target)
        target:add("includedirs", path.join(target:autogendir(), "lxos"), {public = true})
    end)
    on_config(function (target)
        import("lxos.config.pipeline")
        local outdir = path.join(target:autogendir(), "lxos")
        local result = pipeline.load(pipeline.options(target))
        local ldfile = pipeline.generate(result, outdir)
        if target:values("lxos.link") then
            target:add("files", path.join(outdir, "lxos_gen.c"))
            if ldfile then
                local port = path.join(os.projectdir(), result.config.arch.port)
                target:add("ldflags", "-L" .. port, "-T" .. ldfile, {force = true})
            end
        end
    end)
