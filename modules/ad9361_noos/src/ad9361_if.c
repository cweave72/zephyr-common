/*******************************************************************************
 *  @file: ad9361_if.c
 *
 *  @brief: Control interface of the RFIC.
 *
 *  The layer keeps the settings that the no-OS driver loses or changes:
 *  - The RFIC uses a new RX gain only when RX is on. Before that, an LO change
 *    writes an old gain. Thus the layer writes the gain again after each LO
 *    change and when RX turns on.
 *  - noos_start() resets all settings. The layer writes the gain modes,
 *    ports, and delays again.
*******************************************************************************/
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <zephyr/logging/log.h>
#include "ad9361_periph.h"
#include "ad9361_noos.h"
#include "ad9361_if.h"
#include "noos_internal.h"
#include "fir_lte.h"

LOG_MODULE_DECLARE(ad9361_noos, CONFIG_AD9361_NOOS_LOG_LEVEL);

#define NUM_CH              AD9361_IF_NUM_CH
#define NUM_REGS            0x400
#define CTRL_OUT_POINTER_MAX    0x1f
#define ATTEN_MAX_MDB       89750
#define ATTEN_STEP_MDB      250
#define DELAY_MAX           15
#define PORT_RX_MAX         11
#define PORT_TX_MAX         1
#define REF_CLK_MIN_HZ      10000000
#define REF_CLK_MAX_HZ      80000000
/* Difference between a requested and an actual sample rate. */
#define RATE_TOL_HZ         100
/* Time for the RFIC to follow a change of the ENABLE and TXNRX pins. */
#define PIN_DELAY_MS        1
/* The tone generator divides the sample rate by 32 and has 4 frequencies and
   4 levels. */
#define TONE_DIVIDER        32
#define TONE_NUM            4
#define TONE_STEP_DB        6

/* Bandwidth modes. */
typedef struct bw_mode_t
{
    uint32_t bandwidth_hz;
    uint32_t rate_hz;
    const int16_t *fir;
} bw_mode_t;

static const bw_mode_t bw_modes[AD9361_IF_BW_NUM] = {
    [AD9361_IF_BW_1M4] = {1400000, 1920000, fir_lte_1m4},
    [AD9361_IF_BW_3M]  = {3000000, 3840000, fir_lte_3m},
    [AD9361_IF_BW_5M]  = {5000000, 7680000, fir_lte_5m_20m},
    [AD9361_IF_BW_10M] = {10000000, 15360000, fir_lte_5m_20m},
    [AD9361_IF_BW_15M] = {15000000, 23040000, fir_lte_5m_20m},
    [AD9361_IF_BW_20M] = {20000000, 30720000, fir_lte_5m_20m},
};

/* Gain range of each gain table, and gain of the stages for each table code.
   The driver has the same values in static tables. */
typedef struct gain_band_t
{
    uint64_t max_lo_hz;
    int8_t min_db;
    int8_t max_db;
    int8_t lna[4];
    int8_t mixer[16];
} gain_band_t;

static const gain_band_t gain_bands[] = {
    {1300000000ULL, -1, 73, {5, 17, 19, 24},
        {0, 3, 9, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25}},
    {4000000000ULL, -3, 71, {3, 14, 17, 21},
        {0, 3, 9, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26}},
    {6000000000ULL, -10, 62, {-4, 10, 13, 14},
        {0, 3, 8, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24}},
};
static const int8_t tia_gain[2] = {-6, 0};

/* Settings that stay after a restart. */
typedef struct settings_t
{
    ad9361_if_cfg_t cfg;
    ad9361_if_gain_mode_t gain_mode[NUM_CH];
    uint32_t rx_port;
    uint32_t tx_port;
    ad9361_if_delays_t delays;
    bool hdl_pins;
    bool have_board_values;     /* The ports and the delays are valid. */
} settings_t;

static K_MUTEX_DEFINE(lock);
static bool have_periph;            /* ad9361_if_init() is complete. */
static struct ad9361_rf_phy *phy;   /* NULL = stopped. */
static settings_t set;

/* Levels of the pins. They change only while the MMCM is locked. They stay
   while the RFIC is in reset. */
static bool rx_on;
static bool tx_on;

/* State that a restart clears. */
static struct
{
    const int16_t *fir;         /* FIR coefficients. NULL = FIR off. */
    bool gain_pending[NUM_CH];
    ad9361_if_signal_t test[2]; /* RX, TX. */
    bool loopback;
    bool lo_off[2];             /* RX, TX. */
    ad9361_if_cal_status_t cal;
} run;

static uint32_t first_errors;

/* Locks the driver. Returns -ENODEV, without the lock, if the RFIC is
   stopped. */
static int
begin(void)
{
    k_mutex_lock(&lock, K_FOREVER);
    if (phy == NULL)
    {
        k_mutex_unlock(&lock);
        return -ENODEV;
    }
    first_errors = ad9361_noos_getSpiErrors();
    return 0;
}

static int
release_state(void);

/* Unlocks the driver. The driver ignores many SPI errors, thus the function
   compares the error counter. */
static int
end(int ret)
{
    int ret2 = release_state();

    ret = (ret < 0) ? ret : ret2;
    if ((ret >= 0) && (ad9361_noos_getSpiErrors() != first_errors))
    {
        ret = -EIO;
    }
    k_mutex_unlock(&lock);
    return MIN(ret, 0);
}

static bool
mmcm_locked(void)
{
    bool locked = false;

    return (ad9361_periph_isLocked(&locked) == 0) && locked;
}

/* Reads bits of a register. An error increments the SPI error counter. */
static bool
has_bits(uint32_t addr, uint32_t mask)
{
    int32_t val = ad9361_spi_read(phy->spi, addr);

    return (val >= 0) && ((val & mask) == mask);
}

static bool
rx_enabled(const ad9361_if_cfg_t *cfg, uint8_t ch)
{
    return cfg->two_rx_two_tx || (cfg->rx_channel == ch);
}

static bool
tx_enabled(const ad9361_if_cfg_t *cfg, uint8_t ch)
{
    return cfg->two_rx_two_tx || (cfg->tx_channel == ch);
}

/* Converts a channel to the channel parameter of the driver. */
static uint8_t
drv_ch(uint8_t ch)
{
    return set.cfg.two_rx_two_tx ? ch : 0;
}

static const gain_band_t *
gain_band(uint64_t lo_hz)
{
    uint32_t i = 0;

    while ((i < ARRAY_SIZE(gain_bands) - 1) &&
        (lo_hz > gain_bands[i].max_lo_hz))
    {
        i++;
    }
    return &gain_bands[i];
}

