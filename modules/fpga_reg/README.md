# fpga_reg

Zephyr library for 32-bit register access to a physical register space, for
example the PL peripherals of a Zynq. Port of the Linux library
`common-linux/fpga_reg`. The API is the same. The Zephyr port maps the
register space with `device_map()` instead of `mmap()` of `/dev/mem`.

## Library

Header: `include/fpga_reg.h`. Kconfig: `CONFIG_FPGA_REG=y`.

| Function or macro         | Description                                                    |
| ------------------------- | -------------------------------------------------------------- |
| `fpga_reg_init()`         | Map a physical register space                                  |
| `fpga_reg_init_dev()`     | Same as `fpga_reg_init()`. `dev` must be NULL or `"/dev/mem"`  |
| `fpga_reg_deinit()`       | Remove the mapping                                             |
| `fpga_reg_read32()`       | Read one register (macro)                                      |
| `fpga_reg_write32()`      | Write one register (macro)                                     |
| `fpga_reg_readArray32()`  | Read consecutive registers, or one register (keyhole)          |
| `fpga_reg_writeArray32()` | Write consecutive registers, or one register (keyhole)         |
| `fpga_reg_readbit()`      | Read the state (0 or 1) of the bit that a mask selects         |
| `fpga_reg_writebit()`     | Maskselect write (WbReg32): mask in bits 31..1, state in bit 0 |
| `fpga_reg_lock()`         | Lock the object (macro, `k_mutex`, thread context only)        |
| `fpga_reg_unlock()`       | Unlock the object (macro)                                      |

Offsets are relative to the base address and must be 32-bit aligned.
The functions return `-EINVAL` if an access is not aligned, goes past the
register space, or uses an object that is not mapped.

`fpga_reg_readbit()` returns a `uint8_t`: 1 if the selected bit is 1. With a
mask of more than one bit, it returns 1 if one or more of the bits is 1. An
access error returns 0 and writes an error log message.

`fpga_reg_writebit()` is a maskselect write for the WbReg32 registers CTRL,
ICREG, and CCREG (`common-vhdl/WbReg32`). The function writes one word:
`mask | state`. Bits 31..1 select the register bits to change. Bit 0 is the
new state of the selected bits. The hardware does not change the other
bits. The function does not read the register. The write is one bus access,
so it is atomic with Linux on CPU0 and with other Zephyr threads. A mask of
0, or a mask with bit 0 set, returns `-EINVAL`.

A WbReg32 maskselect register returns its bits in bits 31..1 of a read. Use
the same mask with `fpga_reg_readbit()` and `fpga_reg_writebit()`:

```
fpga_reg_writebit(&regs, CTRL, BIT(3), 1);    /* write 0x00000009 */
state = fpga_reg_readbit(&regs, CTRL, BIT(3)); /* 1 */
```

## Lock

Each `fpga_reg_t` has a `k_mutex`. The access functions do not use it. The
caller holds it across a sequence of accesses.

- A single access (`fpga_reg_read32()`, `fpga_reg_write32()`,
  `fpga_reg_readbit()`, `fpga_reg_writebit()`) is one bus access. It needs no
  lock and is safe in an ISR.
- Hold the lock across a sequence that other threads must not interrupt, for
  example an index write and a data read, or a FIFO burst with
  `fpga_reg_readArray32()`.
- Use the lock in thread context only. Do not use it in an ISR. An ISR and a
  thread that use the same registers need a different method, for example
  `irq_lock()` in the thread.
- The lock counts. The same thread can lock again. Each lock needs an unlock.
- `fpga_reg_init()` initializes the lock, also when it returns an error. Do
  not call `fpga_reg_init()` again while a thread holds the lock.

```
fpga_reg_lock(&regs);
fpga_reg_write32(&regs, INDEX, 5);
fpga_reg_read32(&regs, DATA, &val);
fpga_reg_unlock(&regs);
```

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

| Item                  | Linux                                       | Zephyr                                                           |
| --------------------- | ------------------------------------------- | ---------------------------------------------------------------- |
| Mapping               | `open()` and `mmap()` of `/dev/mem`         | `device_map()`, device memory (`K_MEM_CACHE_NONE`)               |
| Virtual address       | Any address from the kernel                 | Equal to the physical address with `CONFIG_KERNEL_DIRECT_MAP`    |
| `fpga_reg_t` fields   | `fd`, `page_base`, `reg_offset`, `map_size` | `map_base`, `mapped`, `lock`                                     |
| `fpga_reg_init_dev()` | Any device or file                          | NULL or `"/dev/mem"` only. Other values return `-ENOTSUP`        |
| Register access       | Volatile pointer                            | `sys_read32()`, `sys_write32()`                                  |
| Size check            | None                                        | `size` more than `CONFIG_FPGA_REG_MAX_SIZE` returns `-EINVAL`    |
| Logging               | `logprint`                                  | Zephyr logging, module `fpga_reg`                                |
| Bit functions         | None                                        | `fpga_reg_readbit()`, `fpga_reg_writebit()` (WbReg32 maskselect) |
| Lock                  | None                                        | `fpga_reg_lock()`, `fpga_reg_unlock()` (caller-held `k_mutex`)   |
| Command line tool     | `fpga_reg`                                  | None                                                             |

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
