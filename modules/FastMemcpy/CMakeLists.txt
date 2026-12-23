if (CONFIG_FASTMEMCPY)
    zephyr_library_sources("src/memcpy_armv7a.S")
endif()
