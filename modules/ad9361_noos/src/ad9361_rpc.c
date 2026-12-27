/*******************************************************************************
 *  @file: ad9361_rpc.c
 *
 *  @brief: Handlers of the RPC callset ad9361. Each handler translates a proto
 *  message to a call of ad9361_if. The reply field 'result' carries the return
 *  value of ad9361_if. The handlers convert dB to mdB.
*******************************************************************************/
#include <errno.h>
#include <math.h>
#include <string.h>
#include <zephyr/sys/util.h>
#include "ad9361_if.h"
#include "ad9361_rpc.h"
#include "pb.h"

/* Limit of the conversion to mdB. ad9361_if checks the range of the chip. */
#define DB_MAX      1000.0f

CallsetInfo ad9361_Callset_info = {
    .ver_major = ad9361_CallsetVersion_MAJOR,
    .ver_minor = ad9361_CallsetVersion_MINOR,
    .ver_patch = ad9361_CallsetVersion_PATCH,
    .name = "ad9361",
};

/* The handlers copy these enumerations without a table. */
#define SAME(pb, c)     BUILD_ASSERT((int)(pb) == (int)(c))
SAME(ad9361_Channel_CH_2, 1);
SAME(ad9361_BandwidthMode_BW_1M4, AD9361_IF_BW_1M4);
SAME(ad9361_BandwidthMode_BW_20M, AD9361_IF_BW_20M);
SAME(ad9361_GainMode_GAIN_MANUAL, AD9361_IF_GAIN_MANUAL);
SAME(ad9361_GainMode_GAIN_HYBRID, AD9361_IF_GAIN_HYBRID);
SAME(ad9361_TestSignal_TEST_TONE, AD9361_IF_TEST_TONE);
SAME(ad9361_CalType_CAL_RF_DC, AD9361_IF_CAL_RF_DC);
SAME(ad9361_CalResult_CAL_FAILED, AD9361_IF_CAL_FAILED);

#if defined(CONFIG_AD9361_NOOS_DEVICE_AD9361)
#define DEVICE      ad9361_Device_DEV_AD9361
#elif defined(CONFIG_AD9361_NOOS_DEVICE_AD9364)
#define DEVICE      ad9361_Device_DEV_AD9364
#else
#define DEVICE      ad9361_Device_DEV_AD9363A
#endif

/* Gives the call and the reply of a handler, and sets the reply message. */
#define HANDLER_START(name, type)                                              \
    ad9361_##type##_call *call =                                               \
        &((ad9361_Callset *)call_frame)->msg.name##_call;                      \
    ad9361_##type##_reply *reply =                                             \
        &((ad9361_Callset *)reply_frame)->msg.name##_reply;                    \
    ARG_UNUSED(call);                                                          \
    ((ad9361_Callset *)reply_frame)->which_msg =                               \
        ad9361_Callset_##name##_reply_tag;                                     \
    memset(reply, 0, sizeof(*reply));                                          \
    *status = StatusEnum_RPC_SUCCESS

/* Converts dB to mdB. Returns -EINVAL if the value is negative, too large, or
   not a number. */
static int
db_to_mdb(float db, uint32_t *mdb)
{
    if (!((db >= 0.0f) && (db <= DB_MAX)))
    {
        return -EINVAL;
    }
    *mdb = (uint32_t)lroundf(db * 1000.0f);
    return 0;
}

/* nanopb does not check the range of an enumeration. */
static bool
is_channel(uint32_t ch)
{
    return ch < AD9361_IF_NUM_CH;
}

static bool
is_flag(uint32_t value)
{
    return value <= 1;
}

/* Changes the channel settings that the call contains. */
static int
merge_channels(ad9361_if_cfg_t *cfg, const ad9361_Config *new_cfg)
{
    if ((new_cfg->has_channel_mode && !is_flag(new_cfg->channel_mode)) ||
        (new_cfg->has_rx_channel && !is_channel(new_cfg->rx_channel)) ||
        (new_cfg->has_tx_channel && !is_channel(new_cfg->tx_channel)))
    {
        return -EINVAL;
    }
    if (new_cfg->has_channel_mode)
    {
        cfg->two_rx_two_tx =
            (new_cfg->channel_mode == ad9361_ChannelMode_MODE_2R2T);
    }
    if (new_cfg->has_rx_channel)
    {
        cfg->rx_channel = new_cfg->rx_channel;
    }
    if (new_cfg->has_tx_channel)
    {
        cfg->tx_channel = new_cfg->tx_channel;
    }
    return 0;
}

