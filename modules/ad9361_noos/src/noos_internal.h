/*******************************************************************************
 *  @file: noos_internal.h
 *
 *  @brief: Functions that the source files of this module share.
*******************************************************************************/
#ifndef NOOS_INTERNAL_H
#define NOOS_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>
#include "ad9361_noos.h"
#include "ad9361_if.h"

/* ad9361.c has this function, but ad9361.h does not declare it. */
int32_t
ad9361_validate_rfpll(struct ad9361_rf_phy *phy, bool is_tx, uint64_t freq);

/**
    @brief Resets the RFIC and starts it with a fixed base configuration:
    bandwidth 20 MHz, 30.72 MSPS, maximum TX attenuation, and manual gain. It
    uses the LO frequencies, the RX gain, the channel mode, the duplex mode,
    the reference clock, and the control output pointer of cfg. ad9361_if
    writes the other settings after the start. At the end, RX is on and TX is
    off, if the MMCM locks.
    @param[in] cfg  Settings. The caller checks the ranges.
    @param[out] phy  Driver object. Does not change on error.
    @return 0 on success, also if the MMCM does not lock. -EIO if a PLL does
    not lock, or if an SPI transfer fails. Other negative errno from the driver
    or the peripheral. After an error, the RFIC is in reset.
*/
int
noos_start(const ad9361_if_cfg_t *cfg, struct ad9361_rf_phy **phy);

/** @brief Reads the lock bits of the BBPLL and the two LO PLLs.
    @return 0 if all PLLs are locked. -EIO if not, or if a read fails. */
int
noos_checkPlls(struct ad9361_rf_phy *phy);

/** @brief Releases the reset of the MMCM and waits for the lock.
    @param[out] locked  true if the MMCM locks.
    @return 0 on success, also without a lock. Negative errno on an error of
    the peripheral. */
int
noos_startMmcm(bool *locked);

/** @brief Holds the RFIC and the RF domain of the HDL in reset. */
void
noos_stopChip(void);
#endif
