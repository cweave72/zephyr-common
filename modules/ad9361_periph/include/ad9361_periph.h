/*******************************************************************************
 *  @file: ad9361_periph.h
 *   
 *  @brief: Header for AD9361 FPGA peripheral.
*******************************************************************************/
#ifndef AD9361_PERIPH_H
#define AD9361_PERIPH_H

#include <stdint.h>
#include <stdbool.h>
#include "fpga_reg.h"

/** @brief Value of the RFIC register 0x035 (Control Output Pointer) that
    ad9361_periph_getOverRange() needs. */
#define AD9361_PERIPH_CTRL_OUT_OVERRANGE    0x03

/** @brief Over-range flags of the RFIC. LMT is the LNA, mixer, and TIA. */
typedef struct ad9361_periph_overrange_t
{
    bool rx1_lmt_high;
    bool rx1_adc_high;
    bool rx2_lmt_high;
    bool rx2_adc_high;
} ad9361_periph_overrange_t;

/******************************************************************************
    [docexport ad9361_periph_setClkDiv]
*//**
    @brief Sets the SPI clock divider.
    @param[in] divider  Clock divider. Spi clk period = 2*(divider+1) system
    clock cycles. Try divider=8 for 18 system ticks per Spi clock period.
    @return 0 on success. -EINVAL if the driver is not initialized. -EBUSY if
    the last SPI transaction does not complete.
******************************************************************************/
int
ad9361_periph_setClkDiv(uint8_t divider);

/******************************************************************************
    [docexport ad9361_periph_regWrite]
*//**
    @brief Performs an RFIC register write.
    @param[in] addr  RFIC addr (0 to 0x3ff).
    @param[in] data  Data to write.
    @return 0 on success. -EINVAL if addr is out of range or the driver is not
    initialized. -EBUSY if the last SPI transaction does not complete.
    -ETIMEDOUT if this SPI transaction does not complete.
******************************************************************************/
int
ad9361_periph_regWrite(uint16_t addr, uint8_t data);

/******************************************************************************
    [docexport ad9361_periph_regRead]
*//**
    @brief Performs an RFIC register read.
    @param[in] addr  RFIC addr (0 to 0x3ff).
    @param[out] data  Returned read data. Does not change on error.
    @return 0 on success. -EINVAL if addr is out of range or the driver is not
    initialized. -EBUSY if the last SPI transaction does not complete.
    -ETIMEDOUT if this SPI transaction does not complete.
******************************************************************************/
int
ad9361_periph_regRead(uint16_t addr, uint8_t *data);

/******************************************************************************
    [docexport ad9361_periph_setChipRun]
*//**
    @brief Controls the reset pin of the RFIC. The FPGA reset holds the RFIC in
    reset. Set run to true before the first RFIC register access.
    @param[in] run  true: release the RFIC from reset. false: hold the RFIC in
    reset.
    @return 0 on success. -EINVAL if the driver is not initialized.
******************************************************************************/
int
ad9361_periph_setChipRun(bool run);

/******************************************************************************
    [docexport ad9361_periph_setMmcmReset]
*//**
    @brief Controls the reset of the MMCM and the RF domain. The FPGA reset
    holds them in reset. Release the reset only when DataClk runs.
    @param[in] reset  true: hold in reset. false: release from reset.
    @return 0 on success. -EINVAL if the driver is not initialized.
******************************************************************************/
int
ad9361_periph_setMmcmReset(bool reset);

/******************************************************************************
    [docexport ad9361_periph_setTrxExtCtrl]
*//**
    @brief Selects the source of the ENABLE and TXNRX pins of the RFIC. The FPGA
    reset selects setRxOn and setTxOn.
    @param[in] enable  true: the HDL ports Rx_on and Tx_on control the pins.
    false: setRxOn and setTxOn control the pins.
    @return 0 on success. -EINVAL if the driver is not initialized.
******************************************************************************/
int
ad9361_periph_setTrxExtCtrl(bool enable);

