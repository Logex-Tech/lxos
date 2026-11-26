-- Host (Linux) port for kernel unit tests; see lx_port_host.c.
target("lxos_port_host")
	set_kind("static")
	add_deps("lxos_api")
	add_files("lx_port_host.c")

target("test_port_host")
	set_kind("binary")
	set_group("tests")
	add_deps("lxos_port_host")
	add_files("tests/test_port_host.c")
	add_tests("default")