/* Changes the settings that the call contains. */
static int
merge_cfg(ad9361_if_cfg_t *cfg, const ad9361_Config *new_cfg)
{
    int ret = merge_channels(cfg, new_cfg);

    if (new_cfg->has_duplex_mode)
    {
        if (!is_flag(new_cfg->duplex_mode))
        {
            return -EINVAL;
        }
        cfg->tdd = (new_cfg->duplex_mode == ad9361_DuplexMode_DUPLEX_TDD);
    }
    if (new_cfg->has_bandwidth_mode)
    {
        cfg->bandwidth = (ad9361_if_bw_t)new_cfg->bandwidth_mode;
    }
    if (new_cfg->has_rx_lo_freq_hz)
    {
        cfg->rx_lo_hz = new_cfg->rx_lo_freq_hz;
    }
    if (new_cfg->has_tx_lo_freq_hz)
    {
        cfg->tx_lo_hz = new_cfg->tx_lo_freq_hz;
    }
    if (new_cfg->has_ref_clk_hz)
    {
        cfg->ref_clk_hz = new_cfg->ref_clk_hz;
    }
    for (uint32_t ch = 0; (ret == 0) && (ch < AD9361_IF_NUM_CH); ch++)
    {
        if (new_cfg->has_rx_gain_db)
        {
            cfg->rx_gain_db[ch] = new_cfg->rx_gain_db;
        }
        if (new_cfg->has_tx_atten_db)
        {
            ret = db_to_mdb(new_cfg->tx_atten_db, &cfg->tx_atten_mdb[ch]);
        }
    }
    return ret;
}

static void
fill_channels(ad9361_Status *msg, const ad9361_if_status_t *st)
{
    msg->rx_count = AD9361_IF_NUM_CH;
    msg->tx_count = AD9361_IF_NUM_CH;
    for (uint32_t ch = 0; ch < AD9361_IF_NUM_CH; ch++)
    {
        const ad9361_if_rx_ch_t *rx = &st->rx_ch[ch];
        const ad9361_if_tx_ch_t *tx = &st->tx_ch[ch];

        msg->rx[ch] = (ad9361_RxChannelStatus){
            .enabled         = rx->enabled,
            .gain_mode       = (ad9361_GainMode)rx->gain_mode,
            .rssi_db         = rx->rssi_mdb / 1000.0f,
            .lna_gain_db     = rx->gain.lna_db,
            .mixer_gain_db   = rx->gain.mixer_db,
            .tia_gain_db     = rx->gain.tia_db,
            .lpf_gain_db     = rx->gain.lpf_db,
            .digital_gain_db = rx->gain.digital_db,
            .gain_db         = rx->gain.total_db,
            .gain_pending    = rx->gain_pending,
            .lmt_high        = rx->lmt_high,
            .adc_high        = rx->adc_high,
        };
        msg->tx[ch] = (ad9361_TxChannelStatus){
            .enabled  = tx->enabled,
            .atten_db = tx->atten_mdb / 1000.0f,
        };
    }
}

static void
fill_cal(ad9361_CalStatus *msg, const ad9361_if_cal_status_t *cal)
{
    *msg = (ad9361_CalStatus){
        .rx_cp_cal           = (ad9361_CalResult)cal->rx_cp,
        .tx_cp_cal           = (ad9361_CalResult)cal->tx_cp,
        .rx_filter_cal       = (ad9361_CalResult)cal->rx_filter,
        .tx_filter_cal       = (ad9361_CalResult)cal->tx_filter,
        .bb_dc_cal           = (ad9361_CalResult)cal->bb_dc,
        .rf_dc_cal           = (ad9361_CalResult)cal->rf_dc,
        .tx_quad_cal         = (ad9361_CalResult)cal->tx_quad,
        .tx_lo_leak_cal      = (ad9361_CalResult)cal->tx_lo_leak,
        .rf_dc_cal_freq_hz   = cal->rf_dc_hz,
        .tx_quad_cal_freq_hz = cal->tx_quad_hz,
    };
}