static bool
lo_ok(bool tx, uint64_t freq_hz)
{
    /* The driver functions need a running RFIC. */
    if (IS_ENABLED(CONFIG_AD9361_NOOS_DEVICE_AD9363A))
    {
        return IN_RANGE(freq_hz, AD9363A_MIN_CARRIER_FREQ_HZ,
            AD9363A_MAX_CARRIER_FREQ_HZ);
    }
    return IN_RANGE(freq_hz, tx ? MIN_TX_CARRIER_FREQ_HZ :
        MIN_RX_CARRIER_FREQ_HZ, MAX_CARRIER_FREQ_HZ);
}

static bool
bw_ok(ad9361_if_bw_t mode)
{
    return (mode > AD9361_IF_BW_NONE) && (mode < AD9361_IF_BW_NUM);
}

static int
check_cfg(const ad9361_if_cfg_t *cfg)
{
    const gain_band_t *band = gain_band(cfg->rx_lo_hz);

    if ((cfg->rx_channel >= NUM_CH) || (cfg->tx_channel >= NUM_CH) ||
        !bw_ok(cfg->bandwidth) || !lo_ok(false, cfg->rx_lo_hz) ||
        !lo_ok(true, cfg->tx_lo_hz))
    {
        return -EINVAL;
    }
    if (cfg->ctrl_out_pointer > CTRL_OUT_POINTER_MAX)
    {
        return -EINVAL;
    }
    if ((cfg->ref_clk_hz != 0) &&
        !IN_RANGE(cfg->ref_clk_hz, REF_CLK_MIN_HZ, REF_CLK_MAX_HZ))
    {
        return -EINVAL;
    }
    for (uint8_t ch = 0; ch < NUM_CH; ch++)
    {
        if (rx_enabled(cfg, ch) &&
            !IN_RANGE(cfg->rx_gain_db[ch], band->min_db, band->max_db))
        {
            return -EINVAL;
        }
        if (cfg->tx_atten_mdb[ch] > ATTEN_MAX_MDB)
        {
            return -EINVAL;
        }
    }
    if (IS_ENABLED(CONFIG_AD9361_NOOS_DEVICE_AD9364) &&
        (cfg->two_rx_two_tx || (cfg->rx_channel != 0) ||
        (cfg->tx_channel != 0)))
    {
        return -ENOTSUP;
    }
    return 0;
}

/* Sets the levels of the pins ENABLE and TXNRX. In TDD, ENABLE starts a burst
   and TXNRX selects the direction. TXNRX must not change during a burst. */
static int
set_pins(bool rx, bool tx)
{
    int ret;

    if (set.cfg.tdd)
    {
        ret = ad9361_periph_setRxOn(false);
        k_msleep(PIN_DELAY_MS);
        ret = (ret != 0) ? ret : ad9361_periph_setTxOn(tx);
        k_msleep(PIN_DELAY_MS);
        ret = (ret != 0) ? ret : ad9361_periph_setRxOn(rx || tx);
    }
    else
    {
        ret = ad9361_periph_setRxOn(rx);
        ret = (ret != 0) ? ret : ad9361_periph_setTxOn(tx);
    }
    k_msleep(PIN_DELAY_MS);
    if (ret == 0)
    {
        rx_on = rx;
        tx_on = tx;
    }
    return ret;
}

/* Writes the manual gain of each channel to the RFIC. */
static int
write_gains(void)
{
    const gain_band_t *band = &gain_bands[phy->current_table];
    int ret = 0;

    for (uint8_t ch = 0; (ret == 0) && (ch < NUM_CH); ch++)
    {
        int32_t *gain = &set.cfg.rx_gain_db[ch];

        *gain = CLAMP(*gain, band->min_db, band->max_db);
        run.gain_pending[ch] = false;
        if (rx_enabled(&set.cfg, ch) &&
            (set.gain_mode[ch] == AD9361_IF_GAIN_MANUAL))
        {
            ret = ad9361_set_rx_rf_gain(phy, drv_ch(ch), *gain);
            /* The state of pins from the HDL is not known. */
            run.gain_pending[ch] = !rx_on && !set.hdl_pins;
        }
    }
    return ret;
}

/* In TDD, gives the control of the state back to the pins. A calibration of the
   driver leaves a bit set that holds the RFIC in RX or TX. */
static int
release_state(void)
{
    const uint32_t mask = FORCE_RX_ON | FORCE_TX_ON;
    int32_t val;
    int ret;

    if (!set.cfg.tdd)
    {
        return 0;
    }
    val = ad9361_spi_read(phy->spi, REG_ENSM_CONFIG_1);
    if ((val < 0) || !(val & mask))
    {
        return MIN(val, 0);
    }
    ret = ad9361_spi_write(phy->spi, REG_ENSM_CONFIG_1, val & ~mask);
    if ((ret == 0) && !set.hdl_pins && mmcm_locked())
    {
        ret = set_pins(rx_on, tx_on);
        ret = (ret != 0) ? ret : write_gains();
    }
    return ret;
}

static int
write_gain_mode(uint8_t ch)
{
    int ret = ad9361_set_rx_gain_control_mode(phy, drv_ch(ch),
        set.gain_mode[ch]);

    return (ret != 0) ? ret : write_gains();
}

static void
write_delays(void)
{
    phy->pdata->port_ctrl.rx_clk_data_delay =
        DATA_CLK_DELAY(set.delays.rx_clk) | RX_DATA_DELAY(set.delays.rx_data);
    phy->pdata->port_ctrl.tx_clk_data_delay =
        FB_CLK_DELAY(set.delays.tx_clk) | TX_DATA_DELAY(set.delays.tx_data);
    (void)ad9361_write_clock_data_delays(phy);
}

static void
read_delays(ad9361_if_delays_t *delays)
{
    int32_t rx = ad9361_spi_read(phy->spi, REG_RX_CLOCK_DATA_DELAY);
    int32_t tx = ad9361_spi_read(phy->spi, REG_TX_CLOCK_DATA_DELAY);

    if ((rx >= 0) && (tx >= 0))
    {
        delays->rx_clk = (rx >> 4) & 0xf;
        delays->rx_data = rx & 0xf;
        delays->tx_clk = (tx >> 4) & 0xf;
        delays->tx_data = tx & 0xf;
    }
}

static uint64_t
tx_lo_hz(void)
{
    uint64_t freq_hz = 0;

    (void)ad9361_get_tx_lo_freq(phy, &freq_hz);
    return freq_hz;
}

