/*******************************************************************************
 *  @file: noos_start.c
 *
 *  @brief: Start of the RFIC with the radio settings of the application.
*******************************************************************************/
#include <errno.h>
#include <stdbool.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include "ad9361_periph.h"
#include "ad9361_noos.h"

LOG_MODULE_DECLARE(ad9361_noos, CONFIG_AD9361_NOOS_LOG_LEVEL);

/* The MMCM of the HDL locks in less than 1 ms. */
#define MMCM_LOCK_TIMEOUT_MS    10

#define TX_ATTEN_MAX_MDB        89750

/* ad9361.c has this function, but ad9361.h does not declare it. */
int32_t
ad9361_validate_rfpll(struct ad9361_rf_phy *phy, bool is_tx, uint64_t freq);

/* Holds the RFIC and the RF domain of the HDL in reset. */
static void
stop_chip(void)
{
    (void)ad9361_periph_setMmcmReset(true);
    (void)ad9361_periph_setChipRun(false);
}

/* The driver replaces or ignores a value that is out of range. */
static int
check_range(struct ad9361_rf_phy *phy, const ad9361_noos_cfg_t *cfg)
{
    if (ad9361_validate_rfpll(phy, false, cfg->rx_lo_hz) != 0)
    {
        LOG_ERR("rx_lo_hz is out of range: %llu", cfg->rx_lo_hz);
        return -EINVAL;
    }
    if (ad9361_validate_rfpll(phy, true, cfg->tx_lo_hz) != 0)
    {
        LOG_ERR("tx_lo_hz is out of range: %llu", cfg->tx_lo_hz);
        return -EINVAL;
    }
    if (ad9361_validate_rf_bw(phy, cfg->bandwidth_hz) != cfg->bandwidth_hz)
    {
        LOG_ERR("bandwidth_hz is out of range: %u", cfg->bandwidth_hz);
        return -EINVAL;
    }
    return 0;
}

/* The driver does not give an error when a PLL does not lock. */
static int
check_plls(struct ad9361_rf_phy *phy)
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

static int
start_mmcm(void)
{
    bool locked = false;
    int ret;

    ret = ad9361_periph_setMmcmReset(false);
    for (uint32_t i = 0; (ret == 0) && (i < MMCM_LOCK_TIMEOUT_MS); i++)
    {
        k_msleep(1);
        ret = ad9361_periph_isLocked(&locked);
        if (locked)
        {
            return ret;
        }
    }
    if (ret == 0)
    {
        LOG_ERR("The MMCM does not lock. Compare the sample rate with the "
            "DataClk frequency of the HDL.");
        ret = -EIO;
    }
    return ret;
}

/* Sets the RX gain and reads it back. RX must be on: the chip uses a new gain
   only when RX is on, and an LO change before that restores the old gain. */
static int
set_gain(struct ad9361_rf_phy *phy, int32_t gain_db)
{
    uint8_t num_ch = phy->pdata->rx2tx2 ? 2 : 1;

    for (uint8_t ch = 0; ch < num_ch; ch++)
    {
        int32_t actual = 0;

        if (ad9361_set_rx_rf_gain(phy, ch, gain_db) != 0)
        {
            LOG_ERR("rx_gain_db is out of range: %d", gain_db);
            return -EINVAL;
        }
        if ((ad9361_get_rx_rf_gain(phy, ch, &actual) != 0) ||
            (actual != gain_db))
        {
            LOG_ERR("RX gain is %d dB, not %d dB.", actual, gain_db);
            return -EIO;
        }
    }
    return 0;
}

/* Sets the values that ad9361_init() does not set. Turns RX on and TX off. */
static int
configure(struct ad9361_rf_phy *phy, const ad9361_noos_cfg_t *cfg)
{
    int ret;

    ret = check_range(phy, cfg);
    if (ret != 0)
    {
        return ret;
    }

    /* The initial parameters have the path clocks for one sample rate. */
    if (cfg->sample_rate_hz != AD9361_NOOS_DEFAULT_RATE_HZ)
    {
        ret = ad9361_set_rx_sampling_freq(phy, cfg->sample_rate_hz);
        if (ret != 0)
        {
            LOG_ERR("sample_rate_hz is not possible: %u", cfg->sample_rate_hz);
            return ret;
        }
    }

    ret = check_plls(phy);
    if (ret != 0)
    {
        return ret;
    }

    ret = set_gain(phy, cfg->rx_gain_db);
    if (ret != 0)
    {
        return ret;
    }

    /* The Enable and TxNRx pins change only while the MMCM is locked. */
    ret = start_mmcm();
    if (ret != 0)
    {
        return ret;
    }

    ret = ad9361_periph_setTrxExtCtrl(false);
    if (ret == 0)
    {
        ret = ad9361_periph_setRxOn(true);
    }
    if (ret == 0)
    {
        ret = ad9361_periph_setTxOn(false);
    }
    if (ret == 0)
    {
        ret = ad9361_set_en_state_machine_mode(phy,
            ENSM_MODE_PINCTRL_FDD_INDEP);
    }
    if (ret != 0)
    {
        return ret;
    }

    ret = ad9361_set_tx_attenuation(phy, 0, cfg->tx_atten_mdb);
    if ((ret == 0) && phy->pdata->rx2tx2)
    {
        ret = ad9361_set_tx_attenuation(phy, 1, cfg->tx_atten_mdb);
    }
    return ret;
}

/******************************************************************************
    [docimport ad9361_noos_start]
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
ad9361_noos_start(const ad9361_noos_cfg_t *cfg, struct ad9361_rf_phy **phy)
{
    /* The structure is large. One thread owns the driver. */
    static AD9361_InitParam params;
    struct ad9361_rf_phy *new_phy = NULL;
    int ret;

    if ((cfg == NULL) || (phy == NULL) || (cfg->sample_rate_hz == 0) ||
        (cfg->tx_atten_mdb > TX_ATTEN_MAX_MDB))
    {
        return -EINVAL;
    }

    /* DataClk stops during the reset of the RFIC. */
    ret = ad9361_periph_setMmcmReset(true);
    if (ret != 0)
    {
        return ret;
    }

    /* The TX attenuation stays at the maximum until TX is off. */
    ad9361_noos_defaultParams(&params);
    params.rx_synthesizer_frequency_hz = cfg->rx_lo_hz;
    params.tx_synthesizer_frequency_hz = cfg->tx_lo_hz;
    params.rf_rx_bandwidth_hz = cfg->bandwidth_hz;
    params.rf_tx_bandwidth_hz = cfg->bandwidth_hz;
    if (cfg->ref_clk_hz != 0)
    {
        params.reference_clk_rate = cfg->ref_clk_hz;
    }

    ret = ad9361_init(&new_phy, &params);
    if (ret != 0)
    {
        LOG_ERR("ad9361_init failed (%d).", ret);
        stop_chip();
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
        stop_chip();
        return ret;
    }

    *phy = new_phy;
    return 0;
}
