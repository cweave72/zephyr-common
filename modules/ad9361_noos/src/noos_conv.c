/*******************************************************************************
 *  @file: noos_conv.c
 *
 *  @brief: Replacement for ad9361_conv.c of the no-OS driver.
 *
 *  ad9361_conv.c controls the ADI AXI cores. The Wb_AD9361 HDL does not have
 *  these cores. The functions here return the same values as the functions of
 *  ad9361_conv.c for AXI_ADC_NOT_PRESENT. That file does not compile without
 *  the header of the AXI cores.
 *
 *  Do not include Zephyr headers here. See ad9361_noos.h.
*******************************************************************************/
#include <errno.h>
#include "ad9361.h"
#include "no_os_util.h"

/* Loopback in the HDL. */
int32_t
ad9361_hdl_loopback(struct ad9361_rf_phy *phy, bool enable)
{
    NO_OS_UNUSED_PARAM(phy);
    NO_OS_UNUSED_PARAM(enable);
    return -ENODEV;
}

/* Interface delay tuning. The delays of the initial parameters stay. */
int32_t
ad9361_dig_tune(struct ad9361_rf_phy *phy, uint32_t max_freq,
    enum dig_tune_flags flags)
{
    NO_OS_UNUSED_PARAM(phy);
    NO_OS_UNUSED_PARAM(max_freq);
    NO_OS_UNUSED_PARAM(flags);
    return 0;
}

/* Setup of the AXI cores. */
int32_t
ad9361_post_setup(struct ad9361_rf_phy *phy)
{
    NO_OS_UNUSED_PARAM(phy);
    return 0;
}
