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
