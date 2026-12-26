cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(ad9361_noos_tests)

FILE(GLOB app_sources src/*.c)
target_sources(app PRIVATE ${app_sources})

# The test replaces the ad9361_periph functions with a model of the RFIC.
zephyr_ld_options(
    -Wl,--wrap=ad9361_periph_regRead
    -Wl,--wrap=ad9361_periph_regWrite
    -Wl,--wrap=ad9361_periph_setChipRun
    -Wl,--wrap=ad9361_periph_setMmcmReset
    -Wl,--wrap=ad9361_periph_isLocked
    -Wl,--wrap=ad9361_periph_setTrxExtCtrl
    -Wl,--wrap=ad9361_periph_setRxOn
    -Wl,--wrap=ad9361_periph_setTxOn
    -Wl,--wrap=no_os_malloc
    -Wl,--wrap=no_os_calloc
    -Wl,--wrap=no_os_free)
