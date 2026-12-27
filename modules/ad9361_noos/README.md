# ad9361_noos

Control interface of the AD9361, AD9363, and AD9364. It uses the Analog Devices
no-OS driver. The port does not change the ADI files.

`ad9361_if.h` is the only interface for an application:

```
application      ad9361_rpc
     |                |
     +---- ad9361_if -+        settings, mutex, status
               |
     +---------+---------+
     |                   |
noos_start, noos_port    |     private
ADI no-OS driver         |     private
     |                   |
     +-- ad9361_periph --+     SPI, reset, pins -> HDL -> RFIC
```

`ad9361_if` owns the driver and the peripheral. Do not call the functions of
`ad9361_periph` in an application that uses this module. The headers of the
driver are not in the include path of the application.

## Files

| Path                   | Content                                                        |
| ---------------------- | -------------------------------------------------------------- |
| `include/ad9361_if.h`  | Control interface. The only header for an application          |
| `include/ad9361_rpc.h` | RPC callset `ad9361`, for the table of the RPC server          |
| `src/ad9361_if.c`      | Control interface                                              |
| `src/ad9361_rpc.c`     | RPC handlers. They only translate messages                     |
| `src/noos_start.c`     | Start of the RFIC with a base configuration                    |
| `src/ad9361_noos.c`    | Default parameters and board wiring                            |
| `src/noos_port.c`      | SPI, GPIO, and delay functions of no-OS                        |
| `src/noos_conv.c`      | Replacement for `ad9361_conv.c`, which needs the ADI AXI cores |
| `src/app_config.h`     | Connects the options of the driver to Kconfig                  |
| `src/fir_lte.h`        | FIR coefficients. `scripts/gen_fir_lte.py` makes this file     |
| `no-OS/`               | Unchanged ADI files. See `no-OS/README.md`                     |

## Requirements

- An enabled devicetree node with the compatible `cweave72,ad9361-noos`. It
  gives the board wiring. See `boards/adi/pluto_cpu1/README.md`, sections 3.2
  to 3.4.
- The `Wb_AD9361_v010` HDL with the maskselect `CONTROL` register.

## Kconfig

| Option                              | Default | Function                                                        |
| ----------------------------------- | ------- | --------------------------------------------------------------- |
| `CONFIG_AD9361_NOOS`                | `n`     | Adds `ad9361_if` and the driver. Selects `CONFIG_AD9361_PERIPH` |
| `CONFIG_AD9361_NOOS_DEVICE_AD9361`  | `n`     | The RFIC is an AD9361                                           |
| `CONFIG_AD9361_NOOS_DEVICE_AD9363A` | `y`     | The RFIC is an AD9363                                           |
| `CONFIG_AD9361_NOOS_DEVICE_AD9364`  | `n`     | The RFIC is an AD9364                                           |
| `CONFIG_AD9361_NOOS_VERBOSE`        | `y`     | Prints the errors and warnings of the driver                    |
| `CONFIG_AD9361_NOOS_DEBUG`          | `n`     | Prints the debug messages of the driver                         |
| `CONFIG_AD9361_RPC`                 | `n`     | Adds the RPC callset                                            |

The device sets the LO range and the bandwidth range:

| Device         | RX LO              | TX LO              | Bandwidth         |
| -------------- | ------------------ | ------------------ | ----------------- |
| AD9361, AD9364 | 70 MHz to 6 GHz    | 46.9 MHz to 6 GHz  | 200 kHz to 56 MHz |
| AD9363         | 325 MHz to 3.8 GHz | 325 MHz to 3.8 GHz | 200 kHz to 20 MHz |

## Use

```c
static const ad9361_if_cfg_t cfg = {
    .bandwidth        = AD9361_IF_BW_20M,
    .rx_lo_hz         = 2400000000ULL,
    .tx_lo_hz         = 2450000000ULL,
    .rx_gain_db       = {30, 30},
    .tx_atten_mdb     = {89750, 89750},
    .ctrl_out_pointer = AD9361_IF_CTRL_OUT_OVERRANGE,
};

ret = fpga_reg_init(&fpga_ad9361, FPGA_AD9361_BASE, FPGA_AD9361_SIZE);
ret = ad9361_if_init(&fpga_ad9361);
ret = ad9361_if_configure(&cfg);
```

