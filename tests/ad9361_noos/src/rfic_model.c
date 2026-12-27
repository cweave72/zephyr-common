/*******************************************************************************
 *  @file: rfic_model.c
 *
 *  @brief: Model of the RFIC registers.
*******************************************************************************/
#include <errno.h>
#include <string.h>
#include <zephyr/ztest.h>
#include "ad9361_if.h"
#include "ad9361_periph.h"
#include "rfic_model.h"

int model_periph_ret;
struct k_sem model_gate;
struct k_sem model_waits;

/* Registers with a function in the model. See ad9361.h. */
#define ENSM_MODE       0x013
#define ENSM_CONFIG_1   0x014
#define ENSM_CONFIG_2   0x015
#define CALIB_CTRL      0x016
#define STATE           0x017
#define PRODUCT_ID      0x037
#define BBPLL_STATUS    0x05e
#define QUAD_CAL_TX1    0x0a7
#define QUAD_CAL_TX2    0x0a8
#define RX_CAL_STATUS   0x244
#define RX_VCO_STATUS   0x247
#define TX_CAL_STATUS   0x284
#define TX_VCO_STATUS   0x287
#define GAIN_RX1        0x2b0
#define GAIN_RX2        0x2b5
#define MANUAL_GAIN_RX1 0x109
#define MANUAL_GAIN_RX2 0x10c
#define CTRL_OUT_POINTER    0x035
#define PD_RESET        0x107
#define OVRG_SIGS_RX1   0x2b8
#define OVRG_SIGS_RX2   0x2b9
#define PD_RESET_RX1    0x40
#define PD_RESET_RX2    0x80

#define FDD_MODE        0x01
#define FDD_EXT_CTRL    0x80
#define TO_ALERT        0x01
#define FORCE_ALERT     0x04
#define PIN_CTRL        0x10
#define FORCE_TX_ON     0x20
#define FORCE_RX_ON     0x40
#define STATE_ALERT     0x5
#define STATE_TX        0x6
#define STATE_RX        0x8
#define STATE_FDD       0xa

rfic_model_t model;

static void
reset_regs(void)
{
    memset(model.regs, 0, sizeof(model.regs));
    model.regs[PRODUCT_ID] = 0x0a;
}

void
model_init(void)
{
    memset(&model, 0, sizeof(model));
    model.quad_bits[0] = 0x03;
    model.quad_bits[1] = 0x03;
    reset_regs();
}

/* Sets the state from the registers and the pins. */
static void
update_state(void)
{
    uint8_t cfg = model.regs[ENSM_CONFIG_1];
    bool fdd = (model.regs[ENSM_MODE] & FDD_MODE) != 0;
    uint8_t state = 0;

    if (cfg & FORCE_TX_ON)
    {
        state = fdd ? STATE_FDD : STATE_TX;
    }
    else if (!fdd && (cfg & FORCE_RX_ON))
    {
        state = STATE_RX;
    }
    else if (!fdd && (cfg & PIN_CTRL) && model.rx_on)
    {
        state = model.tx_on ? STATE_TX : STATE_RX;
    }
    else if (cfg & (FORCE_ALERT | TO_ALERT))
    {
        state = STATE_ALERT;
    }
    model.regs[STATE] = state;
}

/* The chip uses a new RX gain only when RX is on. */
static bool
is_receiving(void)
{
    if (model.regs[ENSM_CONFIG_2] & FDD_EXT_CTRL)
    {
        return model.rx_on;
    }
    if (model.regs[ENSM_CONFIG_1] & PIN_CTRL)
    {
        return model.regs[STATE] == STATE_RX;
    }
    return true;
}

static void
use_held_gains(void)
{
    if (model.gain_is_held && is_receiving())
    {
        model.regs[MANUAL_GAIN_RX1] = model.held_gain[0];
        model.regs[MANUAL_GAIN_RX2] = model.held_gain[1];
        model.gain_is_held = false;
    }
}

/* Applies a write to a register that has a function. */
static void
write_reg(uint16_t addr, uint8_t data)
{
    /* Until RX is on, a read gives the old gain. */
    if (((addr == MANUAL_GAIN_RX1) || (addr == MANUAL_GAIN_RX2)) &&
        !is_receiving())
    {
        if (!model.gain_is_held)
        {
            model.held_gain[0] = model.regs[MANUAL_GAIN_RX1];
            model.held_gain[1] = model.regs[MANUAL_GAIN_RX2];
        }
        model.held_gain[addr == MANUAL_GAIN_RX2] = data;
        model.gain_is_held = true;
        return;
    }

    model.regs[addr] = data;

    if (addr == PD_RESET)
    {
        if (data & PD_RESET_RX1)
        {
            model.over_range[0] = 0;
        }
        if (data & PD_RESET_RX2)
        {
            model.over_range[1] = 0;
        }
    }
    else if (addr == CALIB_CTRL)
    {
        model.cals |= data;
        model.regs[addr] = 0;
    }
    else if (addr == ENSM_CONFIG_1)
    {
        update_state();
    }
}

