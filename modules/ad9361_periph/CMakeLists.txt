if (CONFIG_AD9361_PERIPH)
    set(srcs "src/ad9361_periph.c")

    zephyr_include_directories(include)
    zephyr_library_sources(${srcs})
endif()
