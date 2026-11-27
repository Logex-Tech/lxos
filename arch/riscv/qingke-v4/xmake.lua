-- Tests of the QingKe V4 port with the real kernel (see test/port_test.c).
--
-- test_port_qingke_v4{f,c} run on QEMU virt in xmake test. They need
-- riscv64-unknown-elf-gcc with picolibc and qemu-system-riscv32; xmake f
-- turns them off when either is missing.
--
-- board_qingke_* are images for real boards, built in xmake test (build
-- only) with -Werror; README.md says how to flash and run them:
--   ch32v30x         WCH GCC, HPE, PFIC threshold lock (CH32V303/305/307)
--   ch32v30x_global  standard GCC, no HPE, global lock  (CH32V303/305/307)
--   ch32x035         WCH GCC, HPE, PFIC threshold lock (CH32X035, V4C)
option("qingke_qemu")
	set_description("Run the QingKe V4 port tests on QEMU (needs riscv64-unknown-elf-gcc, picolibc and qemu-system-riscv32)")
	on_check(function (option)
		import("lib.detect.find_program")
		if find_program("riscv64-unknown-elf-gcc") and find_program("qemu-system-riscv32") then
			option:enable(true)
		end
	end)
option_end()

option("qingke_wch")
	set_description("Build the QingKe V4 board images with WCH GCC (riscv32-wch-elf-gcc)")
	on_check(function (option)
		import("lib.detect.find_program")
		if find_program("riscv32-wch-elf-gcc") then
			option:enable(true)
		end
	end)
option_end()

local GNU = {prefix = "riscv64-unknown-elf-", specs = "--specs=picolibc.specs"}
local WCH = {prefix = "riscv32-wch-elf-", specs = "--specs=nano.specs"}

local images = {
	{name = "test_port_qingke_v4f", option = "qingke_qemu", cc = GNU, arch = "qingke-v4f", app = "virt",
	 march = {"-march=rv32imafc_zicsr", "-mabi=ilp32f"}, defines = {"LX_PORT_QEMU_VIRT"}, qemu = true},
	{name = "test_port_qingke_v4c", option = "qingke_qemu", cc = GNU, arch = "qingke-v4c", app = "virt",
	 march = {"-march=rv32imac_zicsr", "-mabi=ilp32"}, defines = {"LX_PORT_QEMU_VIRT"}, qemu = true},
	{name = "board_qingke_ch32v30x", option = "qingke_wch", cc = WCH, arch = "qingke-v4f", app = "ch32v30x",
	 march = {"-march=rv32imafc_xw", "-mabi=ilp32f"}, defines = {"TEST_UART_USART1_PA9"}},
	{name = "board_qingke_ch32v30x_global", option = "qingke_qemu", cc = GNU, arch = "qingke-v4f", app = "ch32v30x-global",
	 march = {"-march=rv32imafc_zicsr", "-mabi=ilp32f"}, defines = {"TEST_UART_USART1_PA9"}},
	{name = "board_qingke_ch32x035", option = "qingke_wch", cc = WCH, arch = "qingke-v4c", app = "ch32x035",
	 march = {"-march=rv32imac_xw", "-mabi=ilp32"}},
}

for _, image in ipairs(images) do
if has_config(image.option) then
	target(image.name)
		set_kind("binary")
		set_group("tests")
		set_default(false)
		set_plat("cross")
		set_arch("riscv")
		set_toolchains("cross", {cross = image.cc.prefix})
		set_toolset("ld", image.cc.prefix .. "gcc") -- C only
		set_extension(".elf")
		set_optimize("faster")
		set_symbols("debug")
		add_rules("lxos.config")
		set_values("lxos.arch", "riscv/qingke-v4/" .. image.arch)
		set_values("lxos.app", path.join(os.scriptdir(), "test", image.app .. ".yaml"))
		set_values("lxos.link", true)
		add_includedirs("$(projectdir)/kernel/include", os.scriptdir())
		add_defines(image.defines or {})
		add_files("lx_port.c", "lx_startup.S", "lx_switch.S", "test/port_test.c", "test/regcheck.S",
			"$(projectdir)/kernel/src/*.c")
		if image.qemu then
			add_files("test/virt_vectors.S")
		end
		add_cflags(image.march, "-ffreestanding", "-ffunction-sections", "-fdata-sections", image.cc.specs, {force = true})
		add_asflags(image.march, image.cc.specs, {force = true})
		add_ldflags(image.march, image.cc.specs, "-nostartfiles", "-Wl,--gc-sections", {force = true})
		after_build(function (target)
			-- .hex and .bin next to the .elf for flashing tools.
			local elf = target:targetfile()
			local objcopy = image.cc.prefix .. "objcopy"
			os.vrunv(objcopy, {"-O", "ihex", elf, path.join(path.directory(elf), path.basename(elf) .. ".hex")})
			os.vrunv(objcopy, {"-O", "binary", elf, path.join(path.directory(elf), path.basename(elf) .. ".bin")})
		end)
		if image.qemu then
			add_tests("qemu")
			on_test(function (target, opt)
				local ok = os.execv("qemu-system-riscv32", {"-M", "virt", "-bios", "none", "-nographic",
					"-monitor", "none", "-serial", "stdio", "-kernel", target:targetfile()},
					{try = true, timeout = 60000})
				return ok == 0
			end)
		else
			add_tests("build", {build_should_pass = true})
		end
end
end
