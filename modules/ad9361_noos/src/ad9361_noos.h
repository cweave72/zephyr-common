/*******************************************************************************
 *  @file: ad9361_noos.h
 *
 *  @brief: Private header of the Zephyr port of the no-OS AD9361 driver.
 *  Applications use ad9361_if.h.
 *
 *  Include this file, not ad9361_api.h. The no-OS headers define struct device
 *  and the macro printk, which Zephyr also defines. This file removes the
 *  conflicts.
 *
 *  Call ad9361_periph_init() before ad9361_init(). The driver has no locks:
 *  call its functions from one thread only.
 *
 *  ad9361_init() returns 0 when the BBPLL does not lock. After ad9361_init(),
 *  read the BBPLL_LOCK bit of the register REG_CH_1_OVERFLOW.
*******************************************************************************/
#ifndef AD9361_NOOS_H
#define AD9361_NOOS_H

#include <stdint.h>
#include <stdbool.h>

#define device  no_os_device
#include "ad9361_api.h"
#undef device
#undef printk
#undef dev_err
#undef dev_warn
#undef dev_dbg

/** @brief GPIO number for the gpio_resetb initial parameter. */
#define AD9361_NOOS_GPIO_RESETB     0

/** @brief GPIO number for a pin that the board does not use. */
#define AD9361_NOOS_GPIO_NONE       (-1)

/** @brief Sample rate of ad9361_noos_defaultParams(). */
#define AD9361_NOOS_DEFAULT_RATE_HZ 30720000

/******************************************************************************
    [docexport ad9361_noos_defaultParams]
*//**
    @brief Fills the initial parameters of ad9361_init(). The board wiring
    comes from the devicetree node cweave72,ad9361-noos. The other values are
    defaults: FDD, 30.72 MSPS.
    @param[out] params  Initial parameters.
    @note The gain control mode is manual (MGC). The TX attenuation is 89.75 dB
    (the maximum). SPI controls the state of the RFIC. After ad9361_init(), the
    state is FDD.
******************************************************************************/
void
ad9361_noos_defaultParams(AD9361_InitParam *params);

/******************************************************************************
    [docexport ad9361_noos_getSpiErrors]
*//**
    @brief Gets the number of SPI transfers that failed since the last SPI
    initialization. ad9361_init() initializes the SPI. The no-OS driver
    ignores the return value of many register writes. Thus make sure that the
    number is 0 after ad9361_init().
    @return The number of failed transfers.
******************************************************************************/
uint32_t
ad9361_noos_getSpiErrors(void);
#endif
