/*******************************************************************************
 *  @file: test_init.c
 *
 *  @brief: Tests for the complete ad9361_init() with the default parameters.
 *  The tests calculate the clocks from the registers of the model, not from
 *  the values that the driver stores.
*******************************************************************************/
#include <errno.h>
#include <stdlib.h>
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include "ad9361_periph.h"
#include "ad9361_noos.h"
#include "rfic_model.h"

#define REF_CLK_HZ      40000000ULL
#define UNIT_REF_CLK_HZ 39999902ULL
#define MAX_BLOCKS      64

/* Heap blocks of the driver. */
static struct
{
    void *ptr;
    size_t size;
} blocks[MAX_BLOCKS];
static size_t heap_used;
static size_t heap_peak;

static uint64_t ref_clk;
static AD9361_InitParam params;
static struct ad9361_rf_phy *phy;

static void *
add_block(void *ptr, size_t size)
{
    for (uint32_t i = 0; (ptr != NULL) && (i < MAX_BLOCKS); i++)
    {
        if (blocks[i].ptr == NULL)
        {
            blocks[i].ptr = ptr;
            blocks[i].size = size;
            heap_used += size;
            heap_peak = MAX(heap_peak, heap_used);
            return ptr;
        }
    }
    zassert_unreachable("No memory, or too many blocks");
    return NULL;
}

void *
__wrap_no_os_malloc(size_t size)
{
    return add_block(malloc(size), size);
}

void *
__wrap_no_os_calloc(size_t num, size_t size)
{
    return add_block(calloc(num, size), num * size);
}

void
__wrap_no_os_free(void *ptr)
{
    for (uint32_t i = 0; (ptr != NULL) && (i < MAX_BLOCKS); i++)
    {
        if (blocks[i].ptr == ptr)
        {
            blocks[i].ptr = NULL;
            heap_used -= blocks[i].size;
            free(ptr);
            return;
        }
    }
    zassert_is_null(ptr, "Unknown block");
}

static void
before_each(void *fixture)
{
    ARG_UNUSED(fixture);

    model_init();
    phy = NULL;
    ref_clk = REF_CLK_HZ;
    ad9361_noos_defaultParams(&params);
}

static void
after_each(void *fixture)
{
    ARG_UNUSED(fixture);

    if (phy != NULL)
    {
        ad9361_remove(phy);
        phy = NULL;
    }
}

ZTEST_SUITE(ad9361_noos_init, NULL, NULL, before_each, after_each, NULL);

static void
init_ok(void)
{
    zassert_ok(ad9361_init(&phy, &params));
    zassert_not_null(phy);
    zassert_equal(ad9361_noos_getSpiErrors(), 0);
}

/* Applies a reference clock scaler: 1, 1/2, 1/4, or 2. */
static uint64_t
scale_ref(uint32_t code)
{
    return (code == 3) ? (ref_clk * 2) : (ref_clk >> code);
}

static uint64_t
rx_lo(void)
{
    const uint8_t *r = model.regs;
    uint64_t ref = scale_ref(((r[0x2ab] & 1) << 1) | (r[0x2ac] >> 7));
    uint64_t n = ((r[0x232] & 7) << 8) | r[0x231];
    uint64_t f = ((r[0x235] & 0x7f) << 16) | (r[0x234] << 8) | r[0x233];

    return (ref * n + ref * f / 8388593) >> ((r[0x005] & 0xf) + 1);
}

static uint64_t
tx_lo(void)
{
    const uint8_t *r = model.regs;
    uint64_t ref = scale_ref((r[0x2ac] >> 2) & 3);
    uint64_t n = ((r[0x272] & 7) << 8) | r[0x271];
    uint64_t f = ((r[0x275] & 0x7f) << 16) | (r[0x274] << 8) | r[0x273];

    return (ref * n + ref * f / 8388593) >> ((r[0x005] >> 4) + 1);
}

static uint64_t
bbpll(void)
{
    const uint8_t *r = model.regs;
    uint64_t ref = scale_ref(r[0x045] & 3);
    uint64_t f = ((r[0x041] & 0x1f) << 16) | (r[0x042] << 8) | r[0x043];

    return ref * r[0x044] + ref * f / 2088960;
}

