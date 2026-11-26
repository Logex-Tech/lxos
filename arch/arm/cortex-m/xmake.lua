-- QEMU tests of the Cortex-M port with the real kernel, run by xmake test.
-- Each builds kernel/src with the port for one core (see test/port_test.c).
-- They need arm-none-eabi-gcc and qemu-system-arm; xmake f turns
-- them off when either is missing, so xmake test still passes without them.
option("cortex_m_qemu")
	-- No default: xmake then always runs on_check, which starts disabled.
	set_description("Run the Cortex-M port tests on QEMU (needs arm-none-eabi-gcc and qemu-system-arm)")
	on_check(function (option)
		import("lib.detect.find_program")
		if find_program("arm-none-eabi-gcc") and find_program("qemu-system-arm") then
			option:enable(true)
		end
	end)
option_end()

-- Each test builds against lxos_config.h and lxos_gen.c generated from its
-- arch layer and the app layer of its QEMU machine (test/<machine>.yaml: the
-- SysTick clock, kernel options and the test threads).
local cores = {
	{name = "m0", machine = "microbit", ld = "microbit", arch = "cortex-m0plus",
	 flags = {"-mcpu=cortex-m0"}},
	{name = "m3", machine = "mps2-an385", ld = "mps2", arch = "cortex-m3",
	 flags = {"-mcpu=cortex-m3"}},
	{name = "m4f", machine = "mps2-an386", ld = "mps2", arch = "cortex-m4f",
	 flags = {"-mcpu=cortex-m4", "-mfloat-abi=hard", "-mfpu=fpv4-sp-d16"}},
	{name = "m7", machine = "mps2-an500", ld = "mps2", arch = "cortex-m7",
	 flags = {"-mcpu=cortex-m7", "-mfloat-abi=hard", "-mfpu=fpv5-d16"}},
}

if has_config("cortex_m_qemu") then
for _, core in ipairs(cores) do
	target("test_port_cortex_" .. core.name)
		set_kind("binary")
		set_group("tests")
		set_default(false)
		set_plat("cross")
		set_arch("arm")
		set_toolchains("gnu-rm", {cross = "arm-none-eabi-"})
		set_toolset("ld", "arm-none-eabi-gcc") -- C only; the default g++ pulls in libstdc++
		set_extension(".elf")
		set_optimize("faster")
		set_symbols("debug")
		add_rules("lxos.config")
		set_values("lxos.arch", "arm/cortex-m/" .. core.arch)
		set_values("lxos.app", path.join(os.scriptdir(), "test", core.ld .. ".yaml"))
		add_includedirs("$(projectdir)/kernel/include", os.scriptdir())
		add_files("lx_port.c", "lx_startup.c", "test/port_test.c", "test/regcheck.S",
			"$(projectdir)/kernel/src/*.c")
		add_cflags("-mthumb", "-ffreestanding", core.flags, {force = true})
		add_asflags("-mthumb", core.flags, {force = true})
		add_ldflags("-mthumb", core.flags, "-nostartfiles", "-Wl,--gc-sections",
			"-L" .. os.scriptdir(), "-T" .. path.join(os.scriptdir(), "test", core.ld .. ".ld"), {force = true})
		add_tests("qemu")
		on_test(function (target, opt)
			local ok = os.execv("qemu-system-arm", {"-M", core.machine, "-nographic", "-monitor", "none",
				"-serial", "none", "-semihosting-config", "enable=on,target=native",
				"-kernel", target:targetfile()}, {try = true, timeout = 60000})
			return ok == 0
		end)
end
end
