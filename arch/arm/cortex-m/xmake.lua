-- QEMU tests of the Cortex-M port, run by xmake test. They build the port
-- with its own stand-in scheduler (test/port_test.c), so they do not need
-- kernel/src. They need arm-none-eabi-gcc and qemu-system-arm; xmake f turns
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

local cores = {
	{name = "m0", machine = "microbit", ld = "microbit.ld", clock = 16000000,
	 flags = {"-mcpu=cortex-m0"}},
	{name = "m3", machine = "mps2-an385", ld = "mps2.ld", clock = 25000000,
	 flags = {"-mcpu=cortex-m3"}},
	{name = "m4f", machine = "mps2-an386", ld = "mps2.ld", clock = 25000000,
	 flags = {"-mcpu=cortex-m4", "-mfloat-abi=hard", "-mfpu=fpv4-sp-d16"}},
	{name = "m7", machine = "mps2-an500", ld = "mps2.ld", clock = 25000000,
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
		add_includedirs("$(projectdir)/kernel/include", "$(projectdir)/kernel/stub", os.scriptdir())
		add_defines("LXOS_ARCH_SYSTICK_CLOCK_HZ=" .. core.clock)
		add_files("lx_port.c", "lx_startup.c", "test/port_test.c", "test/regcheck.S")
		add_cflags("-mthumb", "-ffreestanding", core.flags, {force = true})
		add_asflags("-mthumb", core.flags, {force = true})
		add_ldflags("-mthumb", core.flags, "-nostartfiles", "-Wl,--gc-sections",
			"-L" .. os.scriptdir(), "-T" .. path.join(os.scriptdir(), "test", core.ld), {force = true})
		add_tests("qemu")
		on_test(function (target, opt)
			local ok = os.execv("qemu-system-arm", {"-M", core.machine, "-nographic", "-monitor", "none",
				"-serial", "none", "-semihosting-config", "enable=on,target=native",
				"-kernel", target:targetfile()}, {try = true, timeout = 60000})
			return ok == 0
		end)
end
end