static void
fill_status(ad9361_Status *msg, const ad9361_if_status_t *st)
{
    msg->running           = st->running;
    msg->device            = DEVICE;
    msg->channel_mode      = st->two_rx_two_tx ? ad9361_ChannelMode_MODE_2R2T :
        ad9361_ChannelMode_MODE_1R1T;
    msg->duplex_mode       = st->tdd ? ad9361_DuplexMode_DUPLEX_TDD :
        ad9361_DuplexMode_DUPLEX_FDD;
    msg->ensm_state        = (ad9361_EnsmState)st->ensm_state;
    msg->pin_source        = st->hdl_pins ? ad9361_PinSource_PIN_HDL :
        ad9361_PinSource_PIN_REGISTER;
    msg->bbpll_locked      = st->bbpll_locked;
    msg->mmcm_locked       = st->mmcm_locked;
    msg->ref_clk_hz        = st->ref_clk_hz;
    msg->bandwidth_mode    = (ad9361_BandwidthMode)st->bandwidth;
    msg->bandwidth_hz      = st->bandwidth_hz;
    msg->sample_rate_hz    = st->sample_rate_hz;
    msg->temperature_degc  = st->temperature_mdegc / 1000.0f;
    msg->spi_error_count   = st->spi_errors;
    msg->loopback_state    = st->loopback;

    msg->rx_state          = st->rx.on;
    msg->rx_pll_locked     = st->rx.pll_locked;
    msg->rx_lo_freq_hz     = st->rx.lo_hz;
    msg->rx_lo_power_state = st->rx.lo_power;
    msg->rx_port           = (ad9361_RxPort)st->rx.port;
    msg->rx_test_signal    = (ad9361_TestSignal)st->rx.test;
    msg->rx_gain_min_db    = st->gain_min_db;
    msg->rx_gain_max_db    = st->gain_max_db;

    msg->tx_state          = st->tx.on;
    msg->tx_pll_locked     = st->tx.pll_locked;
    msg->tx_lo_freq_hz     = st->tx.lo_hz;
    msg->tx_lo_power_state = st->tx.lo_power;
    msg->tx_port           = (ad9361_TxPort)st->tx.port;
    msg->tx_test_signal    = (ad9361_TestSignal)st->tx.test;

    fill_channels(msg, st);
    msg->has_cal = true;
    fill_cal(&msg->cal, &st->cal);
}

static void
getStatus_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(getStatus, GetStatus);
    ad9361_if_status_t st;

    reply->result = ad9361_if_getStatus(&st);
    reply->has_status = true;
    fill_status(&reply->status, &st);
}

static void
reconfig_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(reconfig, Reconfig);
    ad9361_if_cfg_t cfg;

    ad9361_if_getCfg(&cfg);
    if (call->has_config)
    {
        reply->result = merge_cfg(&cfg, &call->config);
    }
    if (reply->result == 0)
    {
        reply->result = ad9361_if_configure(&cfg);
    }
}

static void
stop_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(stop, Stop);
    reply->result = ad9361_if_stop();
}

static void
setChannelMode_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setChannelMode, SetChannelMode);
    const ad9361_Config new_cfg = {
        .has_channel_mode = call->has_channel_mode,
        .channel_mode     = call->channel_mode,
        .has_rx_channel   = call->has_rx_channel,
        .rx_channel       = call->rx_channel,
        .has_tx_channel   = call->has_tx_channel,
        .tx_channel       = call->tx_channel,
    };
    ad9361_if_status_t st;
    ad9361_if_cfg_t cfg;

    ad9361_if_getCfg(&cfg);
    reply->result = merge_channels(&cfg, &new_cfg);
    if (reply->result == 0)
    {
        reply->result = ad9361_if_getStatus(&st);
    }
    if ((reply->result == 0) && !st.running)
    {
        reply->result = -ENODEV;
    }
    /* A call without fields only reads the values. */
    if ((reply->result == 0) && (call->has_channel_mode ||
        call->has_rx_channel || call->has_tx_channel))
    {
        reply->result = ad9361_if_configure(&cfg);
    }
    reply->channel_mode = cfg.two_rx_two_tx ? ad9361_ChannelMode_MODE_2R2T :
        ad9361_ChannelMode_MODE_1R1T;
    reply->rx_channel = (ad9361_Channel)cfg.rx_channel;
    reply->tx_channel = (ad9361_Channel)cfg.tx_channel;
}

static void
setRxOn_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setRxOn, SetRxOn);
    reply->result = ad9361_if_setRxOn(call->state);
    reply->state = call->state;
}