static uint64_t
rx_lo_hz(void)
{
    uint64_t freq_hz = 0;

    (void)ad9361_get_rx_lo_freq(phy, &freq_hz);
    return freq_hz;
}

static ad9361_if_cal_result_t
cal_result(bool ok)
{
    return ok ? AD9361_IF_CAL_OK : AD9361_IF_CAL_FAILED;
}

/* Reads the result bits of the TX calibration. */
static void
read_tx_cal(void)
{
    bool quad = true;
    bool leak = true;

    if (tx_enabled(&set.cfg, 0))
    {
        quad = quad && has_bits(REG_QUAD_CAL_STATUS_TX1, TX1_SSB_CONV);
        leak = leak && has_bits(REG_QUAD_CAL_STATUS_TX1, TX1_LO_CONV);
    }
    if (tx_enabled(&set.cfg, 1))
    {
        quad = quad && has_bits(REG_QUAD_CAL_STATUS_TX2, TX2_SSB_CONV);
        leak = leak && has_bits(REG_QUAD_CAL_STATUS_TX2, TX2_LO_CONV);
    }
    run.cal.tx_quad = cal_result(quad);
    run.cal.tx_lo_leak = cal_result(leak);
    run.cal.tx_quad_hz = tx_lo_hz();
}

/* Does the TX quadrature calibration. The TX LO must have power. */
static int
calibrate_tx(void)
{
    int ret = ad9361_do_calib(phy, TX_QUAD_CAL, -1);

    read_tx_cal();
    if (ret != 0)
    {
        run.cal.tx_quad = AD9361_IF_CAL_FAILED;
        run.cal.tx_lo_leak = AD9361_IF_CAL_FAILED;
    }
    else if ((run.cal.tx_quad != AD9361_IF_CAL_OK) ||
        (run.cal.tx_lo_leak != AD9361_IF_CAL_OK))
    {
        ret = -EIO;
    }
    return ret;
}

/* Does the TX quadrature calibration if the TX LO is too far from the
   frequency of the last calibration. */
static void
update_tx_cal(void)
{
    uint64_t now = tx_lo_hz();
    uint64_t last = run.cal.tx_quad_hz;
    uint64_t diff = (now > last) ? (now - last) : (last - now);

    if (!run.lo_off[1] && ((diff > phy->cal_threshold_freq) ||
        (run.cal.tx_quad == AD9361_IF_CAL_NOT_RUN)))
    {
        if (calibrate_tx() != 0)
        {
            LOG_WRN("The TX calibration failed at %llu Hz.", now);
        }
    }
}

/* Changes the sample rate and makes sure that the driver used it. */
static int
set_rate(uint32_t rate_hz)
{
    uint32_t actual = 0;
    int ret = ad9361_set_rx_sampling_freq(phy, rate_hz);

    if (ret == 0)
    {
        ret = ad9361_get_rx_sampling_freq(phy, &actual);
    }
    if ((ret == 0) && (abs((int32_t)(actual - rate_hz)) > RATE_TOL_HZ))
    {
        LOG_ERR("Sample rate is %u, not %u.", actual, rate_hz);
        ret = -EIO;
    }
    return ret;
}

/* Loads the FIR filters and turns them on. The sample rate is then
   AD9361_NOOS_DEFAULT_RATE_HZ, because the lowest rates are not possible
   without the FIR filters. */
static int
load_fir(const int16_t *coef)
{
    /* The structures are large. The mutex protects them. */
    static AD9361_RXFIRConfig rx_fir;
    static AD9361_TXFIRConfig tx_fir;
    int ret = 0;

    if (run.fir != NULL)
    {
        ret = set_rate(AD9361_NOOS_DEFAULT_RATE_HZ);
        ret = (ret != 0) ? ret : ad9361_set_trx_fir_en_dis(phy, 0);
        run.fir = NULL;
    }

    /* The sum of the coefficients is 65536. These gains give 0 dB. */
    rx_fir = (AD9361_RXFIRConfig){ .rx = 3, .rx_gain = -6, .rx_dec = 2,
        .rx_coef_size = FIR_LTE_NUM_TAPS };
    tx_fir = (AD9361_TXFIRConfig){ .tx = 3, .tx_gain = 0, .tx_int = 2,
        .tx_coef_size = FIR_LTE_NUM_TAPS };
    memcpy(rx_fir.rx_coef, coef, sizeof(rx_fir.rx_coef));
    memcpy(tx_fir.tx_coef, coef, sizeof(tx_fir.tx_coef));

    ret = (ret != 0) ? ret : ad9361_set_rx_fir_config(phy, rx_fir);
    ret = (ret != 0) ? ret : ad9361_set_tx_fir_config(phy, tx_fir);
    ret = (ret != 0) ? ret : ad9361_set_trx_fir_en_dis(phy, 1);
    if (ret == 0)
    {
        run.fir = coef;
    }
    return ret;
}

/* Changes the clocks and the filters. Each step calibrates the filters and the
   transmitter. */
static int
change_bandwidth(const bw_mode_t *mode)
{
    uint32_t rate = 0;
    int ret = 0;

    if (run.fir != mode->fir)
    {
        ret = load_fir(mode->fir);
    }
    ret = (ret != 0) ? ret : ad9361_get_rx_sampling_freq(phy, &rate);
    if (ret != 0)
    {
        return ret;
    }

    /* The bandwidth is never more than the sample rate. */
    if (mode->rate_hz > rate)
    {
        ret = set_rate(mode->rate_hz);
        ret = (ret != 0) ? ret : ad9361_update_rf_bandwidth(phy,
            mode->bandwidth_hz, mode->bandwidth_hz);
    }
    else
    {
        ret = ad9361_update_rf_bandwidth(phy, mode->bandwidth_hz,
            mode->bandwidth_hz);
        ret = (ret != 0) ? ret : set_rate(mode->rate_hz);
    }
    return (ret != 0) ? ret : noos_checkPlls(phy);
}

