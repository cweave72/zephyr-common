/*******************************************************************************
 *  @file: test_if.c
 *
 *  @brief: Tests for ad9361_if.
*******************************************************************************/
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include "ad9361_noos.h"
#include "ad9361_if.h"
#include "rfic_model.h"

#define ATTEN_TEST      20000
/* Resolution of the LO PLLs. */
#define LO_TOL_HZ       10

/* RFIC registers. */
#define CTRL_OUT_POINTER    0x035
#define CTRL_OUT_ENABLE     0x036
#define PD_RESET            0x107

static const ad9361_if_cfg_t default_cfg = {
    .bandwidth    = AD9361_IF_BW_20M,
    .rx_lo_hz     = 915000000,
    .tx_lo_hz     = 1000000000,
    .rx_gain_db   = {30, 30},
    .tx_atten_mdb = {ATTEN_TEST, ATTEN_TEST},
};

static ad9361_if_cfg_t cfg;
static ad9361_if_status_t st;

static void
get_status(void)
{
    zassert_ok(ad9361_if_getStatus(&st));
}

/* Removes the settings of the last test. */
static void
before_each(void *fixture)
{
    ARG_UNUSED(fixture);

    ad9361_if_stop();
    model_init();
    model_init_if();
    cfg = default_cfg;
    zassert_ok(ad9361_if_configure(&cfg));
    zassert_ok(ad9361_if_setHdlPins(false));
    zassert_ok(ad9361_if_setRxPort(0));
    zassert_ok(ad9361_if_setTxPort(0));
    zassert_ok(ad9361_if_setRxGainMode(0, AD9361_IF_GAIN_MANUAL));
}

static void
after_all(void *fixture)
{
    ARG_UNUSED(fixture);

    ad9361_if_stop();
}

ZTEST_SUITE(ad9361_if, NULL, NULL, before_each, NULL, after_all);

/* Fails if the device has only one channel. Returns true if it has two. */
static bool
start_2r2t(void)
{
    cfg.two_rx_two_tx = true;
    if (IS_ENABLED(CONFIG_AD9361_NOOS_DEVICE_AD9364))
    {
        zassert_equal(ad9361_if_configure(&cfg), -ENOTSUP);
        return false;
    }
    zassert_ok(ad9361_if_configure(&cfg));
    return true;
}

ZTEST(ad9361_if, test_status)
{
    get_status();
    zassert_true(st.running);
    zassert_false(st.two_rx_two_tx);
    zassert_false(st.tdd);
    zassert_equal(st.ensm_state, 0xa);
    zassert_true(st.bbpll_locked);
    zassert_true(st.mmcm_locked);
    zassert_equal(st.ref_clk_hz, 40000000);
    zassert_equal(st.bandwidth, AD9361_IF_BW_20M);
    zassert_equal(st.bandwidth_hz, 20000000);
    zassert_within(st.sample_rate_hz, 30720000, 10);
    zassert_equal(st.spi_errors, 0);

    zassert_true(st.rx.on);
    zassert_true(st.rx.pll_locked);
    zassert_true(st.rx.lo_power);
    zassert_within(st.rx.lo_hz, cfg.rx_lo_hz, LO_TOL_HZ);
    zassert_false(st.tx.on);
    zassert_within(st.tx.lo_hz, cfg.tx_lo_hz, LO_TOL_HZ);
    zassert_equal(st.gain_min_db, -1);
    zassert_equal(st.gain_max_db, 73);

    zassert_true(st.rx_ch[0].enabled);
    zassert_false(st.rx_ch[1].enabled);
    zassert_equal(st.rx_ch[0].gain.total_db, 30);
    zassert_false(st.rx_ch[0].gain_pending);
    zassert_true(st.tx_ch[0].enabled);
    zassert_false(st.tx_ch[1].enabled);
    zassert_equal(st.tx_ch[0].atten_mdb, ATTEN_TEST);

    zassert_equal(st.cal.rx_cp, AD9361_IF_CAL_OK);
    zassert_equal(st.cal.tx_cp, AD9361_IF_CAL_OK);
    zassert_equal(st.cal.rx_filter, AD9361_IF_CAL_OK);
    zassert_equal(st.cal.tx_filter, AD9361_IF_CAL_OK);
    zassert_equal(st.cal.bb_dc, AD9361_IF_CAL_OK);
    zassert_equal(st.cal.rf_dc, AD9361_IF_CAL_OK);
    zassert_equal(st.cal.tx_quad, AD9361_IF_CAL_OK);
    zassert_equal(st.cal.tx_lo_leak, AD9361_IF_CAL_OK);
    zassert_within(st.cal.rf_dc_hz, cfg.rx_lo_hz, LO_TOL_HZ);
    zassert_within(st.cal.tx_quad_hz, cfg.tx_lo_hz, LO_TOL_HZ);
}