/******************************************************************************
    [docexport ad9361_periph_setRxOn]
*//**
    @brief Controls the ENABLE pin of the RFIC. In FDD independent mode, the pin
    turns the receiver on and off. The pin changes only while the MMCM is
    locked. The value has no effect while the
    HDL ports control the pin (setTrxExtCtrl).
    @param[in] on  true: drive the pin high. false: drive the pin low.
    @return 0 on success. -EINVAL if the driver is not initialized.
******************************************************************************/
int
ad9361_periph_setRxOn(bool on);

/******************************************************************************
    [docexport ad9361_periph_setTxOn]
*//**
    @brief Controls the TXNRX pin of the RFIC. In FDD independent mode, the pin
    turns the transmitter on and off. The pin changes only while the MMCM is
    locked. The value has no effect while the
    HDL ports control the pin (setTrxExtCtrl).
    @param[in] on  true: drive the pin high. false: drive the pin low.
    @return 0 on success. -EINVAL if the driver is not initialized.
******************************************************************************/
int
ad9361_periph_setTxOn(bool on);

/******************************************************************************
    [docexport ad9361_periph_isLocked]
*//**
    @brief Reads the lock state of the MMCM. The MMCM locks only when DataClk
    runs at the frequency of the HDL design and the MMCM reset is released.
    @param[out] locked  true if the MMCM is locked. Does not change on error.
    @return 0 on success. -EINVAL if the driver is not initialized.
******************************************************************************/
int
ad9361_periph_isLocked(bool *locked);

/******************************************************************************
    [docexport ad9361_periph_getCtrlOut]
*//**
    @brief Reads the CtrlOut pins of the RFIC. The RFIC register 0x035 selects
    the signals on the pins.
    @param[out] value  Pin levels. Bit 0 is CtrlOut(0). Does not change on
    error.
    @return 0 on success. -EINVAL if the driver is not initialized.
    @note A bitstream without the field CTRL_OUT gives 0.
******************************************************************************/
int
ad9361_periph_getCtrlOut(uint8_t *value);

/******************************************************************************
    [docexport ad9361_periph_getOverRange]
*//**
    @brief Reads the over-range flags from the CtrlOut pins. The RFIC holds a
    flag until the RX gain changes or resetPeakDetectors() resets it. The read
    does not use SPI.
    @param[out] flags  Flags. Does not change if the read fails.
    @param[in] clear  true: also reset the peak detectors of the channels that
    have a flag. If no flag is set, there is no SPI transfer.
    @return 0 on success. -EINVAL if the driver is not initialized. Other
    negative errno if the reset fails. The flags are then correct.
    @note The flags are correct only if the RFIC register 0x035 is
    AD9361_PERIPH_CTRL_OUT_OVERRANGE. The function does not check this.
    @note With clear, the function can lose an over-range that occurs between
    the read and the reset. See also the note of resetPeakDetectors().
******************************************************************************/
int
ad9361_periph_getOverRange(ad9361_periph_overrange_t *flags, bool clear);

/******************************************************************************
    [docexport ad9361_periph_resetPeakDetectors]
*//**
    @brief Resets the peak detectors of the RFIC. This clears the over-range
    flags. A flag comes back immediately if the overload continues.
    @param[in] rx1  true: reset the detectors of RX1.
    @param[in] rx2  true: reset the detectors of RX2.
    @return 0 on success. The errors are the same as for regRead and regWrite.
    @note The function changes the RFIC register 0x107, which the no-OS driver
    also changes. If the application uses that driver, call this function from
    the thread that owns the driver, or use ad9361_if.
******************************************************************************/
int
ad9361_periph_resetPeakDetectors(bool rx1, bool rx2);

/******************************************************************************
    [docexport ad9361_periph_init]
*//**
    @brief Initializes the peripheral. Call before all other functions. After
    -EBUSY, the driver is not initialized. Call the function again.
    @param[in] reg  fpga_reg_t object of the controller registers
    (initialized, size 0x14 bytes or more).
    @return 0 on success. -EINVAL if reg is NULL, not mapped, or too small.
    -EBUSY if the last SPI transaction does not complete.
******************************************************************************/
int
ad9361_periph_init(fpga_reg_t *reg);
#endif