/* Sets the bandwidth mode. DataClk changes, thus the MMCM is in reset. */
static int
set_bandwidth(ad9361_if_bw_t mode)
{
    bool rx_before = rx_on;
    bool tx_before = tx_on;
    bool locked = false;
    int ret = 0;
    int ret2;

    /* The pins change only while the MMCM is locked. */
    if (tx_on && !set.hdl_pins)
    {
        ret = set_pins(rx_on, false);
    }
    ret = (ret != 0) ? ret : ad9361_periph_setMmcmReset(true);
    if (ret != 0)
    {
        return ret;
    }

    /* The TX calibration needs the TX LO. */
    if (run.lo_off[1])
    {
        (void)ad9361_tx_lo_powerdown(phy, 0);
    }
    ret = change_bandwidth(&bw_modes[mode]);
    if (run.lo_off[1])
    {
        (void)ad9361_tx_lo_powerdown(phy, 1);
    }

    run.cal.rx_filter = cal_result(ret == 0);
    run.cal.tx_filter = cal_result(ret == 0);
    read_tx_cal();
    if (ret == 0)
    {
        set.cfg.bandwidth = mode;
    }

    ret2 = noos_startMmcm(&locked);
    if ((ret2 == 0) && locked && !set.hdl_pins)
    {
        ret2 = set_pins(rx_before, tx_before && (ret == 0));
    }
    ret2 = (ret2 != 0) ? ret2 : write_gains();
    return (ret != 0) ? ret : ret2;
}

/* Turns TX off, and holds the RFIC in reset. */
static void
stop_rfic(void)
{
    if (phy == NULL)
    {
        return;
    }
    if (mmcm_locked())
    {
        (void)ad9361_periph_setTrxExtCtrl(false);
        (void)set_pins(false, false);
    }
    (void)ad9361_remove(phy);
    phy = NULL;
    noos_stopChip();
}

/* Writes the settings that noos_start() does not know. */
static int
write_settings(void)
{
    ad9361_if_bw_t mode = set.cfg.bandwidth;
    int32_t temp;
    int ret;

    /* The first temperature after the start is not correct. */
    (void)ad9361_get_temperature(phy, &temp);

    if (!set.have_board_values)
    {
        read_delays(&set.delays);
        set.rx_port = phy->pdata->rf_rx_input_sel;
        set.tx_port = phy->pdata->rf_tx_output_sel;
        set.have_board_values = true;
    }

    /* The driver ignores a new TX calibration here. This layer does it. */
    phy->auto_cal_en = false;
    ret = set_bandwidth(mode);

    write_delays();
    ret = (ret != 0) ? ret : ad9361_set_rx_rf_port_input(phy, set.rx_port);
    ret = (ret != 0) ? ret : ad9361_set_tx_rf_port_output(phy, set.tx_port);
    for (uint8_t ch = 0; (ret == 0) && (ch < NUM_CH); ch++)
    {
        if (rx_enabled(&set.cfg, ch))
        {
            ret = write_gain_mode(ch);
        }
        if ((ret == 0) && tx_enabled(&set.cfg, ch))
        {
            ret = ad9361_set_tx_attenuation(phy, drv_ch(ch),
                set.cfg.tx_atten_mdb[ch]);
        }
    }
    if ((ret == 0) && set.hdl_pins)
    {
        ret = ad9361_periph_setTrxExtCtrl(true);
    }
    return (ret != 0) ? ret : release_state();
}

/* Starts the RFIC with the settings of set.cfg. */
static int
start_rfic(void)
{
    int ret;

    memset(&run, 0, sizeof(run));
    ret = noos_start(&set.cfg, &phy);
    if (ret != 0)
    {
        return ret;
    }

    /* The start completes only if these calibrations complete. */
    run.cal.bb_dc = AD9361_IF_CAL_OK;
    run.cal.rf_dc = AD9361_IF_CAL_OK;
    run.cal.rf_dc_hz = rx_lo_hz();

    /* Without the lock, the pins keep their levels. */
    if (mmcm_locked())
    {
        rx_on = true;
        tx_on = false;
    }

    ret = write_settings();
    if ((ret == 0) && (ad9361_noos_getSpiErrors() != 0))
    {
        ret = -EIO;
    }
    if (ret != 0)
    {
        LOG_ERR("The settings failed (%d).", ret);
        stop_rfic();
    }
    return ret;
}

/* Finds the entry of the gain table with a gain. The table is in ascending
   order. */
static uint32_t
find_gain(const struct gain_table_info *info, int32_t gain_db)
{
    uint32_t idx = 0;

    while ((idx < info->max_index - 1U) && (info->abs_gain_tbl[idx] < gain_db))
    {
        idx++;
    }
    return idx;
}

/* Reads the gain of a channel and divides it into the stages. */
static void
read_gain(uint8_t ch, ad9361_if_gain_t *gain)
{
    const struct gain_table_info *info = &phy->gt_info[phy->current_table];
    const gain_band_t *band = &gain_bands[phy->current_table];
    const uint8_t *entry;
    int32_t idx;

    if (run.gain_pending[ch])
    {
        idx = find_gain(info, set.cfg.rx_gain_db[ch]);
    }
    else
    {
        idx = ad9361_spi_read(phy->spi, (ch == 0) ? REG_GAIN_RX1 :
            REG_GAIN_RX2);
        idx = CLAMP(idx & RX_FULL_TBL_IDX_MASK, 0, info->max_index - 1);
    }

    /* Byte 0: LNA (bits 6..5) and mixer (4..0). Byte 1: TIA (5) and low-pass
       filter (4..0). Byte 2: digital gain (4..0). */
    entry = info->tab[idx];
    gain->lna_db = band->lna[(entry[0] >> 5) & 0x3];
    gain->mixer_db = band->mixer[entry[0] & 0xf];
    gain->tia_db = tia_gain[(entry[1] >> 5) & 0x1];
    gain->lpf_db = entry[1] & 0x1f;
    gain->digital_db = entry[2] & 0x1f;
    gain->total_db = gain->lna_db + gain->mixer_db + gain->tia_db +
        gain->lpf_db + gain->digital_db;
}

static void
read_channels(ad9361_if_status_t *status)
{
    for (uint8_t ch = 0; ch < NUM_CH; ch++)
    {
        ad9361_if_rx_ch_t *rx = &status->rx_ch[ch];
        ad9361_if_tx_ch_t *tx = &status->tx_ch[ch];

        if (rx_enabled(&set.cfg, ch))
        {
            struct rf_rssi rssi = {0};

            rx->enabled = true;
            rx->lmt_high = has_bits(REG_OVRG_SIGS_RX1 + ch, LARGE_LMT_OL);
            rx->adc_high = has_bits(REG_OVRG_SIGS_RX1 + ch, LARGE_ADC_OL);
            rx->gain_mode = set.gain_mode[ch];
            rx->gain_pending = run.gain_pending[ch];
            read_gain(ch, &rx->gain);
            if ((ad9361_get_rx_rssi(phy, drv_ch(ch), &rssi) == 0) &&
                (rssi.multiplier != 0))
            {
                rx->rssi_mdb = -(int32_t)(rssi.symbol * 1000 /
                    rssi.multiplier);
            }
        }
        if (tx_enabled(&set.cfg, ch))
        {
            tx->enabled = true;
            (void)ad9361_get_tx_attenuation(phy, drv_ch(ch), &tx->atten_mdb);
        }
    }
}