ZTEST(ad9361_if, test_stopped)
{
    ad9361_if_test_t test = {0};
    ad9361_if_delays_t delays = {0};
    ad9361_if_overrange_t over;
    uint64_t freq;
    uint32_t atten;
    uint8_t val;
    bool pending;

    zassert_ok(ad9361_if_setTxOn(true));
    zassert_ok(ad9361_if_stop());
    zassert_false(model.chip_run);
    zassert_false(model.mmcm_run);
    zassert_false(model.tx_on);
    zassert_false(model.rx_on);

    get_status();
    zassert_false(st.running);

    zassert_equal(ad9361_if_stop(), -ENODEV);
    zassert_equal(ad9361_if_setRxOn(true), -ENODEV);
    zassert_equal(ad9361_if_setTxOn(true), -ENODEV);
    zassert_equal(ad9361_if_setHdlPins(true), -ENODEV);
    zassert_equal(ad9361_if_setRxLo(915000000, &freq), -ENODEV);
    zassert_equal(ad9361_if_setTxLo(915000000, &freq), -ENODEV);
    zassert_equal(ad9361_if_setLoPower(true, true), -ENODEV);
    zassert_equal(ad9361_if_setRxGain(0, 10, &pending), -ENODEV);
    zassert_equal(ad9361_if_setRxGainMode(0, AD9361_IF_GAIN_MANUAL), -ENODEV);
    zassert_equal(ad9361_if_clearOverRange(0), -ENODEV);
    zassert_equal(ad9361_if_getOverRange(&over, false), -ENODEV);
    zassert_equal(ad9361_if_getOverRange(&over, true), -ENODEV);
    zassert_equal(ad9361_if_setTxAtten(0, 0, &atten), -ENODEV);
    zassert_equal(ad9361_if_setRxPort(0), -ENODEV);
    zassert_equal(ad9361_if_setTxPort(0), -ENODEV);
    zassert_equal(ad9361_if_setBandwidth(AD9361_IF_BW_5M), -ENODEV);
    zassert_equal(ad9361_if_calibrate(AD9361_IF_CAL_RF_DC), -ENODEV);
    zassert_equal(ad9361_if_setTestSignal(false, &test), -ENODEV);
    zassert_equal(ad9361_if_setLoopback(true), -ENODEV);
    zassert_equal(ad9361_if_setDelays(&delays), -ENODEV);
    zassert_equal(ad9361_if_getDelays(&delays), -ENODEV);
    zassert_equal(ad9361_if_readRegs(0, &val, 1), -ENODEV);
    zassert_equal(ad9361_if_writeReg(0, 0, &val), -ENODEV);

    /* The settings stay. */
    ad9361_if_getCfg(&cfg);
    zassert_equal(cfg.rx_lo_hz, default_cfg.rx_lo_hz);
    zassert_ok(ad9361_if_configure(&cfg));
}

