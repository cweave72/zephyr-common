/*******************************************************************************
 *  @file: ad9361_noos.h
 *
 *  @brief: Header of the Zephyr port of the no-OS AD9361 driver.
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

/** @brief Radio settings of the application. */
typedef struct ad9361_noos_cfg_t
{
    uint64_t rx_lo_hz;          /**< RX LO frequency. */
    uint64_t tx_lo_hz;          /**< TX LO frequency. */
    uint32_t bandwidth_hz;      /**< RF bandwidth of RX and TX. */
    uint32_t sample_rate_hz;    /**< Sample rate of RX and TX. DataClk must
                                     agree with the HDL. */
    int32_t rx_gain_db;         /**< Manual RX gain. The LO frequency sets the
                                     range. */
    uint32_t tx_atten_mdb;      /**< TX attenuation, 0 to 89750, step 250.
                                     0 = maximum output power. */
    uint32_t ref_clk_hz;        /**< Measured reference clock of this unit.
                                     0 = nominal value of the devicetree. */
} ad9361_noos_cfg_t;

/******************************************************************************
    [docexport ad9361_noos_start]
*//**
    @brief Resets and configures the RFIC, and starts the MMCM of the HDL. The
    gain control mode is manual. At the end, the RFIC is in FDD independent
    mode, with RX on and TX off. Use ad9361_periph_setRxOn() and
    ad9361_periph_setTxOn() to change this.
    @param[in] cfg  Radio settings.
    @param[out] phy  Driver object for the other functions of the driver. Does
    not change on error.
    @return 0 on success. -EINVAL if a setting is out of range. -EIO if a PLL
    or the MMCM does not lock, or if an SPI transfer fails. Other negative
    errno from the driver. After an error, the RFIC is in reset.
    @note Call ad9361_periph_init() first. To start again, call
    ad9361_remove(phy) and then this function.
    @note While RX is off, do not change the RX gain or the RX LO frequency.
    The chip uses a new gain only when RX is on, and an LO change can then give
    an incorrect gain.
******************************************************************************/
int
ad9361_noos_start(const ad9361_noos_cfg_t *cfg, struct ad9361_rf_phy **phy);

/******************************************************************************
    [docexport ad9361_noos_defaultParams]
*//**
    @brief Fills the initial parameters for an application that needs full
    control. The board wiring comes from the devicetree node
    cweave72,ad9361-noos. The other values are defaults: FDD, 30.72 MSPS.
    Change the values that the application needs. Then call ad9361_init().
    Usually, use ad9361_noos_start() instead.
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