static void
read_status(ad9361_if_status_t *status)
{
    const gain_band_t *band = &gain_bands[phy->current_table];
    int32_t state = ad9361_spi_read(phy->spi, REG_STATE);

    status->running = true;
    status->two_rx_two_tx = set.cfg.two_rx_two_tx;
    status->tdd = set.cfg.tdd;
    status->hdl_pins = set.hdl_pins;
    status->ensm_state = (state >= 0) ? (state & 0xf) : 0;
    status->bbpll_locked = has_bits(REG_CH_1_OVERFLOW, BBPLL_LOCK);
    status->mmcm_locked = mmcm_locked();
    status->ref_clk_hz = phy->clk_refin->rate;
    status->bandwidth = set.cfg.bandwidth;
    (void)ad9361_get_rx_rf_bandwidth(phy, &status->bandwidth_hz);
    (void)ad9361_get_rx_sampling_freq(phy, &status->sample_rate_hz);
    (void)ad9361_get_temperature(phy, &status->temperature_mdegc);
    status->loopback = run.loopback;
    status->gain_min_db = band->min_db;
    status->gain_max_db = band->max_db;

    status->rx = (ad9361_if_path_t){
        .on = rx_on,
        .pll_locked = has_bits(REG_RX_CP_OVERRANGE_VCO_LOCK, VCO_LOCK),
        .lo_hz = rx_lo_hz(),
        .lo_power = !run.lo_off[0],
        .port = set.rx_port,
        .test = run.test[0],
    };
    status->tx = (ad9361_if_path_t){
        .on = tx_on,
        .pll_locked = has_bits(REG_TX_CP_OVERRANGE_VCO_LOCK, VCO_LOCK),
        .lo_hz = tx_lo_hz(),
        .lo_power = !run.lo_off[1],
        .port = set.tx_port,
        .test = run.test[1],
    };
    read_channels(status);

    run.cal.rx_cp = cal_result(has_bits(REG_RX_CAL_STATUS, CP_CAL_VALID));
    run.cal.tx_cp = cal_result(has_bits(REG_TX_CAL_STATUS, CP_CAL_VALID));
    status->cal = run.cal;
    status->spi_errors = ad9361_noos_getSpiErrors();
}

/* Turns RX or TX on or off. */
static int
set_path_on(bool tx, bool on)
{
    bool new_rx = tx ? rx_on : on;
    bool new_tx = tx ? on : tx_on;
    int ret;

    if (set.hdl_pins || !mmcm_locked())
    {
        return -EPERM;
    }
    /* In TDD, the last path that turns on operates. */
    if (set.cfg.tdd && on)
    {
        new_rx = !tx;
        new_tx = tx;
    }
    ret = set_pins(new_rx, new_tx);
    return (ret != 0) ? ret : write_gains();
}

/******************************************************************************
    [docimport ad9361_if_init]
*//**
    @brief Initializes the FPGA peripheral of the RFIC. This layer then owns the
    peripheral: do not call the functions of ad9361_periph. Call this function
    before the other functions.
    @param[in] reg  Initialized fpga_reg_t object of the peripheral. The object
    must stay valid.
    @return 0 on success. -EINVAL if reg is not valid. -EBUSY if the RFIC
    operates. Other negative errno from the peripheral.
******************************************************************************/
int
ad9361_if_init(fpga_reg_t *reg)
{
    int ret = -EBUSY;

    k_mutex_lock(&lock, K_FOREVER);
    if (phy == NULL)
    {
        ret = ad9361_periph_init(reg);
        have_periph = (ret == 0);
    }
    k_mutex_unlock(&lock);
    return ret;
}

/******************************************************************************
    [docimport ad9361_if_configure]
*//**
    @brief Resets the RFIC and configures it. RX turns on and TX turns off. The
    gain modes, the RF ports, the data delays, and the pin source stay. The
    test signals and the loopback turn off. The start interrupts RX for
    approximately 0.35 s. To change one setting without a restart, use its
    function, for example ad9361_if_setRxLo().
    @param[in] cfg  Settings. The function replaces all settings.
    @return 0 on success. -EINVAL if a setting is out of range, -ENOTSUP if the
    device does not have the channel. After these two errors, the RFIC does not
    change. -ENODEV if ad9361_if_init() is not complete. Other negative errno if
    the start fails. The RFIC is then stopped.
******************************************************************************/
int
ad9361_if_configure(const ad9361_if_cfg_t *cfg)
{
    bool first = !set.have_board_values;
    int ret;

    if (cfg == NULL)
    {
        return -EINVAL;
    }
    ret = check_cfg(cfg);
    if (ret != 0)
    {
        return ret;
    }

    k_mutex_lock(&lock, K_FOREVER);
    if (!have_periph)
    {
        k_mutex_unlock(&lock);
        return -ENODEV;
    }
    stop_rfic();
    if (first)
    {
        set.cfg = *cfg;
        ret = start_rfic();
    }
    else
    {
        ad9361_if_cfg_t last = set.cfg;

        set.cfg = *cfg;
        ret = start_rfic();
        if (ret != 0)
        {
            set.cfg = last;
        }
    }
    k_mutex_unlock(&lock);
    return ret;
}

/******************************************************************************
    [docimport ad9361_if_stop]
*//**
    @brief Turns TX off, and holds the RFIC in reset.
    @return 0 on success. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_stop(void)
{
    int ret = begin();

    if (ret == 0)
    {
        stop_rfic();
        k_mutex_unlock(&lock);
    }
    return ret;
}

/******************************************************************************
    [docimport ad9361_if_getCfg]
*//**
    @brief Gets the present settings. While the RFIC is stopped, the function
    gives the last settings.
    @param[out] cfg  Settings.
******************************************************************************/
void
ad9361_if_getCfg(ad9361_if_cfg_t *cfg)
{
    k_mutex_lock(&lock, K_FOREVER);
    *cfg = set.cfg;
    k_mutex_unlock(&lock);
}

/******************************************************************************
    [docimport ad9361_if_getStatus]
*//**
    @brief Reads the status of the RFIC.
    @param[out] status  Status. While running is false, the other values are 0.
    @return 0 on success, also while the RFIC is stopped. -EIO if an SPI
    transfer fails.
******************************************************************************/
int
ad9361_if_getStatus(ad9361_if_status_t *status)
{
    int ret;

    memset(status, 0, sizeof(*status));
    ret = begin();
    if (ret != 0)
    {
        return 0;
    }
    read_status(status);
    return end(0);
}