/* Each function must report an SPI error, also if the driver ignores it. */
ZTEST(ad9361_if, test_spi_errors)
{
    ad9361_if_test_t test = {.signal = AD9361_IF_TEST_PRBS};
    ad9361_if_delays_t delays = {0};
    uint64_t freq;
    uint32_t atten;
    uint8_t val[3];
    bool pending;

#define FAIL_AT(n, call)                                                       \
    do                                                                         \
    {                                                                          \
        int ret_;                                                              \
        model.fail_at = model.num_accesses + (n);                              \
        ret_ = (call);                                                         \
        zassert_true(ret_ < 0, #call " returned %d", ret_);                    \
    } while (0)

    FAIL_AT(1, ad9361_if_getStatus(&st));
    FAIL_AT(3, ad9361_if_setRxLo(920000000, &freq));
    FAIL_AT(3, ad9361_if_setTxLo(920000000, &freq));
    FAIL_AT(1, ad9361_if_setLoPower(false, true));
    FAIL_AT(1, ad9361_if_setRxGain(0, 10, &pending));
    FAIL_AT(1, ad9361_if_setRxGainMode(0, AD9361_IF_GAIN_MANUAL));
    FAIL_AT(1, ad9361_if_setTxAtten(0, 0, &atten));
    for (uint32_t n = 1; n <= 3; n++)
    {
        FAIL_AT(n, ad9361_if_clearOverRange(0));
    }
    FAIL_AT(1, ad9361_if_setRxPort(0));
    FAIL_AT(1, ad9361_if_setTxPort(0));
    FAIL_AT(100, ad9361_if_setBandwidth(AD9361_IF_BW_5M));
    FAIL_AT(5, ad9361_if_calibrate(AD9361_IF_CAL_RF_DC));
    FAIL_AT(1, ad9361_if_setTestSignal(false, &test));
    FAIL_AT(1, ad9361_if_setLoopback(true));
    FAIL_AT(1, ad9361_if_setDelays(&delays));
    FAIL_AT(1, ad9361_if_getDelays(&delays));
    FAIL_AT(2, ad9361_if_readRegs(0, val, 3));
    FAIL_AT(1, ad9361_if_writeReg(0x3ff, 0, val));

    /* A failed start stops the RFIC. */
    FAIL_AT(500, ad9361_if_configure(&cfg));
    get_status();
    zassert_false(st.running);
    zassert_false(model.chip_run);
}

ZTEST(ad9361_if, test_reconfig_out_of_range)
{
    uint32_t resets = model.num_resets;

#define BAD(field, value)                                                      \
    do                                                                         \
    {                                                                          \
        cfg = default_cfg;                                                     \
        cfg.field = (value);                                                   \
        zassert_equal(ad9361_if_configure(&cfg), -EINVAL, #field);              \
    } while (0)

    BAD(rx_channel, 2);
    BAD(tx_channel, 2);
    BAD(bandwidth, AD9361_IF_BW_NONE);
    BAD(bandwidth, AD9361_IF_BW_NUM);
    BAD(rx_lo_hz, 10000000);
    BAD(tx_lo_hz, 7000000000ULL);
    BAD(rx_gain_db[0], 74);
    BAD(rx_gain_db[0], -2);
    BAD(tx_atten_mdb[1], 89751);
    BAD(ref_clk_hz, 1000);
    BAD(ctrl_out_pointer, 0x20);
    zassert_equal(ad9361_if_configure(NULL), -EINVAL);

    /* The RFIC did not change. */
    zassert_equal(model.num_resets, resets);
    get_status();
    zassert_true(st.running);
}

/* For each table entry, the sum of the stages is the overall gain. */
ZTEST(ad9361_if, test_gain_stages)
{
    static const struct
    {
        uint64_t lo_hz;
        int32_t min_db;
        int32_t max_db;
    } bands[] = {
        {1300000000ULL, -1, 73}, {1300000002ULL, -3, 71},
        {4000000000ULL, -3, 71}, {5800000000ULL, -10, 62}};
    uint64_t freq;
    bool pending;

    ARRAY_FOR_EACH(bands, i)
    {
        if (IS_ENABLED(CONFIG_AD9361_NOOS_DEVICE_AD9363A) &&
            (bands[i].lo_hz > 3800000000ULL))
        {
            continue;
        }
        zassert_ok(ad9361_if_setRxLo(bands[i].lo_hz, &freq));
        zassert_within(freq, bands[i].lo_hz, LO_TOL_HZ);
        for (int32_t db = bands[i].min_db; db <= bands[i].max_db; db++)
        {
            zassert_ok(ad9361_if_setRxGain(0, db, &pending));
            get_status();
            zassert_equal(st.gain_min_db, bands[i].min_db);
            zassert_equal(st.gain_max_db, bands[i].max_db);
            zassert_equal(st.rx_ch[0].gain.total_db, db, "%d, not %d",
                st.rx_ch[0].gain.total_db, db);
        }
        zassert_equal(ad9361_if_setRxGain(0, bands[i].min_db - 1, &pending),
            -EINVAL);
        zassert_equal(ad9361_if_setRxGain(0, bands[i].max_db + 1, &pending),
            -EINVAL);
    }

    /* Two values from the gain table of the driver. */
    zassert_ok(ad9361_if_setRxLo(2400000000ULL, &freq));
    zassert_ok(ad9361_if_setRxGain(0, 30, &pending));
    get_status();
    zassert_equal(st.rx_ch[0].gain.lna_db, 14);
    zassert_equal(st.rx_ch[0].gain.mixer_db, 15);
    zassert_equal(st.rx_ch[0].gain.tia_db, 0);
    zassert_equal(st.rx_ch[0].gain.lpf_db, 1);
    zassert_equal(st.rx_ch[0].gain.digital_db, 0);
}

ZTEST(ad9361_if, test_gain_while_rx_is_off)
{
    uint64_t freq;
    int32_t gain;
    bool pending;

    zassert_ok(ad9361_if_setRxOn(false));
    zassert_ok(ad9361_if_setRxGain(0, 40, &pending));
    zassert_true(pending);
    zassert_ok(ad9361_if_setRxLo(2400000000ULL, &freq));
    zassert_ok(ad9361_if_setRxLo(915000000, &freq));
    get_status();
    zassert_false(st.rx.on);
    zassert_true(st.rx_ch[0].gain_pending);
    zassert_equal(st.rx_ch[0].gain.total_db, 40);

    zassert_ok(ad9361_if_setRxOn(true));
    get_status();
    zassert_true(st.rx.on);
    zassert_false(st.rx_ch[0].gain_pending);
    zassert_equal(st.rx_ch[0].gain.total_db, 40);
    /* Entry 43 of the gain table has 40 dB. */
    gain = model.regs[0x109];
    zassert_equal(gain, 43, "%d", gain);
}

/* The gain table of the new LO frequency does not have the gain. */
ZTEST(ad9361_if, test_gain_range_after_lo_change)
{
    uint64_t freq;
    bool pending;

    zassert_ok(ad9361_if_setRxGain(0, 73, &pending));
    zassert_false(pending);
    zassert_ok(ad9361_if_setRxLo(2400000000ULL, &freq));
    get_status();
    zassert_equal(st.rx_ch[0].gain.total_db, 71);
    ad9361_if_getCfg(&cfg);
    zassert_equal(cfg.rx_gain_db[0], 71);
    zassert_equal(cfg.rx_lo_hz, 2400000000ULL);

    zassert_ok(ad9361_if_setRxGain(0, -3, &pending));
    zassert_ok(ad9361_if_setRxLo(915000000, &freq));
    get_status();
    zassert_equal(st.rx_ch[0].gain.total_db, -1);
}

ZTEST(ad9361_if, test_gain_mode)
{
    bool pending;

    for (int mode = AD9361_IF_GAIN_FAST_ATTACK; mode < AD9361_IF_GAIN_NUM;
        mode++)
    {
        zassert_ok(ad9361_if_setRxGainMode(0, mode));
        get_status();
        zassert_equal(st.rx_ch[0].gain_mode, mode);
        zassert_equal(ad9361_if_setRxGain(0, 20, &pending), -EOPNOTSUPP);
    }
    zassert_equal(model.regs[0x0fa] & 0x3, 3);
    zassert_equal(ad9361_if_setRxGainMode(0, AD9361_IF_GAIN_NUM), -EINVAL);
    zassert_equal(ad9361_if_setRxGainMode(1, AD9361_IF_GAIN_MANUAL), -EINVAL);
    zassert_equal(ad9361_if_setRxGainMode(2, AD9361_IF_GAIN_MANUAL), -EINVAL);

    /* The mode stays after a restart. The manual mode uses the last gain. */
    zassert_ok(ad9361_if_configure(&cfg));
    get_status();
    zassert_equal(st.rx_ch[0].gain_mode, AD9361_IF_GAIN_HYBRID);
    zassert_ok(ad9361_if_setRxGainMode(0, AD9361_IF_GAIN_MANUAL));
    get_status();
    zassert_equal(st.rx_ch[0].gain.total_db, 30);
}

ZTEST(ad9361_if, test_lo)
{
    uint64_t freq = 0;

    zassert_ok(ad9361_if_setRxLo(2450000000ULL, &freq));
    zassert_within(freq, 2450000000ULL, LO_TOL_HZ);
    zassert_ok(ad9361_if_setTxLo(868000000, &freq));
    zassert_within(freq, 868000000, LO_TOL_HZ);
    zassert_equal(ad9361_if_setRxLo(10000000, &freq), -EINVAL);
    zassert_equal(ad9361_if_setTxLo(6000000001ULL, &freq), -EINVAL);
    if (IS_ENABLED(CONFIG_AD9361_NOOS_DEVICE_AD9363A))
    {
        zassert_equal(ad9361_if_setRxLo(3800000001ULL, &freq), -EINVAL);
        zassert_equal(ad9361_if_setTxLo(324999999, &freq), -EINVAL);
    }
    get_status();
    zassert_within(st.rx.lo_hz, 2450000000ULL, LO_TOL_HZ);
    zassert_within(st.tx.lo_hz, 868000000, LO_TOL_HZ);
}

ZTEST(ad9361_if, test_lo_without_lock)
{
    uint64_t freq;

    model.no_rx_lock = true;
    zassert_equal(ad9361_if_setRxLo(920000000, &freq), -EIO);
    get_status();
    zassert_false(st.rx.pll_locked);
    zassert_true(st.tx.pll_locked);
    model.no_rx_lock = false;

    model.no_tx_lock = true;
    zassert_equal(ad9361_if_setTxLo(920000000, &freq), -EIO);
    get_status();
    zassert_false(st.tx.pll_locked);
}

/* An LO change of more than 100 MHz starts the TX calibration. */
ZTEST(ad9361_if, test_tx_calibration)
{
    uint64_t freq;

    model.cals = 0;
    zassert_ok(ad9361_if_setTxLo(1050000000, &freq));
    zassert_equal(model.cals & 0x10, 0);
    get_status();
    zassert_within(st.cal.tx_quad_hz, 1000000000, LO_TOL_HZ);
    zassert_ok(ad9361_if_setTxLo(1100000002, &freq));
    zassert_equal(model.cals & 0x10, 0x10);
    get_status();
    zassert_within(st.cal.tx_quad_hz, 1100000002, LO_TOL_HZ);

    /* A failure does not stop the LO change. The status shows it. */
    model.quad_bits[0] = 0x02;
    zassert_ok(ad9361_if_setTxLo(2000000000, &freq));
    get_status();
    zassert_equal(st.cal.tx_quad, AD9361_IF_CAL_FAILED);
    zassert_equal(st.cal.tx_lo_leak, AD9361_IF_CAL_OK);
    model.quad_bits[0] = 0x01;
    zassert_equal(ad9361_if_calibrate(AD9361_IF_CAL_TX_QUAD), -EIO);
    get_status();
    zassert_equal(st.cal.tx_quad, AD9361_IF_CAL_OK);
    zassert_equal(st.cal.tx_lo_leak, AD9361_IF_CAL_FAILED);
    model.quad_bits[0] = 0x03;
    zassert_ok(ad9361_if_calibrate(AD9361_IF_CAL_TX_QUAD));
    get_status();
    zassert_equal(st.cal.tx_lo_leak, AD9361_IF_CAL_OK);
}

ZTEST(ad9361_if, test_rf_dc_calibration)
{
    uint64_t freq;

    zassert_ok(ad9361_if_setRxLo(2400000000ULL, &freq));
    get_status();
    zassert_within(st.cal.rf_dc_hz, 915000000, LO_TOL_HZ);
    model.cals = 0;
    zassert_ok(ad9361_if_calibrate(AD9361_IF_CAL_RF_DC));
    zassert_equal(model.cals & 0x02, 0x02);
    get_status();
    zassert_within(st.cal.rf_dc_hz, 2400000000ULL, LO_TOL_HZ);
    zassert_equal(ad9361_if_calibrate(7), -EINVAL);
}

ZTEST(ad9361_if, test_lo_power)
{
    uint64_t freq;

    zassert_ok(ad9361_if_setLoPower(false, false));
    zassert_ok(ad9361_if_setLoPower(true, false));
    get_status();
    zassert_false(st.rx.lo_power);
    zassert_false(st.tx.lo_power);
    zassert_equal(ad9361_if_calibrate(AD9361_IF_CAL_TX_QUAD), -EPERM);
    zassert_equal(ad9361_if_calibrate(AD9361_IF_CAL_RF_DC), -EPERM);

    /* The TX calibration starts when the LO gets power. */
    model.cals = 0;
    zassert_ok(ad9361_if_setTxLo(2000000000, &freq));
    zassert_equal(model.cals & 0x10, 0);
    zassert_ok(ad9361_if_setLoPower(true, true));
    zassert_equal(model.cals & 0x10, 0x10);

    /* The bandwidth change needs the TX LO for a short time. */
    zassert_ok(ad9361_if_setLoPower(true, false));
    zassert_ok(ad9361_if_setBandwidth(AD9361_IF_BW_10M));
    zassert_not_equal(model.regs[0x051] & 0x10, 0, "0x%02x", model.regs[0x051]);
    get_status();
    zassert_false(st.tx.lo_power);
}

ZTEST(ad9361_if, test_tx_atten)
{
    uint32_t actual = 0;

    zassert_ok(ad9361_if_setTxAtten(0, 10130, &actual));
    zassert_equal(actual, 10250);
    zassert_ok(ad9361_if_setTxAtten(0, 0, &actual));
    zassert_equal(actual, 0);
    zassert_ok(ad9361_if_setTxAtten(0, 89750, &actual));
    zassert_equal(actual, 89750);
    zassert_equal(ad9361_if_setTxAtten(0, 89751, &actual), -EINVAL);
    zassert_equal(ad9361_if_setTxAtten(1, 0, &actual), -EINVAL);
    zassert_equal(ad9361_if_setTxAtten(2, 0, &actual), -EINVAL);
}

ZTEST(ad9361_if, test_ports)
{
    for (uint32_t port = 0; port <= 11; port++)
    {
        zassert_ok(ad9361_if_setRxPort(port));
        get_status();
        zassert_equal(st.rx.port, port);
    }
    zassert_ok(ad9361_if_setRxPort(1));
    zassert_ok(ad9361_if_setTxPort(1));
    /* INPUT_SELECT: B balanced and TX B. */
    zassert_equal(model.regs[0x004], 0x4c, "0x%02x", model.regs[0x004]);
    zassert_equal(ad9361_if_setRxPort(12), -EINVAL);
    zassert_equal(ad9361_if_setTxPort(2), -EINVAL);

    /* The ports stay after a restart. */
    zassert_ok(ad9361_if_configure(&cfg));
    get_status();
    zassert_equal(st.rx.port, 1);
    zassert_equal(st.tx.port, 1);
    zassert_equal(model.regs[0x004], 0x4c);
}

/* Calculates the sample rate from the registers. */
static uint32_t
reg_rate(uint32_t filter_reg, bool tx)
{
    const uint8_t *r = model.regs;
    uint32_t clk_ctrl = r[0x045] & 3;
    uint64_t ref = (clk_ctrl == 3) ? 80000000ULL : (40000000ULL >> clk_ctrl);
    uint64_t f = ((r[0x041] & 0x1f) << 16) | (r[0x042] << 8) | r[0x043];
    uint64_t rate = ref * r[0x044] + ref * f / 2088960;
    uint32_t filter = r[filter_reg];
    uint32_t fir = filter & 3;

    rate >>= r[0x00a] & 7;
    rate >>= tx ? ((r[0x00a] >> 3) & 1) : 0;
    rate /= ((filter >> 4) & 3) + 1;
    rate >>= ((filter >> 3) & 1) + ((filter >> 2) & 1);
    return (uint32_t)(rate >> ((fir == 0) ? 0 : (fir - 1)));
}

ZTEST(ad9361_if, test_bandwidth_modes)
{
    static const uint32_t expected[][2] = {
        [AD9361_IF_BW_1M4] = {1400000, 1920000},
        [AD9361_IF_BW_3M]  = {3000000, 3840000},
        [AD9361_IF_BW_5M]  = {5000000, 7680000},
        [AD9361_IF_BW_10M] = {10000000, 15360000},
        [AD9361_IF_BW_15M] = {15000000, 23040000},
        [AD9361_IF_BW_20M] = {20000000, 30720000},
    };

    /* Each change from one mode to each other mode. */
    for (int from = AD9361_IF_BW_1M4; from < AD9361_IF_BW_NUM; from++)
    {
        for (int to = AD9361_IF_BW_1M4; to < AD9361_IF_BW_NUM; to++)
        {
            zassert_ok(ad9361_if_setBandwidth(from));
            zassert_ok(ad9361_if_setBandwidth(to), "%d to %d", from, to);
            get_status();
            zassert_equal(st.bandwidth, to);
            zassert_equal(st.bandwidth_hz, expected[to][0]);
            zassert_within(st.sample_rate_hz, expected[to][1], 10);
            zassert_within(reg_rate(0x003, false), expected[to][1], 10);
            zassert_within(reg_rate(0x002, true), expected[to][1], 10);
            /* The FIR filters divide by 2. */
            zassert_equal(model.regs[0x003] & 3, 2);
            zassert_equal(model.regs[0x002] & 3, 2);
            zassert_equal(st.rx_ch[0].gain.total_db, 30);
        }
    }
    zassert_equal(ad9361_if_setBandwidth(AD9361_IF_BW_NONE), -EINVAL);
    zassert_equal(ad9361_if_setBandwidth(AD9361_IF_BW_NUM), -EINVAL);

    /* The mode stays after a restart with the present settings. */
    zassert_ok(ad9361_if_setBandwidth(AD9361_IF_BW_1M4));
    ad9361_if_getCfg(&cfg);
    zassert_equal(cfg.bandwidth, AD9361_IF_BW_1M4);
    zassert_ok(ad9361_if_configure(&cfg));
    get_status();
    zassert_within(st.sample_rate_hz, 1920000, 10);
}

/* The MMCM does not lock with the new DataClk. */
ZTEST(ad9361_if, test_bandwidth_without_mmcm_lock)
{
    zassert_ok(ad9361_if_setTxOn(true));
    model.no_mmcm_lock = true;
    /* The model does not lock now, thus the pins cannot turn TX off. The real
       MMCM loses the lock only after the change of DataClk. */
    zassert_ok(ad9361_if_setBandwidth(AD9361_IF_BW_5M));
    get_status();
    zassert_false(st.mmcm_locked);
    zassert_true(st.rx.on);
    zassert_false(st.tx.on);
    zassert_false(model.tx_on);
    zassert_equal(ad9361_if_setTxOn(true), -EPERM);
    zassert_equal(ad9361_if_setRxOn(false), -EPERM);
    zassert_equal(ad9361_if_setHdlPins(true), -EPERM);

    model.no_mmcm_lock = false;
    zassert_ok(ad9361_if_setBandwidth(AD9361_IF_BW_20M));
    zassert_ok(ad9361_if_setTxOn(true));
    zassert_ok(ad9361_if_setBandwidth(AD9361_IF_BW_15M));
    get_status();
    zassert_true(st.tx.on);
    zassert_true(model.tx_on);
}

ZTEST(ad9361_if, test_pins)
{
    zassert_ok(ad9361_if_setTxOn(true));
    get_status();
    zassert_true(st.rx.on);
    zassert_true(st.tx.on);
    zassert_true(model.tx_on);

    /* The HDL controls the pins. */
    zassert_ok(ad9361_if_setHdlPins(true));
    zassert_true(model.ext_ctrl);
    zassert_false(model.tx_on);
    get_status();
    zassert_true(st.hdl_pins);
    zassert_equal(ad9361_if_setTxOn(true), -EPERM);
    zassert_ok(ad9361_if_configure(&cfg));
    zassert_true(model.ext_ctrl);
    zassert_ok(ad9361_if_setHdlPins(false));
    zassert_false(model.ext_ctrl);
    zassert_ok(ad9361_if_setTxOn(true));

    /* A restart turns TX off. */
    zassert_ok(ad9361_if_configure(&cfg));
    zassert_false(model.tx_on);
    zassert_true(model.rx_on);
}

ZTEST(ad9361_if, test_tdd)
{
    uint64_t freq;
    bool pending;

    cfg.tdd = true;
    zassert_ok(ad9361_if_configure(&cfg));
    get_status();
    zassert_true(st.tdd);
    zassert_equal(st.ensm_state, 0x8, "%u", st.ensm_state);
    zassert_true(st.rx.on);
    zassert_false(st.tx.on);

    zassert_ok(ad9361_if_setTxOn(true));
    get_status();
    zassert_equal(st.ensm_state, 0x6);
    zassert_false(st.rx.on);
    zassert_true(st.tx.on);
    zassert_ok(ad9361_if_setRxGain(0, 50, &pending));
    zassert_true(pending);
    zassert_ok(ad9361_if_setRxLo(920000000, &freq));

    zassert_ok(ad9361_if_setRxOn(true));
    get_status();
    zassert_equal(st.ensm_state, 0x8);
    zassert_true(st.rx.on);
    zassert_false(st.tx.on);
    zassert_false(st.rx_ch[0].gain_pending);
    zassert_equal(st.rx_ch[0].gain.total_db, 50);

    /* A calibration and a bandwidth change do not change the state. */
    zassert_ok(ad9361_if_calibrate(AD9361_IF_CAL_TX_QUAD));
    zassert_ok(ad9361_if_setBandwidth(AD9361_IF_BW_3M));
    get_status();
    zassert_equal(st.ensm_state, 0x8);

    zassert_ok(ad9361_if_setRxOn(false));
    get_status();
    zassert_equal(st.ensm_state, 0x5);
    zassert_equal(model.num_pin_errors, 0);
}

ZTEST(ad9361_if, test_2r2t)
{
    uint32_t atten;
    bool pending;

    cfg.rx_gain_db[1] = 12;
    cfg.tx_atten_mdb[1] = 60000;
    if (!start_2r2t())
    {
        return;
    }
    zassert_ok(ad9361_if_setRxGain(0, 25, &pending));
    zassert_ok(ad9361_if_setTxAtten(1, 50000, &atten));
    zassert_ok(ad9361_if_setRxGainMode(0, AD9361_IF_GAIN_SLOW_ATTACK));
    get_status();
    zassert_true(st.two_rx_two_tx);
    zassert_true(st.rx_ch[1].enabled);
    zassert_true(st.tx_ch[1].enabled);
    zassert_equal(st.rx_ch[0].gain_mode, AD9361_IF_GAIN_SLOW_ATTACK);
    zassert_equal(st.rx_ch[1].gain_mode, AD9361_IF_GAIN_MANUAL);
    zassert_equal(st.rx_ch[0].gain.total_db, 25);
    zassert_equal(st.rx_ch[1].gain.total_db, 12);
    zassert_equal(st.tx_ch[0].atten_mdb, ATTEN_TEST);
    zassert_equal(st.tx_ch[1].atten_mdb, 50000);

    /* The result needs the two channels. */
    model.quad_bits[1] = 0;
    zassert_equal(ad9361_if_calibrate(AD9361_IF_CAL_TX_QUAD), -EIO);
}

ZTEST(ad9361_if, test_1r1t_channel_2)
{
    uint32_t atten;
    bool pending;

    if (IS_ENABLED(CONFIG_AD9361_NOOS_DEVICE_AD9364))
    {
        cfg.rx_channel = 1;
        zassert_equal(ad9361_if_configure(&cfg), -ENOTSUP);
        return;
    }
    cfg.rx_channel = 1;
    cfg.tx_channel = 1;
    zassert_ok(ad9361_if_configure(&cfg));
    zassert_ok(ad9361_if_setRxGain(1, 17, &pending));
    zassert_equal(ad9361_if_setRxGain(0, 17, &pending), -EINVAL);
    zassert_ok(ad9361_if_setTxAtten(1, 40000, &atten));
    get_status();
    zassert_false(st.rx_ch[0].enabled);
    zassert_true(st.rx_ch[1].enabled);
    zassert_equal(st.rx_ch[1].gain.total_db, 17);
    zassert_false(st.tx_ch[0].enabled);
    zassert_equal(st.tx_ch[1].atten_mdb, 40000);
    /* TX2: 40 dB. TX1: maximum attenuation. */
    zassert_equal(((model.regs[0x076] & 1) << 8) | model.regs[0x075], 160);
    zassert_equal(((model.regs[0x074] & 1) << 8) | model.regs[0x073], 359);
}

ZTEST(ad9361_if, test_test_signals)
{
    ad9361_if_test_t test = {.signal = AD9361_IF_TEST_TONE,
        .tone_freq_hz = 2000000, .tone_level_db = -12};

    /* The nearest value is 2 * 30.72 MHz / 32. */
    zassert_ok(ad9361_if_setTestSignal(false, &test));
    zassert_within(test.tone_freq_hz, 1920000, 2, "%u", test.tone_freq_hz);
    zassert_equal(test.tone_level_db, -12);
    /* Enable, RX, tone, 2nd frequency, 3rd level. */
    zassert_equal(model.regs[0x3f4], 0x6b, "0x%02x", model.regs[0x3f4]);

    test = (ad9361_if_test_t){.signal = AD9361_IF_TEST_PRBS};
    zassert_ok(ad9361_if_setTestSignal(true, &test));
    get_status();
    zassert_equal(st.rx.test, AD9361_IF_TEST_OFF);
    zassert_equal(st.tx.test, AD9361_IF_TEST_PRBS);

    /* RX off does not change the test signal of TX. */
    test.signal = AD9361_IF_TEST_OFF;
    zassert_ok(ad9361_if_setTestSignal(false, &test));
    zassert_not_equal(model.regs[0x3f4], 0);
    zassert_ok(ad9361_if_setTestSignal(true, &test));
    zassert_equal(model.regs[0x3f4], 0);

    test = (ad9361_if_test_t){.signal = AD9361_IF_TEST_TONE,
        .tone_level_db = -24};
    zassert_equal(ad9361_if_setTestSignal(false, &test), -EINVAL);
    test.tone_level_db = -5;
    zassert_equal(ad9361_if_setTestSignal(false, &test), -EINVAL);
    test.tone_level_db = 6;
    zassert_equal(ad9361_if_setTestSignal(false, &test), -EINVAL);
    test.tone_level_db = 0;
    test.tone_freq_hz = 10000000;
    zassert_equal(ad9361_if_setTestSignal(false, &test), -EINVAL);
    test.signal = 3;
    zassert_equal(ad9361_if_setTestSignal(false, &test), -EINVAL);
}

ZTEST(ad9361_if, test_loopback)
{
    zassert_ok(ad9361_if_setLoopback(true));
    zassert_equal(model.regs[0x3f5] & 1, 1);
    get_status();
    zassert_true(st.loopback);
    zassert_ok(ad9361_if_setLoopback(false));
    zassert_equal(model.regs[0x3f5] & 1, 0);
}

ZTEST(ad9361_if, test_port_delays)
{
    ad9361_if_delays_t delays = {1, 2, 3, 4};
    ad9361_if_delays_t before;

    zassert_ok(ad9361_if_getDelays(&before));
    zassert_ok(ad9361_if_setDelays(&delays));
    zassert_equal(model.regs[0x006], 0x12);
    zassert_equal(model.regs[0x007], 0x34);

    /* The delays stay after a restart. */
    zassert_ok(ad9361_if_configure(&cfg));
    memset(&delays, 0, sizeof(delays));
    zassert_ok(ad9361_if_getDelays(&delays));
    zassert_equal(delays.rx_clk, 1);
    zassert_equal(delays.tx_data, 4);

    delays.tx_clk = 16;
    zassert_equal(ad9361_if_setDelays(&delays), -EINVAL);
    zassert_equal(model.regs[0x007], 0x34);
    zassert_ok(ad9361_if_setDelays(&before));
}

ZTEST(ad9361_if, test_registers)
{
    uint8_t data[4] = {0};

    zassert_ok(ad9361_if_readRegs(0x037, data, 1));
    zassert_equal(data[0], 0x0a);
    zassert_ok(ad9361_if_writeReg(0x3ff, 0x5a, data));
    zassert_equal(data[0], 0x5a);
    zassert_ok(ad9361_if_readRegs(0x3fc, data, 4));
    zassert_equal(data[3], 0x5a);
    zassert_equal(ad9361_if_readRegs(0x3fd, data, 4), -EINVAL);
    zassert_equal(ad9361_if_readRegs(0x400, data, 0), -EINVAL);
    zassert_equal(ad9361_if_writeReg(0x400, 0, data), -EINVAL);
}

ZTEST(ad9361_if, test_ctrl_out_pointer)
{
    /* The default is the first row, with all pins on. */
    zassert_equal(model.regs[CTRL_OUT_POINTER], 0);
    zassert_equal(model.regs[CTRL_OUT_ENABLE], 0xff);

    cfg.ctrl_out_pointer = AD9361_IF_CTRL_OUT_OVERRANGE;
    zassert_ok(ad9361_if_configure(&cfg));
    zassert_equal(model.regs[CTRL_OUT_POINTER], 0x03);

    /* A start with the present settings keeps the pointer. */
    model.regs[CTRL_OUT_POINTER] = 0x16;
    ad9361_if_getCfg(&cfg);
    zassert_ok(ad9361_if_configure(&cfg));
    zassert_equal(model.regs[CTRL_OUT_POINTER], 0x03);
}

ZTEST(ad9361_if, test_over_range)
{
    uint8_t thresh = model.regs[PD_RESET];

    get_status();
    zassert_false(st.rx_ch[0].lmt_high);
    zassert_false(st.rx_ch[0].adc_high);

    model.over_range[0] = 0x10;
    get_status();
    zassert_true(st.rx_ch[0].lmt_high);
    zassert_false(st.rx_ch[0].adc_high);

    model.over_range[0] = 0x04;
    get_status();
    zassert_false(st.rx_ch[0].lmt_high);
    zassert_true(st.rx_ch[0].adc_high);

    /* Low power, small overloads, and digital saturation. */
    model.over_range[0] = 0x2b;
    get_status();
    zassert_false(st.rx_ch[0].lmt_high);
    zassert_false(st.rx_ch[0].adc_high);

    /* The status shows no flags of a channel that is not in use. */
    model.over_range[0] = 0x14;
    model.over_range[1] = 0x14;
    get_status();
    zassert_false(st.rx_ch[1].lmt_high);
    zassert_false(st.rx_ch[1].adc_high);
    zassert_equal(model.over_range[0], 0x14, "the status cleared the flags");

    zassert_equal(ad9361_if_clearOverRange(1), -EINVAL);
    zassert_equal(ad9361_if_clearOverRange(2), -EINVAL);
    zassert_ok(ad9361_if_clearOverRange(0));
    zassert_equal(model.over_range[0], 0);
    zassert_equal(model.over_range[1], 0x14);
    zassert_equal(model.regs[PD_RESET], thresh);
    get_status();
    zassert_false(st.rx_ch[0].lmt_high);
    zassert_false(st.rx_ch[0].adc_high);
}

ZTEST(ad9361_if, test_over_range_channel_2)
{
    if (!start_2r2t())
    {
        return;
    }
    model.over_range[0] = 0x10;
    model.over_range[1] = 0x04;
    get_status();
    zassert_true(st.rx_ch[0].lmt_high);
    zassert_false(st.rx_ch[0].adc_high);
    zassert_false(st.rx_ch[1].lmt_high);
    zassert_true(st.rx_ch[1].adc_high);

    zassert_ok(ad9361_if_clearOverRange(1));
    zassert_equal(model.over_range[0], 0x10);
    zassert_equal(model.over_range[1], 0);

    /* RX2 is the only channel. */
    cfg.two_rx_two_tx = false;
    cfg.rx_channel = 1;
    zassert_ok(ad9361_if_configure(&cfg));
    model.over_range[1] = 0x10;
    get_status();
    zassert_true(st.rx_ch[1].lmt_high);
    zassert_equal(ad9361_if_clearOverRange(0), -EINVAL);
    zassert_ok(ad9361_if_clearOverRange(1));
    zassert_equal(model.over_range[1], 0);
}

ZTEST(ad9361_if, test_init_while_running)
{
    fpga_reg_t reg = {0};

    zassert_equal(ad9361_if_init(&reg), -EBUSY);
    get_status();
    zassert_true(st.running);
}

/* A thread that holds the mutex of the layer. */
static K_THREAD_STACK_DEFINE(cal_stack, 8192);
static struct k_thread cal_thread;

static void
run_cal(void *a, void *b, void *c)
{
    ad9361_if_calibrate(AD9361_IF_CAL_RF_DC);
}

ZTEST(ad9361_if, test_get_over_range)
{
    ad9361_if_overrange_t over = {.lmt_high = {true, true}};
    uint32_t accesses;

    /* The pins do not show the flags with a different pointer. */
    zassert_equal(ad9361_if_getOverRange(&over, false), -ENOTSUP);
    zassert_equal(ad9361_if_getOverRange(&over, true), -ENOTSUP);
    zassert_true(over.lmt_high[0], "the flags changed");
    zassert_equal(ad9361_if_getOverRange(NULL, false), -EINVAL);

    cfg.ctrl_out_pointer = AD9361_IF_CTRL_OUT_OVERRANGE;
    zassert_ok(ad9361_if_configure(&cfg));

    /* RX2 is not in use. */
    model.over_range[0] = 0x10;
    model.over_range[1] = 0x14;
    accesses = model.num_accesses;
    zassert_ok(ad9361_if_getOverRange(&over, false));
    zassert_true(over.lmt_high[0]);
    zassert_false(over.adc_high[0]);
    zassert_false(over.lmt_high[1]);
    zassert_false(over.adc_high[1]);
    zassert_equal(model.over_range[0], 0x10);

    /* No flag: a clear uses no SPI. */
    model.over_range[0] = 0;
    zassert_ok(ad9361_if_getOverRange(&over, true));
    zassert_false(over.lmt_high[0]);
    zassert_equal(model.num_accesses, accesses);

    model.over_range[0] = 0x04;
    zassert_ok(ad9361_if_getOverRange(&over, true));
    zassert_true(over.adc_high[0]);
    zassert_equal(model.over_range[0], 0);
    zassert_equal(model.over_range[1], 0x14);

    model.pins_fail = true;
    zassert_equal(ad9361_if_getOverRange(&over, false), -EIO);
    model.pins_fail = false;

    /* Only the clear fails: the flags are valid. */
    model.over_range[0] = 0x10;
    model.fail_at = model.num_accesses + 1;
    zassert_equal(ad9361_if_getOverRange(&over, true), -EIO);
    model.fail_at = 0;
    zassert_true(over.lmt_high[0]);
    zassert_false(over.adc_high[0]);
}

ZTEST(ad9361_if, test_get_over_range_2r2t)
{
    ad9361_if_overrange_t over;

    cfg.ctrl_out_pointer = AD9361_IF_CTRL_OUT_OVERRANGE;
    if (!start_2r2t())
    {
        return;
    }
    model.over_range[0] = 0x10;
    model.over_range[1] = 0x04;
    zassert_ok(ad9361_if_getOverRange(&over, true));
    zassert_true(over.lmt_high[0]);
    zassert_false(over.adc_high[0]);
    zassert_false(over.lmt_high[1]);
    zassert_true(over.adc_high[1]);
    zassert_equal(model.over_range[0], 0);
    zassert_equal(model.over_range[1], 0);
}

/* The read must not wait for a function that holds the mutex. */
ZTEST(ad9361_if, test_get_over_range_does_not_wait)
{
    ad9361_if_overrange_t over;
    int ret;

    cfg.ctrl_out_pointer = AD9361_IF_CTRL_OUT_OVERRANGE;
    zassert_ok(ad9361_if_configure(&cfg));
    model.over_range[0] = 0x10;

    /* The calibration waits in the model until the semaphore is available. */
    k_sem_init(&model_gate, 0, 1);
    k_sem_init(&model_waits, 0, 1);
    model.use_gate = true;
    k_thread_create(&cal_thread, cal_stack, K_THREAD_STACK_SIZEOF(cal_stack),
        run_cal, NULL, NULL, NULL, K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
    zassert_ok(k_sem_take(&model_waits, K_SECONDS(2)));
    ret = ad9361_if_getOverRange(&over, false);
    k_sem_give(&model_gate);
    zassert_ok(k_thread_join(&cal_thread, K_SECONDS(5)));
    zassert_ok(ret);
    zassert_true(over.lmt_high[0]);
}
