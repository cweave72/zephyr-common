/*******************************************************************************
 *  @file: test_rpc.c
 *
 *  @brief: Tests for the RPC callset ad9361. Each call goes through
 *  ProtoRpc_exec().
*******************************************************************************/
#include <errno.h>
#include <math.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include "ad9361_if.h"
#include "ad9361_rpc.h"
#include "PbGeneric.h"
#include "ProtoRpc.h"
#include "rfic_model.h"

/* Resolution of the LO PLLs. */
#define LO_TOL_HZ   10

#define BUF_SIZE    CONFIG_PROTORPC_MAX_MSG_SIZE

static ProtoRpc_Callset_Entry callsets[] = {
    PROTORPC_ADD_CALLSET(0, ad9361_rpc_resolver, ad9361_Callset),
};

static ad9361_Callset call_msg;
static ad9361_Callset reply_msg;
static ad9361_Callset server_call;
static ad9361_Callset server_reply;
static uint8_t call_buf[BUF_SIZE];
static uint8_t reply_buf[BUF_SIZE];

static ProtoRpc rpc = {
    .callset_call_buf       = (uint8_t *)&server_call,
    .callset_call_buf_size  = sizeof(server_call),
    .callset_reply_buf      = (uint8_t *)&server_reply,
    .callset_reply_buf_size = sizeof(server_reply),
    .callsets               = callsets,
    .num_callsets           = ARRAY_SIZE(callsets),
};

/* Sends call_msg and receives reply_msg. */
static void
exec(uint32_t call_tag)
{
    ProtoRpcHeader header = {.seqn = 7};
    pb_ostream_t out = pb_ostream_from_buffer(call_buf, sizeof(call_buf));
    pb_istream_t in;
    uint32_t size = 0;

    call_msg.which_msg = call_tag;
    zassert_true(Pb_pack_delimited(&out, &header, ProtoRpcHeader_fields) > 0);
    zassert_true(Pb_pack_delimited(&out, &call_msg, ad9361_Callset_fields) > 0);

    ProtoRpc_exec(&rpc, call_buf, out.bytes_written, reply_buf,
        sizeof(reply_buf), &size);
    in = pb_istream_from_buffer(reply_buf, size);
    zassert_true(Pb_unpack_delimited(&in, &header, ProtoRpcHeader_fields));
    zassert_equal(header.status, StatusEnum_RPC_SUCCESS);
    zassert_true(Pb_unpack_delimited(&in, &reply_msg, ad9361_Callset_fields));
    /* The tag of a reply follows the tag of its call. */
    zassert_equal(reply_msg.which_msg, call_tag + 1);
}