static void
setTxOn_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setTxOn, SetTxOn);
    reply->result = ad9361_if_setTxOn(call->state);
    reply->state = call->state;
}

static void
setPinSource_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setPinSource, SetPinSource);
    reply->result = is_flag(call->pin_source) ? ad9361_if_setHdlPins(
        call->pin_source == ad9361_PinSource_PIN_HDL) : -EINVAL;
    reply->pin_source = call->pin_source;
}

static void
setRxLo_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setRxLo, SetRxLo);
    reply->result = ad9361_if_setRxLo(call->freq_hz, &reply->freq_hz);
}

static void
setTxLo_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setTxLo, SetTxLo);
    reply->result = ad9361_if_setTxLo(call->freq_hz, &reply->freq_hz);
}

static void
setLoPower_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setLoPower, SetLoPower);
    reply->result = is_flag(call->path) ? ad9361_if_setLoPower(
        call->path == ad9361_Path_PATH_TX, call->state) : -EINVAL;
    reply->state = call->state;
}

static void
setRxGain_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setRxGain, SetRxGain);
    reply->result = is_channel(call->channel) ? ad9361_if_setRxGain(
        call->channel, call->gain_db, &reply->pending) : -EINVAL;
    reply->gain_db = call->gain_db;
}

static void
setRxGainMode_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setRxGainMode, SetRxGainMode);
    reply->result = is_channel(call->channel) ? ad9361_if_setRxGainMode(
        call->channel, (ad9361_if_gain_mode_t)call->gain_mode) : -EINVAL;
    reply->gain_mode = call->gain_mode;
}

static void
clearOverRange_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(clearOverRange, ClearOverRange);
    ad9361_if_cfg_t cfg;

    if (call->has_channel)
    {
        reply->result = is_channel(call->channel) ?
            ad9361_if_clearOverRange(call->channel) : -EINVAL;
        return;
    }

    ad9361_if_getCfg(&cfg);
    if (cfg.two_rx_two_tx)
    {
        reply->result = ad9361_if_clearOverRange(0);
        if (reply->result == 0)
        {
            reply->result = ad9361_if_clearOverRange(1);
        }
    }
    else
    {
        reply->result = ad9361_if_clearOverRange(cfg.rx_channel);
    }
}

static void
setTxAtten_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setTxAtten, SetTxAtten);
    uint32_t atten_mdb = 0;

    reply->result = is_channel(call->channel) ?
        db_to_mdb(call->atten_db, &atten_mdb) : -EINVAL;
    if (reply->result == 0)
    {
        reply->result = ad9361_if_setTxAtten(call->channel, atten_mdb,
            &atten_mdb);
    }
    reply->atten_db = atten_mdb / 1000.0f;
}

static void
setRxPort_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setRxPort, SetRxPort);
    reply->result = ad9361_if_setRxPort(call->rx_port);
    reply->rx_port = call->rx_port;
}

static void
setTxPort_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setTxPort, SetTxPort);
    reply->result = ad9361_if_setTxPort(call->tx_port);
    reply->tx_port = call->tx_port;
}

static void
setBandwidth_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setBandwidth, SetBandwidth);
    ad9361_if_status_t st;

    reply->result = ad9361_if_setBandwidth(
        (ad9361_if_bw_t)call->bandwidth_mode);
    if (reply->result == 0)
    {
        reply->result = ad9361_if_getStatus(&st);
        reply->bandwidth_mode = (ad9361_BandwidthMode)st.bandwidth;
        reply->bandwidth_hz = st.bandwidth_hz;
        reply->sample_rate_hz = st.sample_rate_hz;
    }
}

static void
calibrate_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(calibrate, Calibrate);
    reply->result = ad9361_if_calibrate((ad9361_if_cal_t)call->cal_type);
}

static void
setTestSignal_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setTestSignal, SetTestSignal);
    ad9361_if_test_t test = {
        .signal        = (ad9361_if_signal_t)call->test_signal,
        .tone_freq_hz  = call->has_tone_freq_hz ? call->tone_freq_hz : 0,
        .tone_level_db = call->has_tone_level_db ? call->tone_level_db : 0,
    };

    reply->result = is_flag(call->path) ? ad9361_if_setTestSignal(
        call->path == ad9361_Path_PATH_TX, &test) : -EINVAL;
    reply->test_signal = (ad9361_TestSignal)test.signal;
    reply->tone_freq_hz = test.tone_freq_hz;
    reply->tone_level_db = test.tone_level_db;
}