ZTEST(ad9361_noos_init, test_clocks)
{
    const uint8_t *r = model.regs;
    uint64_t adc, dac;

    init_ok();

    zassert_within(bbpll(), 983040000, 20, "%llu", bbpll());
    adc = bbpll() >> (r[0x00a] & 7);
    dac = adc >> ((r[0x00a] >> 3) & 1);
    zassert_within(adc, 245760000, 10);
    zassert_within(dac, 122880000, 10);

    /* RX: HB3 divides by 2, HB2 by 2, HB1 by 2. The FIR is off. */
    zassert_equal(r[0x003] & 0x3f, 0x1c, "0x%02x", r[0x003]);
    /* TX: HB3 interpolates by 1, HB2 by 2, HB1 by 2. The FIR is off. */
    zassert_equal(r[0x002] & 0x3f, 0x0c, "0x%02x", r[0x002]);

    zassert_within(rx_lo(), 2400000000ULL, 10, "%llu", rx_lo());
    zassert_within(tx_lo(), 2450000000ULL, 10, "%llu", tx_lo());
}

ZTEST(ad9361_noos_init, test_state_and_mode)
{
    uint32_t mode;
    uint32_t atten;
    uint32_t bandwidth;

    init_ok();

    zassert_equal(model.regs[0x017] & 0xf, 0xa, "The state is not FDD");
    zassert_equal(model.num_resets, 0);
    zassert_true(model.chip_run);
    zassert_not_equal(model.cals, 0);

    /* 1R1T, CMOS, dual port, full port. */
    zassert_equal(phy->pdata->rx2tx2, 0);
    zassert_equal(model.regs[0x012] & 0x10, 0, "LVDS is on");

    zassert_ok(ad9361_get_tx_attenuation(phy, 0, &atten));
    zassert_equal(atten, 89750, "%u", atten);
    zassert_ok(ad9361_get_rx_rf_bandwidth(phy, &bandwidth));
    zassert_equal(bandwidth, 18000000);

    /* The TxNRx and Enable pins control the state. */
    zassert_ok(ad9361_set_en_state_machine_mode(phy,
        ENSM_MODE_PINCTRL_FDD_INDEP));
    zassert_equal(model.regs[0x015] & 0x80, 0x80);
    zassert_ok(ad9361_get_en_state_machine_mode(phy, &mode));
    zassert_equal(mode, ENSM_MODE_PINCTRL_FDD_INDEP, "%u", mode);
}

ZTEST(ad9361_noos_init, test_manual_gain)
{
    uint8_t mode = 0xff;
    int32_t gain;

    zassert_equal(params.gc_rx1_mode, RF_GAIN_MGC);
    zassert_equal(params.gc_rx2_mode, RF_GAIN_MGC);
    init_ok();

    /* AGC_CONFIG_1: bits 1..0 for RX1, bits 3..2 for RX2. */
    zassert_equal(model.regs[0x0fa] & 0x0f, 0, "0x%02x", model.regs[0x0fa]);
    zassert_ok(ad9361_get_rx_gain_control_mode(phy, 0, &mode));
    zassert_equal(mode, RF_GAIN_MGC);

    zassert_ok(ad9361_set_rx_rf_gain(phy, 0, 30));
    zassert_ok(ad9361_get_rx_rf_gain(phy, 0, &gain));
    zassert_equal(gain, 30, "%d", gain);

    /* The application can select the AGC. */
    zassert_ok(ad9361_set_rx_gain_control_mode(phy, 0,
        RF_GAIN_SLOWATTACK_AGC));
    zassert_equal(model.regs[0x0fa] & 0x03, RF_GAIN_SLOWATTACK_AGC);
}

ZTEST(ad9361_noos_init, test_device)
{
    const uint64_t freqs[] = {325000000, 868000000, 2399999999, 3800000000};

#if defined(CONFIG_AD9361_NOOS_DEVICE_AD9361)
    zassert_equal(params.dev_sel, ID_AD9361);
#elif defined(CONFIG_AD9361_NOOS_DEVICE_AD9364)
    zassert_equal(params.dev_sel, ID_AD9364);
    /* The driver ignores the 2R2T parameter for this device. */
    params.two_rx_two_tx_mode_enable = 1;
#else
    zassert_equal(params.dev_sel, ID_AD9363A);
#endif
    init_ok();
    zassert_equal(phy->pdata->rx2tx2, 0);

    ARRAY_FOR_EACH(freqs, i)
    {
        zassert_ok(ad9361_set_rx_lo_freq(phy, freqs[i]));
        zassert_ok(ad9361_set_tx_lo_freq(phy, freqs[i]));
        zassert_within(rx_lo(), freqs[i], 10, "%llu", rx_lo());
        zassert_within(tx_lo(), freqs[i], 10, "%llu", tx_lo());
    }

    /* Only the AD9361 and the AD9364 operate at 5.8 GHz and 40 MHz. */
    (void)ad9361_set_rx_lo_freq(phy, 5800000000ULL);
    if (IS_ENABLED(CONFIG_AD9361_NOOS_DEVICE_AD9363A))
    {
        zassert_within(rx_lo(), 3800000000ULL, 10, "%llu", rx_lo());
        zassert_equal(ad9361_validate_rf_bw(phy, 40000000), 20000000);
    }
    else
    {
        zassert_within(rx_lo(), 5800000000ULL, 10, "%llu", rx_lo());
        zassert_equal(ad9361_validate_rf_bw(phy, 40000000), 40000000);
    }
}