/* Calls a function. The arguments are the fields of the call. */
#define CALL(name, ...)                                                        \
    do                                                                         \
    {                                                                          \
        memset(&call_msg, 0, sizeof(call_msg));                                \
        call_msg.msg.name##_call =                                             \
            (__typeof__(call_msg.msg.name##_call)){__VA_ARGS__};               \
        exec(ad9361_Callset_##name##_call_tag);                                \
    } while (0)

#define REPLY(name)     (&reply_msg.msg.name##_reply)

/* Calls a function and compares the result. */
#define CHECK(expected, name, ...)                                             \
    do                                                                         \
    {                                                                          \
        CALL(name, __VA_ARGS__);                                               \
        zassert_equal(REPLY(name)->result, (expected), #name ": %d",           \
            REPLY(name)->result);                                              \
    } while (0)

static void
before_each(void *fixture)
{
    const ad9361_if_cfg_t cfg = {
        .bandwidth    = AD9361_IF_BW_20M,
        .rx_lo_hz     = 915000000,
        .tx_lo_hz     = 1000000000,
        .rx_gain_db   = {30, 20},
        .tx_atten_mdb = {20000, 30000},
    };

    ARG_UNUSED(fixture);
    ad9361_if_stop();
    model_init();
    model_init_if();
    zassert_ok(ad9361_if_configure(&cfg));
}

static void
after_all(void *fixture)
{
    ARG_UNUSED(fixture);

    ad9361_if_stop();
}

ZTEST_SUITE(ad9361_rpc, NULL, NULL, before_each, NULL, after_all);

ZTEST(ad9361_rpc, test_get_status)
{
    const ad9361_Status *st = &REPLY(getStatus)->status;

    CHECK(0, getStatus);
    zassert_true(st->running);
    zassert_equal(st->ensm_state, ad9361_EnsmState_ENSM_FDD);
    zassert_equal(st->bandwidth_mode, ad9361_BandwidthMode_BW_20M);
    zassert_within(st->rx_lo_freq_hz, 915000000, LO_TOL_HZ);
    zassert_equal(st->rx_count, 2);
    zassert_equal(st->tx_count, 2);
    zassert_equal(st->rx[0].gain_db, 30);
    zassert_equal(st->rx[0].lna_gain_db + st->rx[0].mixer_gain_db +
        st->rx[0].tia_gain_db + st->rx[0].lpf_gain_db +
        st->rx[0].digital_gain_db, 30);
    zassert_false(st->rx[1].enabled);
    zassert_equal(st->tx[0].atten_db, 20.0f);
    zassert_equal(st->cal.tx_quad_cal, ad9361_CalResult_CAL_OK);
    zassert_within(st->cal.tx_quad_cal_freq_hz, 1000000000, LO_TOL_HZ);

    CHECK(0, stop);
    CHECK(0, getStatus);
    zassert_false(st->running);
    CHECK(-ENODEV, stop);
    CHECK(-ENODEV, setChannelMode);
    CHECK(-ENODEV, setDataDelays);
}

ZTEST(ad9361_rpc, test_reconfig)
{
    const ad9361_Status *st = &REPLY(getStatus)->status;
    uint32_t resets;

    /* Only the given fields change. */
    CHECK(0, reconfig, .has_config = true, .config = {
        .has_rx_lo_freq_hz = true, .rx_lo_freq_hz = 2400000000ULL});
    CHECK(0, getStatus);
    zassert_within(st->rx_lo_freq_hz, 2400000000ULL, LO_TOL_HZ);
    zassert_within(st->tx_lo_freq_hz, 1000000000, LO_TOL_HZ);
    zassert_equal(st->rx[0].gain_db, 30);
    zassert_equal(st->tx[0].atten_db, 20.0f);

    /* The value 0 is different from no value. */
    CHECK(0, reconfig, .has_config = true, .config = {
        .has_rx_gain_db = true, .has_tx_atten_db = true});
    CHECK(0, getStatus);
    zassert_equal(st->rx[0].gain_db, 0);
    zassert_equal(st->tx[0].atten_db, 0.0f);

    /* All fields. */
    CHECK(0, reconfig, .has_config = true, .config = {
        .has_channel_mode = true, .channel_mode = ad9361_ChannelMode_MODE_1R1T,
        .has_rx_channel = true, .rx_channel = ad9361_Channel_CH_1,
        .has_tx_channel = true, .tx_channel = ad9361_Channel_CH_1,
        .has_duplex_mode = true, .duplex_mode = ad9361_DuplexMode_DUPLEX_TDD,
        .has_bandwidth_mode = true,
        .bandwidth_mode = ad9361_BandwidthMode_BW_5M,
        .has_rx_lo_freq_hz = true, .rx_lo_freq_hz = 868000000,
        .has_tx_lo_freq_hz = true, .tx_lo_freq_hz = 869000000,
        .has_rx_gain_db = true, .rx_gain_db = 10,
        .has_tx_atten_db = true, .tx_atten_db = 12.5f,
        .has_ref_clk_hz = true, .ref_clk_hz = 39999902});
    CHECK(0, getStatus);
    zassert_equal(st->duplex_mode, ad9361_DuplexMode_DUPLEX_TDD);
    zassert_equal(st->ensm_state, ad9361_EnsmState_ENSM_RX);
    zassert_equal(st->bandwidth_mode, ad9361_BandwidthMode_BW_5M);
    zassert_within(st->rx_lo_freq_hz, 868000000, LO_TOL_HZ);
    zassert_within(st->tx_lo_freq_hz, 869000000, LO_TOL_HZ);
    zassert_equal(st->rx[0].gain_db, 10);
    zassert_equal(st->tx[0].atten_db, 12.5f);
    zassert_equal(st->ref_clk_hz, 39999902);

    /* One incorrect field: nothing changes. */
    resets = model.num_resets;
    CHECK(-EINVAL, reconfig, .has_config = true, .config = {
        .has_rx_gain_db = true, .rx_gain_db = 20,
        .has_tx_atten_db = true, .tx_atten_db = -1.0f});
    CHECK(-EINVAL, reconfig, .has_config = true, .config = {
        .has_rx_gain_db = true, .rx_gain_db = 20,
        .has_duplex_mode = true, .duplex_mode = 2});
    zassert_equal(model.num_resets, resets);
    CHECK(0, getStatus);
    zassert_equal(st->rx[0].gain_db, 10);

    /* No field: a restart with the present settings, also after stop. */
    CHECK(0, stop);
    CHECK(0, reconfig);
    CHECK(0, getStatus);
    zassert_within(st->rx_lo_freq_hz, 868000000, LO_TOL_HZ);
    CHECK(0, reconfig, .has_config = true, .config = {
        .has_duplex_mode = true, .has_ref_clk_hz = true});
}

ZTEST(ad9361_rpc, test_channel_mode)
{
    uint32_t resets = model.num_resets;
    int expected = IS_ENABLED(CONFIG_AD9361_NOOS_DEVICE_AD9364) ? -ENOTSUP : 0;

    /* A call without fields only reads. */
    CHECK(0, setChannelMode);
    zassert_equal(model.num_resets, resets);
    zassert_equal(REPLY(setChannelMode)->channel_mode,
        ad9361_ChannelMode_MODE_1R1T);

    CHECK(-EINVAL, setChannelMode, .has_rx_channel = true, .rx_channel = 2);
    CHECK(expected, setChannelMode, .has_rx_channel = true,
        .rx_channel = ad9361_Channel_CH_2);
    if (expected != 0)
    {
        return;
    }
    zassert_equal(REPLY(setChannelMode)->rx_channel, ad9361_Channel_CH_2);
    zassert_equal(REPLY(setChannelMode)->tx_channel, ad9361_Channel_CH_1);
    /* RX2 has its own gain. */
    CHECK(0, getStatus);
    zassert_equal(REPLY(getStatus)->status.rx[1].gain_db, 20);

    CHECK(0, setChannelMode, .has_channel_mode = true,
        .channel_mode = ad9361_ChannelMode_MODE_2R2T);
    CHECK(0, getStatus);
    zassert_true(REPLY(getStatus)->status.rx[0].enabled);
    zassert_true(REPLY(getStatus)->status.rx[1].enabled);
    zassert_equal(REPLY(getStatus)->status.tx[1].atten_db, 30.0f);
}

ZTEST(ad9361_rpc, test_pins_and_lo)
{
    CHECK(0, setTxOn, .state = true);
    zassert_true(REPLY(setTxOn)->state);
    zassert_true(model.tx_on);
    CHECK(0, setTxOn, .state = false);
    CHECK(0, setRxOn, .state = false);
    zassert_false(model.rx_on);
    CHECK(0, setRxGain, .channel = ad9361_Channel_CH_1, .gain_db = 12);
    zassert_true(REPLY(setRxGain)->pending);
    CHECK(0, setRxOn, .state = true);

    CHECK(0, setPinSource, .pin_source = ad9361_PinSource_PIN_HDL);
    CHECK(-EPERM, setTxOn, .state = true);
    CHECK(0, setPinSource, .pin_source = ad9361_PinSource_PIN_REGISTER);
    CHECK(-EINVAL, setPinSource, .pin_source = 2);

    CHECK(0, setRxLo, .freq_hz = 2450000000ULL);
    zassert_within(REPLY(setRxLo)->freq_hz, 2450000000ULL, LO_TOL_HZ);
    CHECK(0, setTxLo, .freq_hz = 920000000);
    zassert_within(REPLY(setTxLo)->freq_hz, 920000000, LO_TOL_HZ);
    CHECK(-EINVAL, setTxLo, .freq_hz = 1);

    CHECK(0, setLoPower, .path = ad9361_Path_PATH_TX, .state = false);
    CHECK(0, getStatus);
    zassert_false(REPLY(getStatus)->status.tx_lo_power_state);
    zassert_true(REPLY(getStatus)->status.rx_lo_power_state);
    CHECK(-EPERM, calibrate, .cal_type = ad9361_CalType_CAL_TX_QUAD);
    CHECK(0, setLoPower, .path = ad9361_Path_PATH_TX, .state = true);
    CHECK(0, calibrate, .cal_type = ad9361_CalType_CAL_TX_QUAD);
    CHECK(0, calibrate, .cal_type = ad9361_CalType_CAL_RF_DC);
    CHECK(-EINVAL, setLoPower, .path = 2);
}

ZTEST(ad9361_rpc, test_gain_and_ports)
{
    CHECK(0, setRxGain, .channel = ad9361_Channel_CH_1, .gain_db = -1);
    zassert_equal(REPLY(setRxGain)->gain_db, -1);
    CHECK(-EINVAL, setRxGain, .channel = ad9361_Channel_CH_2);
    CHECK(-EINVAL, setRxGain, .channel = 2);
    CHECK(0, setRxGainMode, .gain_mode = ad9361_GainMode_GAIN_SLOW_ATTACK);
    CHECK(-EOPNOTSUPP, setRxGain, .gain_db = 1);
    CHECK(0, setRxGainMode, .gain_mode = ad9361_GainMode_GAIN_MANUAL);

    /* The handler converts dB to mdB. The step is 0.25 dB. */
    CHECK(0, setTxAtten, .atten_db = 20.6f);
    zassert_equal(REPLY(setTxAtten)->atten_db, 20.5f);
    CHECK(0, setTxAtten, .atten_db = 89.75f);
    zassert_equal(REPLY(setTxAtten)->atten_db, 89.75f);
    CHECK(-EINVAL, setTxAtten, .atten_db = 90.0f);
    CHECK(-EINVAL, setTxAtten, .atten_db = -0.25f);
    CHECK(-EINVAL, setTxAtten, .atten_db = NAN);
    CHECK(-EINVAL, setTxAtten, .atten_db = INFINITY);

    CHECK(0, setRxPort, .rx_port = ad9361_RxPort_RX_TX_MON1);
    zassert_equal(REPLY(setRxPort)->rx_port, ad9361_RxPort_RX_TX_MON1);
    CHECK(0, setRxPort, .rx_port = ad9361_RxPort_RX_A_BALANCED);
    CHECK(0, setTxPort, .tx_port = ad9361_TxPort_TX_B);
    CHECK(0, setTxPort, .tx_port = ad9361_TxPort_TX_A);
    CHECK(-EINVAL, setTxPort, .tx_port = 2);
}

ZTEST(ad9361_rpc, test_bandwidth)
{
    CHECK(0, setBandwidth, .bandwidth_mode = ad9361_BandwidthMode_BW_1M4);
    zassert_equal(REPLY(setBandwidth)->bandwidth_mode,
        ad9361_BandwidthMode_BW_1M4);
    zassert_equal(REPLY(setBandwidth)->bandwidth_hz, 1400000);
    zassert_within(REPLY(setBandwidth)->sample_rate_hz, 1920000, 10);
    CHECK(-EINVAL, setBandwidth);
}

ZTEST(ad9361_rpc, test_test_functions)
{
    CHECK(0, setTestSignal, .path = ad9361_Path_PATH_RX,
        .test_signal = ad9361_TestSignal_TEST_TONE);
    zassert_within(REPLY(setTestSignal)->tone_freq_hz, 960000, 2);
    zassert_equal(REPLY(setTestSignal)->tone_level_db, 0);
    CHECK(0, setTestSignal, .path = ad9361_Path_PATH_RX,
        .test_signal = ad9361_TestSignal_TEST_TONE, .has_tone_level_db = true,
        .tone_level_db = -6);
    zassert_equal(REPLY(setTestSignal)->tone_level_db, -6);
    CHECK(0, setTestSignal, .test_signal = ad9361_TestSignal_TEST_OFF);
    CHECK(0, setLoopback, .state = true);
    CHECK(0, setLoopback, .state = false);

    CHECK(0, writeReg, .reg_addr = 0x3ff, .reg_value = 0x11);
    zassert_equal(REPLY(writeReg)->reg_value, 0x11);
    CHECK(-EINVAL, writeReg, .reg_addr = 0x3ff, .reg_value = 256);
    CHECK(0, readReg, .reg_addr = 0x3c0, .num_regs = 64);
    zassert_equal(REPLY(readReg)->reg_data.size, 64);
    zassert_equal(REPLY(readReg)->reg_data.bytes[63], 0x11);
    CHECK(-EINVAL, readReg, .reg_addr = 0, .num_regs = 65);
    CHECK(-EINVAL, readReg, .reg_addr = 0, .num_regs = 0);
}

ZTEST(ad9361_rpc, test_data_delays)
{
    CHECK(0, setDataDelays, .has_rx_clk_delay = true, .rx_clk_delay = 1,
        .has_rx_data_delay = true, .rx_data_delay = 2,
        .has_tx_clk_delay = true, .tx_clk_delay = 3,
        .has_tx_data_delay = true, .tx_data_delay = 4);
    CHECK(0, setDataDelays, .has_rx_data_delay = true, .rx_data_delay = 0);
    zassert_equal(REPLY(setDataDelays)->rx_clk_delay, 1);
    zassert_equal(REPLY(setDataDelays)->rx_data_delay, 0);
    zassert_equal(REPLY(setDataDelays)->tx_clk_delay, 3);
    zassert_equal(REPLY(setDataDelays)->tx_data_delay, 4);

    /* One incorrect field: nothing changes. */
    CHECK(-EINVAL, setDataDelays, .has_rx_data_delay = true, .rx_data_delay = 5,
        .has_tx_data_delay = true, .tx_data_delay = 256);
    CHECK(0, setDataDelays);
    zassert_equal(REPLY(setDataDelays)->rx_data_delay, 0);
    zassert_equal(REPLY(setDataDelays)->tx_data_delay, 4);

    CHECK(0, setDataDelays, .has_rx_clk_delay = true, .has_tx_clk_delay = true,
        .has_tx_data_delay = true);
    zassert_equal(REPLY(setDataDelays)->tx_data_delay, 0);
}

ZTEST(ad9361_rpc, test_rpc_over_range)
{
    const ad9361_Status *st = &REPLY(getStatus)->status;

    model.over_range[0] = 0x10;
    CHECK(0, getStatus);
    zassert_true(st->rx[0].lmt_high);
    zassert_false(st->rx[0].adc_high);

    /* Without a channel: the channels in use. */
    model.over_range[0] = 0x14;
    model.over_range[1] = 0x14;
    CHECK(0, clearOverRange);
    zassert_equal(model.over_range[0], 0);
    zassert_equal(model.over_range[1], 0x14);

    model.over_range[0] = 0x04;
    CHECK(0, getStatus);
    zassert_false(st->rx[0].lmt_high);
    zassert_true(st->rx[0].adc_high);
    CHECK(0, clearOverRange, .has_channel = true,
        .channel = ad9361_Channel_CH_1);
    zassert_equal(model.over_range[0], 0);

    CHECK(-EINVAL, clearOverRange, .has_channel = true,
        .channel = ad9361_Channel_CH_2);
    CHECK(-EINVAL, clearOverRange, .has_channel = true,
        .channel = (ad9361_Channel)2);

    if (!IS_ENABLED(CONFIG_AD9361_NOOS_DEVICE_AD9364))
    {
        CHECK(0, setChannelMode, .has_channel_mode = true,
            .channel_mode = ad9361_ChannelMode_MODE_2R2T);
        model.over_range[0] = 0x10;
        model.over_range[1] = 0x04;
        CHECK(0, clearOverRange);
        zassert_equal(model.over_range[0], 0);
        zassert_equal(model.over_range[1], 0);
    }
    CHECK(0, stop);
    CHECK(-ENODEV, clearOverRange);
}