/******************************************************************************
    [docimport ad9361_if_setRxOn]
*//**
    @brief Turns the receiver on or off. In TDD, RX on turns TX off.
    @param[in] on  true: on. false: off.
    @return 0 on success. -EPERM if the MMCM is not locked or the HDL controls
    the pins. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setRxOn(bool on)
{
    int ret = begin();

    return (ret != 0) ? ret : end(set_path_on(false, on));
}

/******************************************************************************
    [docimport ad9361_if_setTxOn]
*//**
    @brief Turns the transmitter on or off. In TDD, TX on turns RX off.
    @param[in] on  true: on. false: off.
    @return 0 on success. -EPERM if the MMCM is not locked or the HDL controls
    the pins. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setTxOn(bool on)
{
    int ret = begin();

    return (ret != 0) ? ret : end(set_path_on(true, on));
}

/******************************************************************************
    [docimport ad9361_if_setHdlPins]
*//**
    @brief Selects the source of the ENABLE and TXNRX pins of the RFIC.
    @param[in] hdl  true: the HDL ports. false: ad9361_if_setRxOn() and
    ad9361_if_setTxOn(). TX is then off.
    @return 0 on success. -EPERM if the MMCM is not locked. -ENODEV if the RFIC
    is stopped.
******************************************************************************/
int
ad9361_if_setHdlPins(bool hdl)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    if (!mmcm_locked())
    {
        return end(-EPERM);
    }
    if (hdl != set.hdl_pins)
    {
        /* The bits of the register keep RX, and turn TX off. */
        ret = set_pins(rx_on, false);
        ret = (ret != 0) ? ret : ad9361_periph_setTrxExtCtrl(hdl);
        if (ret == 0)
        {
            set.hdl_pins = hdl;
            k_msleep(PIN_DELAY_MS);
            ret = write_gains();
        }
    }
    return end(ret);
}

/******************************************************************************
    [docimport ad9361_if_setRxLo]
*//**
    @brief Sets the RX LO frequency. If the gain range at the new frequency does
    not contain the RX gain, the function uses the nearest gain.
    @param[in] freq_hz  LO frequency.
    @param[out] actual_hz  LO frequency of the RFIC.
    @return 0 on success. -EINVAL if the frequency is out of range. -EIO if the
    PLL does not lock. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setRxLo(uint64_t freq_hz, uint64_t *actual_hz)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    if (!lo_ok(false, freq_hz))
    {
        return end(-EINVAL);
    }
    ret = ad9361_set_rx_lo_freq(phy, freq_hz);
    ret = (ret != 0) ? ret : write_gains();
    if ((ret == 0) && !has_bits(REG_RX_CP_OVERRANGE_VCO_LOCK, VCO_LOCK))
    {
        ret = -EIO;
    }
    *actual_hz = rx_lo_hz();
    set.cfg.rx_lo_hz = freq_hz;
    return end(ret);
}

/******************************************************************************
    [docimport ad9361_if_setTxLo]
*//**
    @brief Sets the TX LO frequency. If the last TX quadrature calibration was
    more than 100 MHz away, the function does the calibration again. The status
    shows the result.
    @param[in] freq_hz  LO frequency.
    @param[out] actual_hz  LO frequency of the RFIC.
    @return 0 on success. -EINVAL if the frequency is out of range. -EIO if the
    PLL does not lock. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setTxLo(uint64_t freq_hz, uint64_t *actual_hz)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    if (!lo_ok(true, freq_hz))
    {
        return end(-EINVAL);
    }
    ret = ad9361_set_tx_lo_freq(phy, freq_hz);
    if ((ret == 0) && !has_bits(REG_TX_CP_OVERRANGE_VCO_LOCK, VCO_LOCK))
    {
        ret = -EIO;
    }
    if (ret == 0)
    {
        update_tx_cal();
    }
    *actual_hz = tx_lo_hz();
    set.cfg.tx_lo_hz = freq_hz;
    return end(ret);
}

/******************************************************************************
    [docimport ad9361_if_setLoPower]
*//**
    @brief Turns the power of an LO on or off.
    @param[in] tx  true: TX LO. false: RX LO.
    @param[in] on  true: on. false: off.
    @return 0 on success. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setLoPower(bool tx, bool on)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    ret = tx ? ad9361_tx_lo_powerdown(phy, !on) :
        ad9361_rx_lo_powerdown(phy, !on);
    if (ret == 0)
    {
        run.lo_off[tx] = !on;
        if (tx && on)
        {
            update_tx_cal();
        }
    }
    return end(ret);
}

/******************************************************************************
    [docimport ad9361_if_setRxGain]
*//**
    @brief Sets the RX gain.
    @param[in] ch  Channel: 0 = RX1, 1 = RX2.
    @param[in] gain_db  Gain.
    @param[out] pending  true if the RFIC uses the gain when RX turns on.
    @return 0 on success. -EINVAL if the gain is out of range or the channel is
    not in use. -EOPNOTSUPP if the gain mode is not manual. -ENODEV if the RFIC
    is stopped.
******************************************************************************/
int
ad9361_if_setRxGain(uint8_t ch, int32_t gain_db, bool *pending)
{
    int ret = begin();
    int32_t last;

    if (ret != 0)
    {
        return ret;
    }
    if ((ch >= NUM_CH) || !rx_enabled(&set.cfg, ch) ||
        !IN_RANGE(gain_db, gain_bands[phy->current_table].min_db,
            gain_bands[phy->current_table].max_db))
    {
        return end(-EINVAL);
    }
    if (set.gain_mode[ch] != AD9361_IF_GAIN_MANUAL)
    {
        return end(-EOPNOTSUPP);
    }
    last = set.cfg.rx_gain_db[ch];
    set.cfg.rx_gain_db[ch] = gain_db;
    ret = write_gains();
    if (ret != 0)
    {
        set.cfg.rx_gain_db[ch] = last;
    }
    *pending = run.gain_pending[ch];
    return end(ret);
}

