if (CONFIG_WBIRQCTRL)
    set(srcs "src/WbIrqCtrl.c")

    zephyr_include_directories(include)
    zephyr_library_sources(${srcs})
endif()