/* Gives the value of a register. The driver cannot change the status bits. */
static uint8_t
read_reg(uint16_t addr)
{
    switch (addr)
    {
        case PRODUCT_ID:
            return model.regs[addr];
        case BBPLL_STATUS:
            return model.no_lock ? 0 : 0x80;
        case QUAD_CAL_TX1:
            return model.quad_bits[0];
        case QUAD_CAL_TX2:
            return model.quad_bits[1];
        case RX_CAL_STATUS:
        case TX_CAL_STATUS:
            return 0x80;
        case RX_VCO_STATUS:
            return model.no_rx_lock ? 0 : 0x02;
        case TX_VCO_STATUS:
            return model.no_tx_lock ? 0 : 0x02;
        case OVRG_SIGS_RX1:
            return model.over_range[0];
        case OVRG_SIGS_RX2:
            return model.over_range[1];
        case GAIN_RX1:
            return model.regs[MANUAL_GAIN_RX1] & 0x7f;
        case GAIN_RX2:
            return model.regs[MANUAL_GAIN_RX2] & 0x7f;
        default:
            return model.regs[addr];
    }
}

static int
record(bool write, uint16_t addr, uint8_t data)
{
    if (model.use_gate)
    {
        model.use_gate = false;
        k_sem_give(&model_waits);
        k_sem_take(&model_gate, K_FOREVER);
    }
    if (model.num_accesses < MODEL_MAX_LOG)
    {
        model.log[model.num_accesses] =
            (model_access_t){ .write = write, .addr = addr, .data = data };
    }
    model.num_accesses++;

    if (addr >= MODEL_NUM_REGS)
    {
        return -EINVAL;
    }
    return (model.num_accesses == model.fail_at) ? -ETIMEDOUT : 0;
}

int
__wrap_ad9361_periph_regRead(uint16_t addr, uint8_t *data)
{
    int ret = record(false, addr, 0);

    if (ret == 0)
    {
        *data = read_reg(addr);
    }
    return ret;
}

int
__wrap_ad9361_periph_regWrite(uint16_t addr, uint8_t data)
{
    int ret = record(true, addr, data);

    if (ret == 0)
    {
        write_reg(addr, data);
    }
    return ret;
}

/* The same sequence as the function in ad9361_periph. */
int
__wrap_ad9361_periph_resetPeakDetectors(bool rx1, bool rx2)
{
    uint8_t mask = (rx1 ? PD_RESET_RX1 : 0) | (rx2 ? PD_RESET_RX2 : 0);
    uint8_t reg;
    int ret = __wrap_ad9361_periph_regRead(PD_RESET, &reg);

    if (ret == 0)
    {
        ret = __wrap_ad9361_periph_regWrite(PD_RESET, reg | mask);
    }
    if (ret == 0)
    {
        ret = __wrap_ad9361_periph_regWrite(PD_RESET, reg);
    }
    return ret;
}

int
__wrap_ad9361_periph_setChipRun(bool run)
{
    if (model.chip_run && !run)
    {
        model.num_resets++;
        reset_regs();
    }
    model.chip_run = run;
    return 0;
}

int
__wrap_ad9361_periph_setMmcmReset(bool reset)
{
    model.mmcm_run = !reset;
    return 0;
}

int
__wrap_ad9361_periph_isLocked(bool *locked)
{
    *locked = model.mmcm_run && model.chip_run && !model.no_mmcm_lock;
    return 0;
}

int
__wrap_ad9361_periph_setTrxExtCtrl(bool enable)
{
    model.ext_ctrl = enable;
    return 0;
}

int
__wrap_ad9361_periph_setRxOn(bool on)
{
    model.rx_on = on;
    update_state();
    use_held_gains();
    return 0;
}

int
__wrap_ad9361_periph_setTxOn(bool on)
{
    /* In TDD, TXNRX must not change while ENABLE is high. */
    if ((on != model.tx_on) && model.rx_on &&
        !(model.regs[ENSM_MODE] & FDD_MODE) &&
        (model.regs[ENSM_CONFIG_1] & PIN_CTRL))
    {
        model.num_pin_errors++;
    }
    model.tx_on = on;
    update_state();
    return 0;
}

int
__wrap_ad9361_periph_init(fpga_reg_t *reg)
{
    return (reg == NULL) ? -EINVAL : model_periph_ret;
}

/* The pins show the flags only with the correct pointer. */
int
__wrap_ad9361_periph_getOverRange(ad9361_periph_overrange_t *flags, bool clear)
{
    bool pins = (model.regs[CTRL_OUT_POINTER] == 0x03);

    zassert_false(clear);
    if (model.pins_fail)
    {
        return -EIO;
    }
    flags->rx1_lmt_high = pins && (model.over_range[0] & 0x10);
    flags->rx1_adc_high = pins && (model.over_range[0] & 0x04);
    flags->rx2_lmt_high = pins && (model.over_range[1] & 0x10);
    flags->rx2_adc_high = pins && (model.over_range[1] & 0x04);
    return 0;
}

void
model_init_if(void)
{
    static fpga_reg_t reg;
    static bool done;
    const ad9361_if_cfg_t cfg = {
        .bandwidth = AD9361_IF_BW_20M,
        .rx_lo_hz  = 915000000,
        .tx_lo_hz  = 915000000,
    };

    if (done)
    {
        return;
    }
    done = true;
    zassert_equal(ad9361_if_configure(&cfg), -ENODEV);
    zassert_equal(ad9361_if_init(NULL), -EINVAL);
    model_periph_ret = -ETIMEDOUT;
    zassert_equal(ad9361_if_init(&reg), -ETIMEDOUT);
    zassert_equal(ad9361_if_configure(&cfg), -ENODEV);
    model_periph_ret = 0;
    zassert_ok(ad9361_if_init(&reg));
}