/******************************************************************************
    [docimport ad9361_if_setRxGainMode]
*//**
    @brief Sets the RX gain mode. The manual mode uses the last manual gain.
    @param[in] ch  Channel: 0 = RX1, 1 = RX2.
    @param[in] mode  Gain mode.
    @return 0 on success. -EINVAL if the mode is incorrect or the channel is not
    in use. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setRxGainMode(uint8_t ch, ad9361_if_gain_mode_t mode)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    if ((ch >= NUM_CH) || !rx_enabled(&set.cfg, ch) ||
        ((uint32_t)mode >= AD9361_IF_GAIN_NUM))
    {
        return end(-EINVAL);
    }
    set.gain_mode[ch] = mode;
    return end(write_gain_mode(ch));
}

/******************************************************************************
    [docimport ad9361_if_clearOverRange]
*//**
    @brief Clears the over-range flags of an RX channel. A flag comes back
    immediately if the overload continues.
    @param[in] ch  Channel: 0 = RX1, 1 = RX2.
    @return 0 on success. -EINVAL if the channel is not in use. -EIO if an SPI
    transfer fails. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_clearOverRange(uint8_t ch)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    if ((ch >= NUM_CH) || !rx_enabled(&set.cfg, ch))
    {
        return end(-EINVAL);
    }
    ret = ad9361_periph_resetPeakDetectors(ch == 0, ch == 1);
    return end((ret != 0) ? -EIO : 0);
}

/* Reads the flags of the channels in use from the pins. */
static int
read_over_range(ad9361_if_overrange_t *flags)
{
    ad9361_periph_overrange_t pins;
    bool rx1 = rx_enabled(&set.cfg, 0);
    bool rx2 = rx_enabled(&set.cfg, 1);

    if (set.cfg.ctrl_out_pointer != AD9361_IF_CTRL_OUT_OVERRANGE)
    {
        return -ENOTSUP;
    }
    if (ad9361_periph_getOverRange(&pins, false) != 0)
    {
        return -EIO;
    }
    flags->lmt_high[0] = rx1 && pins.rx1_lmt_high;
    flags->adc_high[0] = rx1 && pins.rx1_adc_high;
    flags->lmt_high[1] = rx2 && pins.rx2_lmt_high;
    flags->adc_high[1] = rx2 && pins.rx2_adc_high;
    return 0;
}

/******************************************************************************
    [docimport ad9361_if_getOverRange]
*//**
    @brief Reads the over-range flags from the CtrlOut pins of the RFIC. This is
    faster than ad9361_if_getStatus(): without the clear, it uses no SPI and
    does not wait for the other functions of this layer, for example a
    calibration. Do not call it from an ISR.
    @param[out] flags  Flags. A channel that is not in use has no flags. Does
    not change if the read fails.
    @param[in] clear  true: clear the flags of each channel that has a flag. The
    function then waits for the other functions. If only the clear fails, flags
    has the values of the read.
    @return 0 on success. -ENOTSUP if ctrl_out_pointer is not
    AD9361_IF_CTRL_OUT_OVERRANGE. -EIO if a transfer fails. -ENODEV if the RFIC
    is stopped.
    @note The function does not find a change of the register 0x035 with
    ad9361_if_writeReg().
******************************************************************************/
int
ad9361_if_getOverRange(ad9361_if_overrange_t *flags, bool clear)
{
    bool rx1, rx2;
    int ret;

    if (flags == NULL)
    {
        return -EINVAL;
    }
    if (!clear)
    {
        /* No lock: phy is NULL during a start or a stop. */
        return (phy == NULL) ? -ENODEV : read_over_range(flags);
    }

    ret = begin();
    if (ret != 0)
    {
        return ret;
    }
    ret = read_over_range(flags);
    if (ret == 0)
    {
        rx1 = flags->lmt_high[0] || flags->adc_high[0];
        rx2 = flags->lmt_high[1] || flags->adc_high[1];
        if ((rx1 || rx2) && (ad9361_periph_resetPeakDetectors(rx1, rx2) != 0))
        {
            ret = -EIO;
        }
    }
    return end(ret);
}

/******************************************************************************
    [docimport ad9361_if_setTxAtten]
*//**
    @brief Sets the TX attenuation.
    @param[in] ch  Channel: 0 = TX1, 1 = TX2.
    @param[in] atten_mdb  Attenuation, 0 to 89750. The function rounds it to a
    multiple of 250.
    @param[out] actual_mdb  Attenuation of the RFIC.
    @return 0 on success. -EINVAL if the attenuation is out of range or the
    channel is not in use. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setTxAtten(uint8_t ch, uint32_t atten_mdb, uint32_t *actual_mdb)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    if ((ch >= NUM_CH) || !tx_enabled(&set.cfg, ch) ||
        (atten_mdb > ATTEN_MAX_MDB))
    {
        return end(-EINVAL);
    }
    atten_mdb = (atten_mdb + ATTEN_STEP_MDB / 2) / ATTEN_STEP_MDB *
        ATTEN_STEP_MDB;
    ret = ad9361_set_tx_attenuation(phy, drv_ch(ch), atten_mdb);
    ret = (ret != 0) ? ret : ad9361_get_tx_attenuation(phy, drv_ch(ch),
        actual_mdb);
    if (ret == 0)
    {
        set.cfg.tx_atten_mdb[ch] = *actual_mdb;
    }
    return end(ret);
}

/******************************************************************************
    [docimport ad9361_if_setRxPort]
*//**
    @brief Sets the RX port of the two channels.
    @param[in] port  Port number of the driver, 0 to 11. 0 = A balanced.
    @return 0 on success. -EINVAL if the port is out of range. -ENODEV if the
    RFIC is stopped.
******************************************************************************/
int
ad9361_if_setRxPort(uint32_t port)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    if (port > PORT_RX_MAX)
    {
        return end(-EINVAL);
    }
    ret = ad9361_set_rx_rf_port_input(phy, port);
    if (ret == 0)
    {
        set.rx_port = port;
    }
    return end(ret);
}

/******************************************************************************
    [docimport ad9361_if_setTxPort]
*//**
    @brief Sets the TX port of the two channels.
    @param[in] port  0 = A, 1 = B.
    @return 0 on success. -EINVAL if the port is out of range. -ENODEV if the
    RFIC is stopped.
******************************************************************************/
int
ad9361_if_setTxPort(uint32_t port)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    if (port > PORT_TX_MAX)
    {
        return end(-EINVAL);
    }
    ret = ad9361_set_tx_rf_port_output(phy, port);
    if (ret == 0)
    {
        set.tx_port = port;
    }
    return end(ret);
}

/******************************************************************************
    [docimport ad9361_if_setBandwidth]
*//**
    @brief Sets the bandwidth mode: the sample rate, the clocks, the FIR filters,
    and the analog bandwidth of RX and TX. TX is off during the change. TX stays
    off if the MMCM does not lock with the new rate.
    @param[in] mode  Bandwidth mode.
    @return 0 on success. -EINVAL if the mode is incorrect. -ENODEV if the RFIC
    is stopped. Other negative errno from the driver.
******************************************************************************/
int
ad9361_if_setBandwidth(ad9361_if_bw_t mode)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    return end(bw_ok(mode) ? set_bandwidth(mode) : -EINVAL);
}