| Field                      | Function                                                                                   |
| -------------------------- | ------------------------------------------------------------------------------------------ |
| `two_rx_two_tx`            | `true` = 2R2T, `false` = 1R1T                                                              |
| `rx_channel`, `tx_channel` | Channel in 1R1T: 0 = RX1 or TX1, 1 = RX2 or TX2                                            |
| `tdd`                      | `true` = TDD, `false` = FDD                                                                |
| `bandwidth`                | Bandwidth mode. It also sets the sample rate                                               |
| `rx_lo_hz`, `tx_lo_hz`     | LO frequencies                                                                             |
| `rx_gain_db`               | Manual RX gain of each channel. The LO frequency sets the range                            |
| `tx_atten_mdb`             | TX attenuation of each channel, 0 to 89750, step 250. 0 = maximum output power             |
| `ref_clk_hz`               | Measured reference clock. 0 = value of the devicetree node                                 |
| `ctrl_out_pointer`         | Signals on the `CtrlOut` pins: value of the RFIC register `0x035`. 0 = calibration signals |

After the start, RX is on and TX is off. TX is on for a short time during the
start, with the maximum attenuation.

`ad9361_if_configure()` resets the RFIC and interrupts RX for approximately
0.35 s. To change one setting without a restart, use its function, for example
`ad9361_if_setRxLo()`.

`ad9361_if_configure()` keeps the gain modes, RF ports, data delays, and pin
source of the last configuration. It returns:

| Return value         | Cause                                                               |
| -------------------- | ------------------------------------------------------------------- |
| `0`                  | The RFIC operates with the settings                                 |
| `-EINVAL`            | A setting is out of range. The RFIC does not change                 |
| `-ENOTSUP`           | The device does not have the channel. The RFIC does not change      |
| `-ENODEV`            | `ad9361_if_init()` is not complete                                  |
| `-EIO`               | A PLL does not lock, or an SPI transfer failed. The RFIC is stopped |
| Other negative value | Error of the driver. The RFIC is stopped                            |

The header describes each function. Each thread can call the functions: a mutex
protects the driver. Do not call them from an ISR. While the RFIC is stopped,
all functions except `ad9361_if_init()`, `ad9361_if_configure()`,
`ad9361_if_getCfg()`, and `ad9361_if_getStatus()` return `-ENODEV`.

### Bandwidth modes

`ad9361_if_setBandwidth()` sets the sample rate, the path clocks, the FIR
filters, and the analog filters together. The C names have the prefix
`AD9361_IF_`.

| Mode     | Channel bandwidth | Passband | Sample rate | DataClk in 1R1T |
| -------- | ----------------- | -------- | ----------- | --------------- |
| `BW_1M4` | 1.4 MHz           | 1.08 MHz | 1.92 MSPS   | 1.92 MHz        |
| `BW_3M`  | 3 MHz             | 2.7 MHz  | 3.84 MSPS   | 3.84 MHz        |
| `BW_5M`  | 5 MHz             | 4.5 MHz  | 7.68 MSPS   | 7.68 MHz        |
| `BW_10M` | 10 MHz            | 9 MHz    | 15.36 MSPS  | 15.36 MHz       |
| `BW_15M` | 15 MHz            | 13.5 MHz | 23.04 MSPS  | 23.04 MHz       |
| `BW_20M` | 20 MHz            | 18 MHz   | 30.72 MSPS  | 30.72 MHz       |

In 2R2T, DataClk is two times the sample rate. The HDL must support the DataClk
of the mode. The functions do not return an error if the MMCM does not lock.

### Behavior

- **RX gain while RX is off.** The RFIC uses the new gain when RX turns on. `gain_pending` in the status is true until then.
- **LO change.** `ad9361_if` applies the RX gain again after the change. If the PLL does not lock, the function returns `-EIO`.
- **TDD.** Only RX or TX is on. TX on turns RX off, and RX on turns TX off.
- **RX and TX control.** `ad9361_if_setRxOn()` and `ad9361_if_setTxOn()` return `-EPERM` if the MMCM is not locked or the HDL controls the pins.

### Over-range flags

