cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(ad9361_periph_tests)

FILE(GLOB app_sources src/*.c)
target_sources(app PRIVATE ${app_sources})

# The test replaces the register access functions with a model of the HDL.
zephyr_ld_options(
    -Wl,--wrap=fpga_reg_readArray32
    -Wl,--wrap=fpga_reg_writeArray32
    -Wl,--wrap=fpga_reg_writebit)