/******************************************************************************
    [docimport ad9361_if_calibrate]
*//**
    @brief Does a calibration.
    @param[in] cal  Calibration.
    @return 0 on success. -EINVAL if cal is incorrect. -EPERM if the LO has no
    power. -EIO if the calibration fails. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_calibrate(ad9361_if_cal_t cal)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    switch (cal)
    {
        case AD9361_IF_CAL_TX_QUAD:
            ret = run.lo_off[1] ? -EPERM : calibrate_tx();
            break;
        case AD9361_IF_CAL_RF_DC:
            if (run.lo_off[0])
            {
                ret = -EPERM;
                break;
            }
            ret = ad9361_do_calib(phy, RFDC_CAL, 0);
            run.cal.rf_dc = cal_result(ret == 0);
            run.cal.rf_dc_hz = rx_lo_hz();
            ret = (ret != 0) ? -EIO : 0;
            break;
        default:
            ret = -EINVAL;
            break;
    }
    return end(ret);
}

/******************************************************************************
    [docimport ad9361_if_setTestSignal]
*//**
    @brief Replaces the RX or TX samples with a test signal. A test signal of one
    path turns off the test signal of the other path.
    @param[in] tx  true: TX path. false: RX path.
    @param[in,out] test  Test signal. The function writes the actual values.
    @return 0 on success. -EINVAL if a value is out of range. -ENODEV if the
    RFIC is stopped.
******************************************************************************/
int
ad9361_if_setTestSignal(bool tx, ad9361_if_test_t *test)
{
    enum ad9361_bist_mode mode = tx ? BIST_INJ_TX : BIST_INJ_RX;
    uint32_t rate = 0;
    uint32_t step;
    uint32_t num;
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }

    switch (test->signal)
    {
        case AD9361_IF_TEST_OFF:
            /* The other path can have a test signal. */
            if (run.test[tx] != AD9361_IF_TEST_OFF)
            {
                ret = ad9361_bist_prbs(phy, BIST_DISABLE);
            }
            break;
        case AD9361_IF_TEST_PRBS:
            ret = ad9361_bist_prbs(phy, mode);
            break;
        case AD9361_IF_TEST_TONE:
            (void)ad9361_get_rx_sampling_freq(phy, &rate);
            step = rate / TONE_DIVIDER;
            num = MAX((test->tone_freq_hz + step / 2) / step, 1);
            if ((num > TONE_NUM) || (test->tone_level_db > 0) ||
                (test->tone_level_db <= -TONE_STEP_DB * TONE_NUM) ||
                (test->tone_level_db % TONE_STEP_DB != 0))
            {
                return end(-EINVAL);
            }
            test->tone_freq_hz = num * step;
            ret = ad9361_bist_tone(phy, mode, test->tone_freq_hz,
                -test->tone_level_db, 0);
            break;
        default:
            return end(-EINVAL);
    }
    if (test->signal != AD9361_IF_TEST_TONE)
    {
        test->tone_freq_hz = 0;
        test->tone_level_db = 0;
    }
    if (ret == 0)
    {
        if (test->signal != AD9361_IF_TEST_OFF)
        {
            run.test[!tx] = AD9361_IF_TEST_OFF;
        }
        run.test[tx] = test->signal;
    }
    return end(ret);
}

/******************************************************************************
    [docimport ad9361_if_setLoopback]
*//**
    @brief Connects the TX data to the RX data in the RFIC.
    @param[in] on  true: on. false: off.
    @return 0 on success. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setLoopback(bool on)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    ret = ad9361_bist_loopback(phy, on ? 1 : 0);
    if (ret == 0)
    {
        run.loopback = on;
    }
    return end(ret);
}

/******************************************************************************
    [docimport ad9361_if_setDelays]
*//**
    @brief Sets the delays of the data port.
    @param[in] delays  Delays, 0 to 15.
    @return 0 on success. -EINVAL if a delay is out of range. -ENODEV if the
    RFIC is stopped.
******************************************************************************/
int
ad9361_if_setDelays(const ad9361_if_delays_t *delays)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    if ((delays->rx_clk > DELAY_MAX) || (delays->rx_data > DELAY_MAX) ||
        (delays->tx_clk > DELAY_MAX) || (delays->tx_data > DELAY_MAX))
    {
        return end(-EINVAL);
    }
    set.delays = *delays;
    write_delays();
    return end(0);
}

/******************************************************************************
    [docimport ad9361_if_getDelays]
*//**
    @brief Reads the delays of the data port.
    @param[out] delays  Delays.
    @return 0 on success. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_getDelays(ad9361_if_delays_t *delays)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    read_delays(delays);
    return end(0);
}

/******************************************************************************
    [docimport ad9361_if_readRegs]
*//**
    @brief Reads consecutive registers of the RFIC.
    @param[in] addr  First address, 0 to 0x3ff.
    @param[out] data  Values.
    @param[in] num  Number of registers.
    @return 0 on success. -EINVAL if an address is out of range. -EIO if an SPI
    transfer fails. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_readRegs(uint32_t addr, uint8_t *data, uint32_t num)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    if ((addr >= NUM_REGS) || (num > NUM_REGS - addr))
    {
        return end(-EINVAL);
    }
    for (uint32_t i = 0; (ret >= 0) && (i < num); i++)
    {
        ret = ad9361_spi_read(phy->spi, addr + i);
        data[i] = (ret >= 0) ? ret : 0;
    }
    return end(ret);
}

/******************************************************************************
    [docimport ad9361_if_writeReg]
*//**
    @brief Writes one register of the RFIC and reads it back. The driver does not
    know about the change. ad9361_if_configure() removes it.
    @param[in] addr  Address, 0 to 0x3ff.
    @param[in] value  New value.
    @param[out] actual  Value that the register returns.
    @return 0 on success. -EINVAL if the address is out of range. -EIO if an SPI
    transfer fails. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_writeReg(uint32_t addr, uint8_t value, uint8_t *actual)
{
    int ret = begin();

    if (ret != 0)
    {
        return ret;
    }
    if (addr >= NUM_REGS)
    {
        return end(-EINVAL);
    }
    ret = ad9361_spi_write(phy->spi, addr, value);
    if (ret >= 0)
    {
        ret = ad9361_spi_read(phy->spi, addr);
        *actual = (ret >= 0) ? ret : 0;
    }
    return end(ret);
}
