set_project("lxos")
set_xmakever("3.1.2")
add_addons("yaml 1.0.0")

add_moduledirs("xmake/modules")
add_plugindirs("xmake/plugins")
includes("xmake/rules/lxos")

option("board")
	set_showmenu(true)
	set_description("Board to build for, such as ch32v307-evt (boards/<board>/board.yaml).")
option_end()

option("lxos-overlay")
	set_showmenu(true)
	set_description("Comma-separated YAML overlay files, applied in order after the app layer.")
option_end()

option("lxos-set")
	set_showmenu(true)
	set_description("Comma-separated key.path=value settings applied last, such as kernel.tick_hz=1000.")
option_end()

set_languages("c11")
set_warnings("allextra", "error")

if is_plat("linux") then
	includes("arch/host")
end

-- Kernel API headers and the generated lxos_config.h and lxos_gen.c. On the
-- host the app layer is the unit tests' tests/kernel/lxos.yaml and the port
-- is arch/host. Being in the tests group, it ignores --board, --lxos-overlay
-- and --lxos-set, which apply only to app targets.
target("lxos_api")
	set_kind("phony")
	set_group("tests")
	add_rules("lxos.config")
	set_values("lxos.app", "tests/kernel/lxos.yaml")
	add_includedirs("kernel/include", {public = true})
	if is_plat("linux") then
		add_includedirs("arch/host", {public = true})
	end

-- The portable kernel. The app links it with a port and its lxos_gen.c.
target("lxos_kernel")
	set_kind("static")
	add_deps("lxos_api")
	add_files("kernel/src/*.c")

-- Host unit tests: xmake test
for _, file in ipairs(os.files("tests/kernel/test_*.c")) do
	target(path.basename(file))
		set_kind("binary")
		set_group("tests")
		add_deps("lxos_api")
		if is_plat("linux") then
			add_deps("lxos_port_host")
		end
		add_files(file)
		add_tests("default")
		add_deps("lxos_kernel")
end

includes("arch/arm/cortex-m/xmake.lua")
includes("arch/riscv/qingke-v4/xmake.lua")

-- Configuration system tests: merging, validation messages and generated files.
target("test_config")
	set_kind("phony")
	set_group("tests")
	add_tests("default")
	on_test(function (target, opt)
		import("test", {rootdir = path.join(os.projectdir(), "tests", "config")})
		return test.main()
	end)
