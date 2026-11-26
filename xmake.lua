set_project("lxos")
set_xmakever("3.1.2")
add_addons("yaml 1.0.0")

set_languages("c11")
set_warnings("allextra", "error")

if is_plat("linux") then
	includes("arch/host")
end

-- Kernel API headers. Until the generator exists they build against the
-- hand-written lxos_config.h in kernel/stub/; on the host the port is arch/host.
target("lxos_api")
	set_kind("phony")
	add_includedirs("kernel/include", "kernel/stub", {public = true})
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
