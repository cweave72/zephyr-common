cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(ad9361_noos_tests)

include($ENV{WORKSPACE_BASE}/common/scripts/cmake/build_proto.cmake)
nanopb_build_sources(app $ENV{WORKSPACE_BASE}/proto)

FILE(GLOB app_sources src/*.c)
target_sources(app PRIVATE ${app_sources})
target_link_libraries(app INTERFACE app_proto)

# The tests use the private headers of the driver.
set(NOOS_DIR $ENV{WORKSPACE_BASE}/common/modules/ad9361_noos)
target_include_directories(app PRIVATE
    ${NOOS_DIR}/src ${NOOS_DIR}/no-OS/ad9361 ${NOOS_DIR}/no-OS/include)
target_compile_definitions(app PRIVATE AXI_ADC_NOT_PRESENT)

# The test replaces the ad9361_periph functions with a model of the RFIC.
zephyr_ld_options(
    -Wl,--wrap=ad9361_periph_init
    -Wl,--wrap=ad9361_periph_getOverRange
    -Wl,--wrap=ad9361_periph_regRead
    -Wl,--wrap=ad9361_periph_regWrite
    -Wl,--wrap=ad9361_periph_resetPeakDetectors
    -Wl,--wrap=ad9361_periph_setChipRun
    -Wl,--wrap=ad9361_periph_setMmcmReset
    -Wl,--wrap=ad9361_periph_isLocked
    -Wl,--wrap=ad9361_periph_setTrxExtCtrl
    -Wl,--wrap=ad9361_periph_setRxOn
    -Wl,--wrap=ad9361_periph_setTxOn
    -Wl,--wrap=no_os_malloc
    -Wl,--wrap=no_os_calloc
    -Wl,--wrap=no_os_free)
