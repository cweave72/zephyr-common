/*******************************************************************************
 *  @file: noos_start.c
 *
 *  @brief: Start of the RFIC with the base configuration.
*******************************************************************************/
#include <errno.h>
#include <stdbool.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include "ad9361_periph.h"
#include "ad9361_noos.h"
#include "noos_internal.h"

LOG_MODULE_DECLARE(ad9361_noos, CONFIG_AD9361_NOOS_LOG_LEVEL);

/* The MMCM of the HDL locks in less than 1 ms. */
#define MMCM_LOCK_TIMEOUT_MS    10

/* RF bandwidth of the base configuration. */
#define BASE_BANDWIDTH_HZ       20000000

void
noos_stopChip(void)
{
    (void)ad9361_periph_setMmcmReset(true);
    (void)ad9361_periph_setChipRun(false);
}

/* The driver does not give an error when a PLL does not lock. */
int
noos_checkPlls(struct ad9361_rf_phy *phy)
{
    int32_t bbpll = ad9361_spi_read(phy->spi, REG_CH_1_OVERFLOW);
    int32_t rx = ad9361_spi_read(phy->spi, REG_RX_CP_OVERRANGE_VCO_LOCK);
    int32_t tx = ad9361_spi_read(phy->spi, REG_TX_CP_OVERRANGE_VCO_LOCK);

    if ((bbpll < 0) || (rx < 0) || (tx < 0))
    {
        return -EIO;
    }
    if (!(bbpll & BBPLL_LOCK) || !(rx & VCO_LOCK) || !(tx & VCO_LOCK))
    {
        LOG_ERR("PLL not locked: BBPLL %u, RX %u, TX %u.",
            (bbpll & BBPLL_LOCK) != 0, (rx & VCO_LOCK) != 0,
            (tx & VCO_LOCK) != 0);
        return -EIO;
    }
    return 0;
}

int
noos_startMmcm(bool *locked)
{
    int ret;

    *locked = false;
    ret = ad9361_periph_setMmcmReset(false);
    for (uint32_t i = 0; (ret == 0) && (i < MMCM_LOCK_TIMEOUT_MS); i++)
    {
        k_msleep(1);
        ret = ad9361_periph_isLocked(locked);
        if (*locked)
        {
            break;
        }
    }
    return ret;
}

/* Sets the pins to RX on, TX off, and gives them the control of the state. In
   TDD, the pin TXNRX must not change while ENABLE is high. */
static int
start_pin_control(struct ad9361_rf_phy *phy, bool tdd)
{
    int ret;

    ret = ad9361_periph_setTrxExtCtrl(false);
    if (ret == 0)
    {
        ret = ad9361_periph_setRxOn(!tdd);
    }
    if (ret == 0)
    {
        ret = ad9361_periph_setTxOn(false);
    }
    if (ret == 0)
    {
        ret = ad9361_set_en_state_machine_mode(phy, tdd ? ENSM_MODE_PINCTRL :
            ENSM_MODE_PINCTRL_FDD_INDEP);
    }
    if ((ret == 0) && tdd)
    {
        k_msleep(1);
        ret = ad9361_periph_setRxOn(true);
    }
    return ret;
}

/* Sets the RX gain and reads it back. RX must be on: the chip uses a new gain
   only when RX is on, and an LO change before that restores the old gain. */
static int
set_gain(struct ad9361_rf_phy *phy, uint8_t ch, int32_t gain_db)
{
    int32_t actual = 0;

    if (ad9361_set_rx_rf_gain(phy, ch, gain_db) != 0)
    {
        LOG_ERR("The RX gain is out of range: %d", gain_db);
        return -EINVAL;
    }
    if ((ad9361_get_rx_rf_gain(phy, ch, &actual) != 0) || (actual != gain_db))
    {
        LOG_ERR("RX gain is %d dB, not %d dB.", actual, gain_db);
        return -EIO;
    }
    return 0;
}

/* Sets the values that ad9361_init() does not set. Turns RX on and TX off. */
static int
configure(struct ad9361_rf_phy *phy, const ad9361_if_cfg_t *cfg)
{
    bool locked;
    int ret;

    ret = noos_checkPlls(phy);
    if (ret != 0)
    {
        return ret;
    }

    /* In 1R1T, the driver uses channel 0 for the channel in use. */
    ret = set_gain(phy, 0, cfg->rx_gain_db[cfg->two_rx_two_tx ? 0 :
        cfg->rx_channel]);
    if ((ret == 0) && cfg->two_rx_two_tx)
    {
        ret = set_gain(phy, 1, cfg->rx_gain_db[1]);
    }
    if (ret != 0)
    {
        return ret;
    }

    /* The Enable and TxNRx pins change only while the MMCM is locked. */
    ret = noos_startMmcm(&locked);
    if (ret != 0)
    {
        return ret;
    }
    return start_pin_control(phy, cfg->tdd);
}

int
noos_start(const ad9361_if_cfg_t *cfg, struct ad9361_rf_phy **phy)
{
    /* The structure is large. The mutex of ad9361_if protects it. */
    static AD9361_InitParam params;
    struct ad9361_rf_phy *new_phy = NULL;
    int ret;

    /* DataClk stops during the reset of the RFIC. */
    ret = ad9361_periph_setMmcmReset(true);
    if (ret != 0)
    {
        return ret;
    }

    /* The default TX attenuation is the maximum. */
    ad9361_noos_defaultParams(&params);
    params.rx_synthesizer_frequency_hz = cfg->rx_lo_hz;
    params.tx_synthesizer_frequency_hz = cfg->tx_lo_hz;
    params.rf_rx_bandwidth_hz = BASE_BANDWIDTH_HZ;
    params.rf_tx_bandwidth_hz = BASE_BANDWIDTH_HZ;
    if (cfg->ref_clk_hz != 0)
    {
        params.reference_clk_rate = cfg->ref_clk_hz;
    }
    params.ctrl_outs_index = cfg->ctrl_out_pointer;
    params.two_rx_two_tx_mode_enable = cfg->two_rx_two_tx;
    /* The driver uses the channel numbers 1 and 2. */
    params.one_rx_one_tx_mode_use_rx_num = cfg->rx_channel + 1;
    params.one_rx_one_tx_mode_use_tx_num = cfg->tx_channel + 1;
    if (cfg->tdd)
    {
        /* The two LO PLLs operate all the time. */
        params.frequency_division_duplex_mode_enable = 0;
        params.tdd_use_dual_synth_mode_enable = 1;
    }

    ret = ad9361_init(&new_phy, &params);
    if (ret != 0)
    {
        LOG_ERR("ad9361_init failed (%d).", ret);
        noos_stopChip();
        return ret;
    }

    ret = configure(new_phy, cfg);
    if ((ret == 0) && (ad9361_noos_getSpiErrors() != 0))
    {
        LOG_ERR("%u SPI transfers failed.", ad9361_noos_getSpiErrors());
        ret = -EIO;
    }
    if (ret != 0)
    {
        ad9361_remove(new_phy);
        noos_stopChip();
        return ret;
    }

    *phy = new_phy;
    return 0;
}
