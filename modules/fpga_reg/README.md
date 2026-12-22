# fpga_reg

Zephyr library for 32-bit register access to a physical register space, for
example the PL peripherals of a Zynq. Port of the Linux library
`common-linux/fpga_reg`. The API is the same. The Zephyr port maps the
register space with `device_map()` instead of `mmap()` of `/dev/mem`.

## Library

Header: `include/fpga_reg.h`. Kconfig: `CONFIG_FPGA_REG=y`.

| Function or macro         | Description                                                   |
| ------------------------- | ------------------------------------------------------------- |
| `fpga_reg_init()`         | Map a physical register space                                 |
| `fpga_reg_init_dev()`     | Same as `fpga_reg_init()`. `dev` must be NULL or `"/dev/mem"` |
| `fpga_reg_deinit()`       | Remove the mapping                                            |
| `fpga_reg_read32()`       | Read one register (macro)                                     |
| `fpga_reg_write32()`      | Write one register (macro)                                    |
| `fpga_reg_readArray32()`  | Read consecutive registers, or one register (keyhole)         |
| `fpga_reg_writeArray32()` | Write consecutive registers, or one register (keyhole)        |

Offsets are relative to the base address and must be 32-bit aligned.
The functions return `-EINVAL` if an access is not aligned, goes past the
register space, or uses an object that is not mapped.

Example (Pluto stock bitstream, RX core version register):

```
fpga_reg_t rx;
uint32_t version;

fpga_reg_init(&rx, 0x79020000, 0x1000);
fpga_reg_read32(&rx, 0x0, &version);    /* 0x000a0300 */
fpga_reg_deinit(&rx);
```

## Kconfig

| Option                      | Default     | Description                                            |
| --------------------------- | ----------- | ------------------------------------------------------ |
| `CONFIG_FPGA_REG`           | `n`         | Enable the library. Implies `CONFIG_KERNEL_DIRECT_MAP` |
| `CONFIG_FPGA_REG_MAX_SIZE`  | `0x1000000` | Largest register space of one object (bytes)           |
| `CONFIG_FPGA_REG_LOG_LEVEL` | default     | Log level of the library                               |

## Differences from the Linux library

| Item                  | Linux                                       | Zephyr                                                        |
| --------------------- | ------------------------------------------- | ------------------------------------------------------------- |
| Mapping               | `open()` and `mmap()` of `/dev/mem`         | `device_map()`, device memory (`K_MEM_CACHE_NONE`)            |
| Virtual address       | Any address from the kernel                 | Equal to the physical address with `CONFIG_KERNEL_DIRECT_MAP` |
| `fpga_reg_t` fields   | `fd`, `page_base`, `reg_offset`, `map_size` | `map_base`, `mapped`                                          |
| `fpga_reg_init_dev()` | Any device or file                          | NULL or `"/dev/mem"` only. Other values return `-ENOTSUP`     |
| Register access       | Volatile pointer                            | `sys_read32()`, `sys_write32()`                               |
| Size check            | None                                        | `size` more than `CONFIG_FPGA_REG_MAX_SIZE` returns `-EINVAL` |
| Logging               | `logprint`                                  | Zephyr logging, module `fpga_reg`                             |
| Command line tool     | `fpga_reg`                                  | None                                                          |

A kernel mapping failure calls `k_panic()`. `fpga_reg_init()` checks the
size and the address range first and returns `-EINVAL`. On the Cortex-A9,
each MB of mapping uses one L2 page table (`CONFIG_ARM_MMU_NUM_L2_TABLES`,
default 64).

## Rules

- Do not map two objects onto the same 4 KB page with the direct map.
  `fpga_reg_deinit()` of one object removes the page for both objects.
- An access to an address without an AXI slave, or with the PL not loaded,
  causes an external abort.
- On the Pluto, access only the PL peripherals that Zephyr owns
  (`pluto-yocto-wks` overview, section 10.5). Linux owns the ADI cores of the
  stock bitstream. Read them only.

## Test

Twister test: `common/tests/fpga_reg`. QEMU has no PL, so the test maps free
DDR at `0x10000000` as the register space.

```
cd common/tests/fpga_reg
make BOARD=qemu_cortex_a9 test
```

Hardware test: `applications/pluto_hello_fpga`.