static void
setLoopback_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setLoopback, SetLoopback);
    reply->result = ad9361_if_setLoopback(call->state);
    reply->state = call->state;
}

static void
setDataDelays_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(setDataDelays, SetDataDelays);
    ad9361_if_delays_t delays = {0};

    reply->result = ad9361_if_getDelays(&delays);
    if (reply->result == 0)
    {
        delays.rx_clk = call->has_rx_clk_delay ?
            MIN(call->rx_clk_delay, UINT8_MAX) : delays.rx_clk;
        delays.rx_data = call->has_rx_data_delay ?
            MIN(call->rx_data_delay, UINT8_MAX) : delays.rx_data;
        delays.tx_clk = call->has_tx_clk_delay ?
            MIN(call->tx_clk_delay, UINT8_MAX) : delays.tx_clk;
        delays.tx_data = call->has_tx_data_delay ?
            MIN(call->tx_data_delay, UINT8_MAX) : delays.tx_data;
        reply->result = ad9361_if_setDelays(&delays);
    }
    if (reply->result == 0)
    {
        reply->result = ad9361_if_getDelays(&delays);
    }
    reply->rx_clk_delay = delays.rx_clk;
    reply->rx_data_delay = delays.rx_data;
    reply->tx_clk_delay = delays.tx_clk;
    reply->tx_data_delay = delays.tx_data;
}

static void
readReg_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(readReg, ReadReg);
    if ((call->num_regs == 0) ||
        (call->num_regs > sizeof(reply->reg_data.bytes)))
    {
        reply->result = -EINVAL;
        return;
    }
    reply->result = ad9361_if_readRegs(call->reg_addr, reply->reg_data.bytes,
        call->num_regs);
    reply->reg_data.size = (reply->result == 0) ? call->num_regs : 0;
}

static void
writeReg_handler(void *call_frame, void *reply_frame, StatusEnum *status)
{
    HANDLER_START(writeReg, WriteReg);
    uint8_t actual = 0;

    reply->result = (call->reg_value <= UINT8_MAX) ? ad9361_if_writeReg(
        call->reg_addr, call->reg_value, &actual) : -EINVAL;
    reply->reg_value = actual;
}

static ProtoRpc_Handler_Entry handlers[] = {
    PROTORPC_ADD_HANDLER(ad9361_Callset_getStatus_call_tag, getStatus_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_reconfig_call_tag, reconfig_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_stop_call_tag, stop_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setChannelMode_call_tag, setChannelMode_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setRxOn_call_tag, setRxOn_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setTxOn_call_tag, setTxOn_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setPinSource_call_tag, setPinSource_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setRxLo_call_tag, setRxLo_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setTxLo_call_tag, setTxLo_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setLoPower_call_tag, setLoPower_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setRxGain_call_tag, setRxGain_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setRxGainMode_call_tag, setRxGainMode_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setTxAtten_call_tag, setTxAtten_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setRxPort_call_tag, setRxPort_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setTxPort_call_tag, setTxPort_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setBandwidth_call_tag, setBandwidth_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_calibrate_call_tag, calibrate_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setTestSignal_call_tag, setTestSignal_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setLoopback_call_tag, setLoopback_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_setDataDelays_call_tag, setDataDelays_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_readReg_call_tag, readReg_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_writeReg_call_tag, writeReg_handler),
    PROTORPC_ADD_HANDLER(ad9361_Callset_clearOverRange_call_tag, clearOverRange_handler),
};

/******************************************************************************
    [docimport ad9361_rpc_resolver]
*//**
    @brief Resolver function for the callset ad9361.
    @param[in] call_frame  Pointer to the unpacked call frame object.
    @param[out] which_msg  Output which_msg was requested.
    @return The handler of the message. NULL if there is no handler.
******************************************************************************/
ProtoRpc_handler *
ad9361_rpc_resolver(void *call_frame, uint32_t *which_msg)
{
    ad9361_Callset *callset = (ad9361_Callset *)call_frame;

    *which_msg = callset->which_msg;
    for (uint32_t i = 0; i < PROTORPC_ARRAY_LENGTH(handlers); i++)
    {
        if (handlers[i].tag == callset->which_msg)
        {
            return handlers[i].handler;
        }
    }
    return NULL;
}