The RFIC has overload detectors for the LMT stages (LNA, mixer, TIA) and for the
ADC. It holds a flag until the RX gain changes or a function clears the flags.

| Function                     | Source of the flags                | Use                                                                           |
| ---------------------------- | ---------------------------------- | ----------------------------------------------------------------------------- |
| `ad9361_if_getOverRange()`   | `CtrlOut` pins, through the FPGA   | Fast. Without the clear, it uses no SPI and does not wait for other functions |
| `ad9361_if_getStatus()`      | RFIC registers `0x2B8` and `0x2B9` | Correct for each value of `ctrl_out_pointer`                                  |
| `ad9361_if_clearOverRange()` |                                    | Clears the flags of one channel                                               |

`ad9361_if_getOverRange()` needs `ctrl_out_pointer` =
`AD9361_IF_CTRL_OUT_OVERRANGE`. With a different value, it returns `-ENOTSUP`. It
also needs a `pluto_demo` bitstream from 2026-12-27 or later. An older bitstream
gives no flags.

A flag comes back immediately if the overload continues.

### RSSI and RX gain

The RSSI refers to the RF input: the RFIC subtracts the RX gain. The value is
not calibrated in dBm. To calibrate it, compare it with a known input signal at
each frequency.

One ADALM-PLUTO gave these noise values at 2400 MHz in the mode `BW_20M`. Each
value is a single reading and changes by approximately 1 dB:

| Overall gain | LNA gain | RSSI without a signal |
| ------------ | -------- | --------------------- |
| 10 dB        | 3 dB     | -66.8 dB              |
| 23 dB        | 3 dB     | -79.0 dB              |
| 30 dB        | 14 dB    | -86.8 dB              |
| 32 dB        | 17 dB    | -88.8 dB              |
| 50 dB        | 21 dB    | -104.3 dB             |
| 70 dB        | 21 dB    | -106.5 dB             |

Below approximately 50 dB, more gain decreases the noise value by the same
amount. Above 50 dB, more gain has a small effect.

## RPC callset

`CONFIG_AD9361_RPC` adds the ProtoRpc callset `ad9361`, version 0.1.0. The
message definitions are in `proto/ad9361_rpc/ad9361_rpc.proto`. Add the callset
to the table of the RPC server:

```c
PROTORPC_ADD_CALLSET(0, ad9361_rpc_resolver, ad9361_Callset),
```

The driver runs in the thread of the RPC server. `pluto_ad9361` gives this
thread a stack of 16 KB and uses approximately 16% of it.

`python/ad9361` contains the host client and the command line tool.

**The callset has no access protection.** Each host that reaches the RPC server
can turn TX on.

## Rules of the driver

These rules are for changes to this module. `ad9361_if` obeys them.

- **Hold the mutex during a driver call.** The driver has no locks.
- **Turn RX on before a change of the RX gain or the RX LO.** While RX is off, the RFIC holds a new gain, and a read gives the old gain. An LO change to a different gain table (limits: 1.3 GHz and 4 GHz) uses the old gain and can give an incorrect gain.
- **Compare the SPI error count after the driver calls.** The driver ignores many SPI errors. `ad9361_noos_getSpiErrors()` gives the count.
- **Ignore the first temperature reading.** `ad9361_get_temperature()` gives a value that is too high immediately after the start.
- **Check the PLL locks.** `ad9361_init()` does not report a PLL that does not lock.
- **Include `ad9361_noos.h`, not `ad9361_api.h`.** The ADI headers and Zephyr both define `struct device` and `printk`. `ad9361_noos.h` removes the conflicts.

## Memory

| Item                                          | Size                                               |
| --------------------------------------------- | -------------------------------------------------- |
| Heap (`CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE`) | Approximately 1.6 KB                               |
| Stack of the calling thread                   | Approximately 0.8 KB, measured with `pluto_ad9361` |

## Test

`tests/ad9361_noos` runs the complete driver on `qemu_cortex_a9` with a model
of the RFIC registers. It also tests `ad9361_if` and the RPC handlers. The model
does not simulate the PLLs or the RF signals.
Use `pluto_ad9361` for a test with the RFIC.

```
west twister -p qemu_cortex_a9 -T common/tests/ad9361_noos
```