ZTEST(ad9361_noos_init, test_memory)
{
    size_t unused = 0;

    heap_peak = 0;
    init_ok();
    zassert_ok(k_thread_stack_space_get(k_current_get(), &unused));
    TC_PRINT("heap: %zu bytes, stack: %zu bytes, SPI accesses: %u\n",
        heap_peak, CONFIG_ZTEST_STACK_SIZE - unused, model.num_accesses);

    zassert_ok(ad9361_remove(phy));
    phy = NULL;
    zassert_equal(heap_used, 0, "%zu bytes stay", heap_used);
}

ZTEST(ad9361_noos_init, test_wrong_product_id)
{
    model.regs[0x037] = 0;
    zassert_not_ok(ad9361_init(&phy, &params));
    zassert_is_null(phy);
    zassert_equal(heap_used, 0, "%zu bytes stay", heap_used);
}

/* The driver ignores a BBPLL that does not lock. ad9361_noos.h tells the
   application to read the lock bit. If this test fails after an update of the
   no-OS files, correct that text. */
ZTEST(ad9361_noos_init, test_no_lock)
{
    model.no_lock = true;
    zassert_ok(ad9361_init(&phy, &params));
    zassert_equal(ad9361_spi_read(phy->spi, REG_CH_1_OVERFLOW) & BBPLL_LOCK, 0);
}

/* The driver can ignore an SPI error. The error counter shows it. */
ZTEST(ad9361_noos_init, test_init_spi_error)
{
    const uint32_t accesses[] = {1, 2, 50, 500};

    ARRAY_FOR_EACH(accesses, i)
    {
        model_init();
        model.fail_at = accesses[i];
        (void)ad9361_init(&phy, &params);
        zassert_true(ad9361_noos_getSpiErrors() > 0, "access %u", accesses[i]);
        if (phy != NULL)
        {
            ad9361_remove(phy);
            phy = NULL;
        }
        zassert_equal(heap_used, 0, "access %u: %zu bytes stay", accesses[i],
            heap_used);
    }
}

/* Data port registers of the ADALM-PLUTO wiring. */
ZTEST(ad9361_noos_init, test_board_wiring)
{
    init_ok();
    zassert_equal(params.reference_clk_rate, REF_CLK_HZ);
    zassert_equal(model.regs[0x010], 0xc8, "0x%02x", model.regs[0x010]);
    zassert_equal(model.regs[0x011], 0x00, "0x%02x", model.regs[0x011]);
    zassert_equal(model.regs[0x012], 0x42, "0x%02x", model.regs[0x012]);
    zassert_equal(model.regs[0x006], 0);
    zassert_equal(model.regs[0x007], 0);
    zassert_equal(model.regs[0x03c], 0);
}

static ad9361_noos_cfg_t cfg;

static void
before_start(void *fixture)
{
    before_each(fixture);
    cfg = (ad9361_noos_cfg_t){
        .rx_lo_hz = 915000000,
        .tx_lo_hz = 1300000000,
        .bandwidth_hz = 10000000,
        .sample_rate_hz = AD9361_NOOS_DEFAULT_RATE_HZ,
        .rx_gain_db = 30,
        .tx_atten_mdb = 20000,
    };
}

ZTEST_SUITE(ad9361_noos_start, NULL, NULL, before_start, after_each, NULL);

static void
start_error(int expected)
{
    int ret = ad9361_noos_start(&cfg, &phy);

    zassert_equal(ret, expected, "%d", ret);
    zassert_is_null(phy);
    zassert_false(model.chip_run);
    zassert_false(model.mmcm_run);
    zassert_equal(heap_used, 0, "%zu bytes stay", heap_used);
}

