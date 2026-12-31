if (CONFIG_AXIDMASG)
    set(srcs
        "src/AxiDmaSg.c"
        "src/AxiDmaSg_rx.c"
    )

    zephyr_include_directories(include)
    zephyr_library_sources(${srcs})
endif()
