# ad9361_noos

Zephyr port of the Analog Devices no-OS driver for the AD9361, AD9363, and
AD9364. The driver uses the `ad9361_periph` module for SPI and chip reset. The
port does not change the ADI files.

```
application -> ad9361_noos.h -> ADI driver -> port -> ad9361_periph -> HDL -> RFIC
```

## Files

| Path                    | Content                                                        |
| ----------------------- | -------------------------------------------------------------- |
| `include/ad9361_noos.h` | Header for applications                                        |
| `src/noos_start.c`      | `ad9361_noos_start()`                                          |
| `src/ad9361_noos.c`     | Default parameters                                             |
| `src/noos_port.c`       | SPI, GPIO, and delay functions of no-OS                        |
| `src/noos_conv.c`       | Replacement for `ad9361_conv.c`, which needs the ADI AXI cores |
| `include/app_config.h`  | Connects the options of the driver to Kconfig                  |
| `no-OS/`                | Unchanged ADI files. See `no-OS/README.md`                     |

Include `ad9361_noos.h`, not `ad9361_api.h`. The ADI headers and Zephyr both
define `struct device` and `printk`. `ad9361_noos.h` removes the conflicts.

## Requirements

- An enabled devicetree node with the compatible `cweave72,ad9361-noos`. It
  gives the board wiring. See `boards/adi/pluto_cpu1/README.md`, sections 3.2
  to 3.4.
- The `Wb_AD9361_v010` HDL with the maskselect `CONTROL` register.

## Kconfig

| Option                              | Default | Function                                           |
| ----------------------------------- | ------- | -------------------------------------------------- |
| `CONFIG_AD9361_NOOS`                | `n`     | Enables the module. Selects `CONFIG_AD9361_PERIPH` |
| `CONFIG_AD9361_NOOS_DEVICE_AD9361`  | `n`     | The RFIC is an AD9361                              |
| `CONFIG_AD9361_NOOS_DEVICE_AD9363A` | `y`     | The RFIC is an AD9363                              |
| `CONFIG_AD9361_NOOS_DEVICE_AD9364`  | `n`     | The RFIC is an AD9364                              |
| `CONFIG_AD9361_NOOS_VERBOSE`        | `y`     | Prints the errors and warnings of the driver       |
| `CONFIG_AD9361_NOOS_DEBUG`          | `n`     | Prints the debug messages of the driver            |

The device sets the LO range and the bandwidth range:

| Device         | RX LO              | TX LO              | Bandwidth         |
| -------------- | ------------------ | ------------------ | ----------------- |
| AD9361, AD9364 | 70 MHz to 6 GHz    | 46.9 MHz to 6 GHz  | 200 kHz to 56 MHz |
| AD9363         | 325 MHz to 3.8 GHz | 325 MHz to 3.8 GHz | 200 kHz to 20 MHz |

## Use

```c
static const ad9361_noos_cfg_t cfg = {
    .rx_lo_hz       = 2400000000ULL,
    .tx_lo_hz       = 2450000000ULL,
    .bandwidth_hz   = 18000000,
    .sample_rate_hz = 30720000,
    .rx_gain_db     = 30,
    .tx_atten_mdb   = 89750,
    .ref_clk_hz     = 0,
};
struct ad9361_rf_phy *phy;

ret = ad9361_periph_init(&fpga_ad9361);
ret = ad9361_noos_start(&cfg, &phy);
```

| Field                  | Function                                                       |
| ---------------------- | -------------------------------------------------------------- |
| `rx_lo_hz`, `tx_lo_hz` | LO frequencies                                                 |
| `bandwidth_hz`         | RF bandwidth of RX and TX                                      |
| `sample_rate_hz`       | Sample rate of RX and TX. DataClk must agree with the HDL      |
| `rx_gain_db`           | Manual RX gain. The LO frequency sets the range                |
| `tx_atten_mdb`         | TX attenuation, 0 to 89750, step 250. 0 = maximum output power |
| `ref_clk_hz`           | Measured reference clock. 0 = value of the devicetree node     |

`ad9361_noos_start()` does these steps:

1. It resets the RFIC and calls `ad9361_init()`.
2. It checks the ranges of the settings and the lock of the BBPLL, the RX PLL,
   and the TX PLL. `ad9361_init()` does not report a PLL that does not lock.
3. It sets the RX gain and reads it back.
4. It starts the MMCM of the HDL and waits for the lock.
5. It sets the FDD independent mode, with RX on and TX off.
6. It sets the TX attenuation and checks the number of SPI errors.

TX is on for a short time during steps 1 to 5, with the maximum attenuation.

| Return value         | Cause                                                      |
| -------------------- | ---------------------------------------------------------- |
| `0`                  | The RFIC operates with the settings                        |
| `-EINVAL`            | A setting is out of range                                  |
| `-EIO`               | A PLL or the MMCM does not lock, or an SPI transfer failed |
| Other negative value | Error of the driver                                        |

After an error, the RFIC is in reset. To start again after a success, call
`ad9361_remove(phy)` first.

After the start, use the functions of `no-OS/ad9361/ad9361_api.h`, for example
`ad9361_set_rx_lo_freq()`. To turn RX and TX on and off, use
`ad9361_periph_setRxOn()` and `ad9361_periph_setTxOn()`.

For full control of all parameters, call `ad9361_noos_defaultParams()`, change
the values, and call `ad9361_init()`. Then do the checks of steps 2 to 6 in the
application.

## Rules

- **One thread owns the driver.** The driver has no locks.
- **Turn RX on before a change of the RX gain or the RX LO.** While RX is off,
  the RFIC holds a new gain, and a read gives the old gain. An LO change to a
  different gain table (limits: 1.3 GHz and 4 GHz) uses the old gain and can
  give an incorrect gain.
- **Read the SPI error count after a sequence of driver calls.** The driver
  ignores many SPI errors. `ad9361_noos_getSpiErrors()` gives the count.
- **Ignore the first temperature reading.** `ad9361_get_temperature()` gives a
  value that is too high immediately after the start.

## Memory

| Item                                          | Size                                               |
| --------------------------------------------- | -------------------------------------------------- |
| Heap (`CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE`) | Approximately 1.6 KB                               |
| Stack of the calling thread                   | Approximately 0.8 KB, measured with `pluto_ad9361` |

## Test

`tests/ad9361_noos` runs the complete driver on `qemu_cortex_a9` with a model
of the RFIC registers. The model does not simulate the PLLs or the RF signals.
Use `pluto_ad9361` for a test with the RFIC.

```
west twister -p qemu_cortex_a9 -T common/tests/ad9361_noos
```