ZTEST(ad9361_noos_start, test_settings)
{
    uint32_t val;
    int32_t gain;

    model.tx_on = true;
    zassert_ok(ad9361_noos_start(&cfg, &phy));
    zassert_false(model.gain_is_held);

    zassert_within(rx_lo(), cfg.rx_lo_hz, 10, "%llu", rx_lo());
    zassert_within(tx_lo(), cfg.tx_lo_hz, 10, "%llu", tx_lo());
    zassert_ok(ad9361_get_rx_rf_bandwidth(phy, &val));
    zassert_equal(val, cfg.bandwidth_hz);
    zassert_ok(ad9361_get_tx_rf_bandwidth(phy, &val));
    zassert_equal(val, cfg.bandwidth_hz);
    zassert_ok(ad9361_get_rx_rf_gain(phy, 0, &gain));
    zassert_equal(gain, cfg.rx_gain_db, "%d", gain);
    val = ((model.regs[0x074] & 1) << 8) | model.regs[0x073];
    zassert_equal(val * 250, cfg.tx_atten_mdb, "%u", val);
    zassert_equal(model.regs[0x0fa] & 0x0f, 0);

    /* FDD independent mode, RX on, TX off. */
    zassert_equal(model.regs[0x015] & 0x80, 0x80);
    zassert_equal(model.regs[0x017] & 0xf, 0xa);
    zassert_true(model.mmcm_run);
    zassert_true(model.rx_on);
    zassert_false(model.tx_on);
}

/* An LO change to a different gain table reads the gain and writes it again.
   With RX on, the gain stays correct. With RX off, the driver reads an old gain
   index. The AD9363 of an ADALM-PLUTO gives the same values. */
ZTEST(ad9361_noos_start, test_gain_after_lo_change)
{
    int32_t gain;

    zassert_ok(ad9361_noos_start(&cfg, &phy));
    zassert_ok(ad9361_set_rx_lo_freq(phy, 2400000000ULL));
    zassert_ok(ad9361_set_rx_lo_freq(phy, cfg.rx_lo_hz));
    zassert_ok(ad9361_get_rx_rf_gain(phy, 0, &gain));
    zassert_equal(gain, 30, "%d", gain);

    zassert_ok(ad9361_periph_setRxOn(false));
    zassert_ok(ad9361_set_rx_lo_freq(phy, 2400000000ULL));
    zassert_ok(ad9361_set_rx_lo_freq(phy, cfg.rx_lo_hz));
    zassert_ok(ad9361_periph_setRxOn(true));
    zassert_ok(ad9361_get_rx_rf_gain(phy, 0, &gain));
    zassert_equal(gain, 28, "%d", gain);
}

ZTEST(ad9361_noos_start, test_unit_ref_clk)
{
    cfg.ref_clk_hz = UNIT_REF_CLK_HZ;
    ref_clk = UNIT_REF_CLK_HZ;
    zassert_ok(ad9361_noos_start(&cfg, &phy));
    zassert_within(rx_lo(), cfg.rx_lo_hz, 10, "%llu", rx_lo());
    zassert_within(tx_lo(), cfg.tx_lo_hz, 10, "%llu", tx_lo());
    zassert_within(bbpll(), 983040000, 20, "%llu", bbpll());
}

ZTEST(ad9361_noos_start, test_sample_rate)
{
    uint64_t rate;
    uint32_t filter;

    cfg.sample_rate_hz = 20000000;
    zassert_ok(ad9361_noos_start(&cfg, &phy));

    filter = model.regs[0x003];
    rate = bbpll() >> (model.regs[0x00a] & 7);
    rate /= ((filter >> 4) & 3) + 1;
    rate >>= ((filter >> 3) & 1) + ((filter >> 2) & 1);
    zassert_within(rate, cfg.sample_rate_hz, 10, "%llu", rate);

    zassert_ok(ad9361_remove(phy));
    phy = NULL;
    cfg.sample_rate_hz = 100000000;
    zassert_not_ok(ad9361_noos_start(&cfg, &phy));
    zassert_is_null(phy);
}

ZTEST(ad9361_noos_start, test_out_of_range)
{
    const ad9361_noos_cfg_t good = cfg;

    zassert_equal(ad9361_noos_start(NULL, &phy), -EINVAL);
    zassert_equal(ad9361_noos_start(&cfg, NULL), -EINVAL);

    cfg.rx_lo_hz = 10000000;
    start_error(-EINVAL);
    cfg = good;
    cfg.tx_lo_hz = 7000000000ULL;
    start_error(-EINVAL);
    cfg = good;
    cfg.bandwidth_hz = 60000000;
    start_error(-EINVAL);
    cfg = good;
    cfg.rx_gain_db = 100;
    start_error(-EINVAL);
    cfg = good;
    cfg.tx_atten_mdb = 89751;
    start_error(-EINVAL);
    cfg = good;
    cfg.sample_rate_hz = 0;
    start_error(-EINVAL);
}

ZTEST(ad9361_noos_start, test_no_pll_lock)
{
    model.no_lock = true;
    start_error(-EIO);
}

ZTEST(ad9361_noos_start, test_no_mmcm_lock)
{
    model.no_mmcm_lock = true;
    start_error(-EIO);
}

ZTEST(ad9361_noos_start, test_start_spi_error)
{
    model.fail_at = 500;
    start_error(-EIO);
}
