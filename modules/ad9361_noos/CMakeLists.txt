if (CONFIG_AD9361_NOOS)
    set(srcs "src/ad9361_noos.c"
             "src/noos_port.c"
             "src/noos_start.c"
             "src/noos_conv.c"
             "no-OS/ad9361/ad9361.c"
             "no-OS/ad9361/ad9361_api.c"
             "no-OS/ad9361/ad9361_util.c"
             "no-OS/ad9361/ad9361_ext_band_ctrl.c"
             "no-OS/util/no_os_util.c"
             "no-OS/util/no_os_alloc.c"
             )

    # The no-OS headers have generic names. A separate library gives the
    # compile options below only to this module.
    zephyr_library_named(ad9361_noos)
    zephyr_library_sources(${srcs})

    zephyr_include_directories(include no-OS/ad9361 no-OS/include)

    # The HDL has no ADI AXI cores. This definition changes the driver
    # structures. Thus the application must use the same definition.
    zephyr_compile_definitions(AXI_ADC_NOT_PRESENT)

    # ad9361.c uses strsep().
    set_source_files_properties(no-OS/ad9361/ad9361.c
        PROPERTIES COMPILE_DEFINITIONS _GNU_SOURCE)
endif()
