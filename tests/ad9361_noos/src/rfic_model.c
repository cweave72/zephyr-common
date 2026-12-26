/*******************************************************************************
 *  @file: rfic_model.c
 *
 *  @brief: Model of the RFIC registers.
*******************************************************************************/
#include <errno.h>
#include <string.h>
#include "rfic_model.h"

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
#define MANUAL_GAIN_RX1 0x109

#define FDD_MODE        0x01
#define FDD_EXT_CTRL    0x80
#define TO_ALERT        0x01
#define FORCE_ALERT     0x04
#define FORCE_TX_ON     0x20
#define STATE_ALERT     0x5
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
    reset_regs();
}

/* Applies a write to a register that has a function. */
static void
write_reg(uint16_t addr, uint8_t data)
{
    /* In FDD independent mode, the chip uses a new RX gain only when RX is on.
       Until then, a read gives the old gain. */
    if ((addr == MANUAL_GAIN_RX1) && !model.rx_on &&
        (model.regs[ENSM_CONFIG_2] & FDD_EXT_CTRL))
    {
        model.held_gain = data;
        model.gain_is_held = true;
        return;
    }

    model.regs[addr] = data;

    if (addr == CALIB_CTRL)
    {
        model.cals |= data;
        model.regs[addr] = 0;
    }
    else if (addr == ENSM_CONFIG_1)
    {
        if ((data & FORCE_TX_ON) && (model.regs[ENSM_MODE] & FDD_MODE))
        {
            model.regs[STATE] = STATE_FDD;
        }
        else if (data & (FORCE_ALERT | TO_ALERT))
        {
            model.regs[STATE] = STATE_ALERT;
        }
        else
        {
            model.regs[STATE] = 0;
        }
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
        case QUAD_CAL_TX2:
            return 0x03;
        case RX_CAL_STATUS:
        case TX_CAL_STATUS:
            return 0x80;
        case RX_VCO_STATUS:
        case TX_VCO_STATUS:
            return 0x02;
        case GAIN_RX1:
            return model.regs[MANUAL_GAIN_RX1] & 0x7f;
        default:
            return model.regs[addr];
    }
}

static int
record(bool write, uint16_t addr, uint8_t data)
{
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
    return enable ? -ENOTSUP : 0;
}

int
__wrap_ad9361_periph_setRxOn(bool on)
{
    model.rx_on = on;
    if (on && model.gain_is_held)
    {
        model.regs[MANUAL_GAIN_RX1] = model.held_gain;
        model.gain_is_held = false;
    }
    return 0;
}

int
__wrap_ad9361_periph_setTxOn(bool on)
{
    model.tx_on = on;
    return 0;
}
