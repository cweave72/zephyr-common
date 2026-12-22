if (CONFIG_FPGA_REG)
    set(srcs "src/fpga_reg.c")

    zephyr_include_directories(include)
    zephyr_library_sources(${srcs})
endif()
