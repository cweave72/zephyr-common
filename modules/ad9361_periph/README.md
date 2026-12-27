# ad9361_periph

Zephyr library for the `Wb_AD9361_v010` HDL peripheral. It gives SPI access to
the registers of an AD9361, AD9363, or AD9364, and controls the reset and the
state pins. For the configuration of the RFIC, use `ad9361_noos`.

Header: `include/ad9361_periph.h`. Kconfig: `CONFIG_AD9361_PERIPH=y`.

| Function                             | Description                                                    |
| ------------------------------------ | -------------------------------------------------------------- |
| `ad9361_periph_init()`               | Initialize the library. Call it first                          |
| `ad9361_periph_regRead()`            | Read one RFIC register                                         |
| `ad9361_periph_regWrite()`           | Write one RFIC register                                        |
| `ad9361_periph_setClkDiv()`          | Set the SPI clock divider                                      |
| `ad9361_periph_setChipRun()`         | Control the reset pin of the RFIC                              |
| `ad9361_periph_setMmcmReset()`       | Control the reset of the MMCM and the RF domain                |
| `ad9361_periph_isLocked()`           | Read the lock state of the MMCM                                |
| `ad9361_periph_setRxOn()`            | Control the `Enable` pin                                       |
| `ad9361_periph_setTxOn()`            | Control the `TxNRx` pin                                        |
| `ad9361_periph_setTrxExtCtrl()`      | Select software or the HDL ports as the source of the two pins |
| `ad9361_periph_getCtrlOut()`         | Read the levels of the `CtrlOut` pins                          |
| `ad9361_periph_getOverRange()`       | Read the over-range flags from the pins. Optional: clear them  |
| `ad9361_periph_resetPeakDetectors()` | Reset the peak detectors. This clears the over-range flags     |

The functions use a mutex. Call them only from a thread.

## CONTROL register

`CONTROL` (offset `0x0C`) is a maskselect register. Bits 31..1 of a write select
the bits to change, and bit 0 is their new value. Thus the library does not
read the register before a write.

| Bit | Name       | Reset | Function                                                                                         |
| --- | ---------- | ----- | ------------------------------------------------------------------------------------------------ |
| 0   | `STATE`    | -     | Write: new value of the selected bits. Read: 0                                                   |
| 1   | `CHIP_RUN` | 0     | 1 = release the RFIC from reset                                                                  |
| 2   | `MMCM_RST` | 1     | 1 = hold the MMCM and the RF domain in reset                                                     |
| 3   | `RX_ON`    | 0     | Level of the `Enable` pin if `TRX_EXT` is 0                                                      |
| 4   | `TX_ON`    | 0     | Level of the `TxNRx` pin if `TRX_EXT` is 0                                                       |
| 5   | `TRX_EXT`  | 0     | 0 = `RX_ON` and `TX_ON` control the pins. 1 = the HDL ports `Rx_on` and `Tx_on` control the pins |

The two pins change only while the MMCM is locked.

A bitstream from before 2026-12-26 has a different `CONTROL` layout. This
library does not operate with it.

## STATUS register

| Bit   | Name       | Function                                    |
| ----- | ---------- | ------------------------------------------- |
| 0     | `LOCKED`   | 1 = the MMCM is locked                      |
| 1     | `RX_OVF`   | 1 = the RX FIFO was full. Write 1 to clear  |
| 2     | `TX_UNF`   | 1 = the TX FIFO was empty. Write 1 to clear |
| 15..8 | `CTRL_OUT` | Levels of the `CtrlOut` pins. Read only     |

A bitstream from before 2026-12-27 gives 0 for `CTRL_OUT`.

## Over-range flags

The RFIC has overload detectors for the LMT stages (LNA, mixer, TIA) and for the
ADC. It holds a flag until the RX gain changes or the peak detectors reset. The
RFIC register `0x035` selects the signals on the `CtrlOut` pins. For
`ad9361_periph_getOverRange()`, set it to `AD9361_PERIPH_CTRL_OUT_OVERRANGE`:

| `CtrlOut` pin | Field          | Port of the HDL |
| ------------- | -------------- | --------------- |
| 6             | `rx1_lmt_high` | `Rx1_Lmt_High`  |
| 5             | `rx1_adc_high` | `Rx1_Adc_High`  |
| 2             | `rx2_lmt_high` | `Rx2_Lmt_High`  |
| 1             | `rx2_adc_high` | `Rx2_Adc_High`  |

```c
ad9361_periph_overrange_t flags;

/* Read the flags, then clear them. */
ret = ad9361_periph_getOverRange(&flags, true);
```

- The read uses one FPGA register and no SPI. The clear uses three SPI transfers, only if a flag is set.
- A flag comes back immediately if the overload continues.
- The function cannot find an incorrect value of `0x035`. After a chip reset, the pins show calibration signals.
- If the application uses `ad9361_noos`, `ad9361_if` owns this peripheral. Use `ad9361_if_getOverRange()` instead.

## Test

```
west twister -p qemu_cortex_a9 -T common/tests/ad9361_periph
```
