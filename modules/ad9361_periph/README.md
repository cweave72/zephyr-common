# ad9361_periph

Zephyr library for the `Wb_AD9361_v010` HDL peripheral. It gives SPI access to
the registers of an AD9361, AD9363, or AD9364, and controls the reset and the
state pins. For the configuration of the RFIC, use `ad9361_noos`.

Header: `include/ad9361_periph.h`. Kconfig: `CONFIG_AD9361_PERIPH=y`.

| Function                        | Description                                                    |
| ------------------------------- | -------------------------------------------------------------- |
| `ad9361_periph_init()`          | Initialize the library. Call it first                          |
| `ad9361_periph_regRead()`       | Read one RFIC register                                         |
| `ad9361_periph_regWrite()`      | Write one RFIC register                                        |
| `ad9361_periph_setClkDiv()`     | Set the SPI clock divider                                      |
| `ad9361_periph_setChipRun()`    | Control the reset pin of the RFIC                              |
| `ad9361_periph_setMmcmReset()`  | Control the reset of the MMCM and the RF domain                |
| `ad9361_periph_isLocked()`      | Read the lock state of the MMCM                                |
| `ad9361_periph_setRxOn()`       | Control the `Enable` pin                                       |
| `ad9361_periph_setTxOn()`       | Control the `TxNRx` pin                                        |
| `ad9361_periph_setTrxExtCtrl()` | Select software or the HDL ports as the source of the two pins |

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

## Test

```
west twister -p qemu_cortex_a9 -T common/tests/ad9361_periph
```
