/*******************************************************************************
 *  @file: main.c
 *
 *  @brief: Tests for the ad9361_periph module.
 *
 *  QEMU has no PL. The linker option --wrap replaces the fpga_reg access
 *  functions with a model of the Wb_AD9361 registers and the RFIC registers.
 *  In the model, each SPI transaction keeps BUSY = 1 for spi_time_us.
*******************************************************************************/
#include <errno.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <zephyr/ztest.h>
#include "fpga_reg.h"
#include "ad9361_periph.h"

/* fpga_reg_init() maps this free DDR area. The model does not use it. */
#define TEST_BASE   0x10000000U
#define TEST_SIZE   0x1000U

/* Register map of the HDL module (byte offsets). */
#define SPI_CTRL_REG    0x0
#define SPI_STATUS_REG  0x4
#define SPI_CLKDIV_REG  0x8
#define CONTROL_REG     0xc
#define STATUS_REG      0x10
#define REG_SPACE_SIZE  0x14

#define SPI_CTRL_W_NR       BIT(23)
#define SPI_CTRL_ADDR(val)  (((val) >> 8) & 0x3ff)
#define SPI_STATUS_BUSY     BIT(8)
#define CONTROL_STATE       BIT(0)
#define CONTROL_CHIP_RUN    BIT(1)
#define CONTROL_MMCM_RST    BIT(2)
#define CONTROL_RX_ON       BIT(3)
#define CONTROL_TX_ON       BIT(4)
#define CONTROL_TRX_EXT     BIT(5)
#define STATUS_LOCKED       BIT(0)
#define STATUS_RX_OVF       BIT(1)
#define STATUS_CTRL_OUT(pins)   ((uint32_t)(pins) << 8)

/* RFIC register with the resets of the peak detectors. */
#define PD_RESET_ADDR       0x107
#define PD_RESET_RX1        BIT(6)
#define PD_RESET_RX2        BIT(7)
#define SMALL_LMT_THRESH    0x2b

/* Product ID register of the RFIC. */
#define ID_ADDR     0x037
#define ID_VAL      0x0a

/* SPI_TIMEOUT_US of the driver is 200. */
#define SPI_TIME_SHORT_US   5
#define SPI_TIME_LONG_US    2000
/* Longer than two time limits, but shorter than three. */
#define SPI_TIME_TIMEOUT_US 500

/* Number of functions that need an initialized driver. */
#define NUM_CALLS   12

static fpga_reg_t reg;

/* State of the model. */
static uint32_t regs[REG_SPACE_SIZE / 4];
static uint8_t chip[0x400];
static uint8_t spi_rddata;
static bool spi_active;
static uint32_t spi_start_cyc;
static uint32_t spi_busy_us;

/* Controls of the model. */
static uint32_t spi_time_us;
static uint32_t stall_at_poll;
static uint32_t slow_start;     /* SPI transfer that is slow (1 = first). */

/* Records of the model. */
static uint32_t num_starts;
static uint32_t num_polls;
static uint32_t num_bus_errors;
static uint32_t num_control_reads;
static uint32_t num_control_writes;
static uint8_t pd_resets;       /* Peak detector resets that software set. */

/* Results of the calls before the first init. */
static int uninit_ret[NUM_CALLS];

/* Completes the transaction after its time. Returns the BUSY state. */
static bool
model_busy(void)
{
    uint32_t cmd = regs[SPI_CTRL_REG / 4];

    if (spi_active &&
        (k_cyc_to_us_floor32(k_cycle_get_32() - spi_start_cyc) >= spi_busy_us))
    {
        spi_active = false;
        if ((cmd & SPI_CTRL_W_NR) != 0)
        {
            chip[SPI_CTRL_ADDR(cmd)] = (uint8_t)cmd;
            if (SPI_CTRL_ADDR(cmd) == PD_RESET_ADDR)
            {
                pd_resets |= cmd & (PD_RESET_RX1 | PD_RESET_RX2);
            }
        }
        else
        {
            spi_rddata = chip[SPI_CTRL_ADDR(cmd)];
        }
    }
    return spi_active;
}

int
__wrap_fpga_reg_readArray32(
    fpga_reg_t *r,
    uint32_t offset,
    uint32_t *dest,
    uint32_t len,
    bool keyhole)
{
    ARG_UNUSED(keyhole);

    /* -EFAULT is different from all the error codes of the driver. */
    if ((r != &reg) || (len != 1) || (offset >= REG_SPACE_SIZE))
    {
        return -EFAULT;
    }

    if (offset != SPI_STATUS_REG)
    {
        num_control_reads += (offset == CONTROL_REG) ? 1 : 0;
        *dest = regs[offset / 4];
        return 0;
    }

    num_polls++;
    *dest = model_busy() ? SPI_STATUS_BUSY : 0;
    *dest |= spi_rddata;

    /* Simulate a thread that runs for longer than the SPI time limit. */
    if (num_polls == stall_at_poll)
    {
        zassert_true((*dest & SPI_STATUS_BUSY) != 0);
        k_busy_wait(400);
    }
    return 0;
}

int
__wrap_fpga_reg_writeArray32(
    fpga_reg_t *r,
    uint32_t offset,
    const uint32_t *src,
    uint32_t len,
    bool keyhole)
{
    ARG_UNUSED(keyhole);

    if ((r != &reg) || (len != 1) || (offset >= REG_SPACE_SIZE))
    {
        return -EFAULT;
    }

    /* The HDL sets Err_o for SPI_CTRL. SPI_CLKDIV must not change. */
    if (((offset == SPI_CTRL_REG) || (offset == SPI_CLKDIV_REG)) &&
        model_busy())
    {
        num_bus_errors++;
        return 0;
    }

    /* Maskselect write. */
    if (offset == CONTROL_REG)
    {
        uint32_t mask = *src & ~CONTROL_STATE;

        num_control_writes++;
        if ((*src & CONTROL_STATE) != 0)
        {
            regs[offset / 4] |= mask;
        }
        else
        {
            regs[offset / 4] &= ~mask;
        }
        return 0;
    }

    regs[offset / 4] = *src;
    if (offset == SPI_CTRL_REG)
    {
        spi_active = true;
        spi_start_cyc = k_cycle_get_32();
        num_starts++;
        spi_busy_us = (num_starts == slow_start) ? SPI_TIME_TIMEOUT_US :
            spi_time_us;
    }
    return 0;
}

/* fpga_reg_writebit() calls the write function in its own source file. The
   linker does not replace that call. Thus the test also replaces this
   function. */
int
__wrap_fpga_reg_writebit(
    fpga_reg_t *r,
    uint32_t offset,
    uint32_t mask,
    uint8_t state)
{
    uint32_t val = mask | ((state != 0) ? CONTROL_STATE : 0);

    /* CONTROL is the only maskselect register. */
    if ((offset != CONTROL_REG) || (mask == 0) || ((mask & CONTROL_STATE) != 0))
    {
        return -EFAULT;
    }
    return __wrap_fpga_reg_writeArray32(r, offset, &val, 1, true);
}

/* Calls each function that needs an initialized driver. */
static void
call_all(int *ret)
{
    ad9361_periph_overrange_t flags;
    uint8_t data;
    bool locked;

    ret[0] = ad9361_periph_setClkDiv(3);
    ret[1] = ad9361_periph_regWrite(1, 1);
    ret[2] = ad9361_periph_regRead(1, &data);
    ret[3] = ad9361_periph_setChipRun(true);
    ret[4] = ad9361_periph_setMmcmReset(false);
    ret[5] = ad9361_periph_setRxOn(true);
    ret[6] = ad9361_periph_setTxOn(true);
    ret[7] = ad9361_periph_isLocked(&locked);
    ret[8] = ad9361_periph_setTrxExtCtrl(true);
    ret[9] = ad9361_periph_getCtrlOut(&data);
    ret[10] = ad9361_periph_getOverRange(&flags, false);
    ret[11] = ad9361_periph_resetPeakDetectors(true, true);
}

/* Runs one time, before the first init. */
static void *
setup(void)
{
    call_all(uninit_ret);
    return NULL;
}

static void
before_each(void *fixture)
{
    ARG_UNUSED(fixture);

    memset(regs, 0, sizeof(regs));
    memset(chip, 0, sizeof(chip));
    regs[CONTROL_REG / 4] = CONTROL_MMCM_RST;
    chip[ID_ADDR] = ID_VAL;
    chip[PD_RESET_ADDR] = SMALL_LMT_THRESH;
    pd_resets = 0;
    spi_rddata = 0;
    spi_active = false;
    spi_time_us = SPI_TIME_SHORT_US;
    stall_at_poll = 0;
    slow_start = 0;

    zassert_ok(fpga_reg_init(&reg, TEST_BASE, TEST_SIZE));
    zassert_ok(ad9361_periph_init(&reg));

    num_starts = 0;
    num_polls = 0;
    num_bus_errors = 0;
    num_control_reads = 0;
    num_control_writes = 0;
}

static void
after_each(void *fixture)
{
    ARG_UNUSED(fixture);

    fpga_reg_deinit(&reg);
    zassert_equal(num_bus_errors, 0, "write during a busy transaction");
}

ZTEST_SUITE(ad9361_periph_tests, NULL, setup, before_each, after_each, NULL);

ZTEST(ad9361_periph_tests, test_init)
{
    fpga_reg_t unmapped = { .size = TEST_SIZE };
    fpga_reg_t small;

    zassert_equal(regs[SPI_CLKDIV_REG / 4], CONFIG_AD9361_PERIPH_SPICLK_DIV);

    zassert_equal(ad9361_periph_init(NULL), -EINVAL);
    zassert_equal(ad9361_periph_init(&unmapped), -EINVAL);

    zassert_ok(fpga_reg_init(&small, TEST_BASE, REG_SPACE_SIZE - 4));
    zassert_equal(ad9361_periph_init(&small), -EINVAL);
    fpga_reg_deinit(&small);

    /* The smallest size that the driver accepts. */
    fpga_reg_deinit(&reg);
    zassert_ok(fpga_reg_init(&reg, TEST_BASE, REG_SPACE_SIZE));
    zassert_ok(ad9361_periph_init(&reg));
}

ZTEST(ad9361_periph_tests, test_not_initialized)
{
    ARRAY_FOR_EACH(uninit_ret, i)
    {
        zassert_equal(uninit_ret[i], -EINVAL, "call %u: %d",
            (unsigned int)i, uninit_ret[i]);
    }
}

/* The driver is not initialized after an init error. */
ZTEST(ad9361_periph_tests, test_init_busy)
{
    uint8_t data;
    int ret[NUM_CALLS];

    spi_time_us = SPI_TIME_LONG_US;
    zassert_equal(ad9361_periph_regRead(ID_ADDR, &data), -ETIMEDOUT);
    zassert_equal(ad9361_periph_init(&reg), -EBUSY);

    k_busy_wait(SPI_TIME_LONG_US);
    spi_time_us = SPI_TIME_SHORT_US;
    call_all(ret);
    ARRAY_FOR_EACH(ret, i)
    {
        zassert_equal(ret[i], -EINVAL, "call %u: %d", (unsigned int)i, ret[i]);
    }

    zassert_ok(ad9361_periph_init(&reg));
    zassert_ok(ad9361_periph_regRead(ID_ADDR, &data));
    zassert_equal(data, ID_VAL);
}

ZTEST(ad9361_periph_tests, test_read_write)
{
    uint8_t data = 0;

    zassert_ok(ad9361_periph_regRead(ID_ADDR, &data));
    zassert_equal(data, ID_VAL);

    /* The address has 10 bits. */
    zassert_ok(ad9361_periph_regWrite(0x233, 0xa5));
    zassert_equal(chip[0x233], 0xa5);
    zassert_equal(chip[0x033], 0);
    zassert_equal(num_starts, 2);
}

ZTEST(ad9361_periph_tests, test_addr_range)
{
    uint8_t data = 0x11;

    zassert_ok(ad9361_periph_regWrite(0x3ff, 0x5a));
    zassert_equal(chip[0x3ff], 0x5a);

    zassert_equal(ad9361_periph_regWrite(0x400, 1), -EINVAL);
    zassert_equal(ad9361_periph_regRead(0x400, &data), -EINVAL);
    zassert_equal(data, 0x11);
    zassert_equal(num_starts, 1);
}

/* The transaction is longer than the time limits of all the calls. */
ZTEST(ad9361_periph_tests, test_busy)
{
    uint8_t data = 0x11;

    spi_time_us = SPI_TIME_LONG_US;
    zassert_equal(ad9361_periph_regRead(ID_ADDR, &data), -ETIMEDOUT);
    zassert_equal(ad9361_periph_regWrite(1, 1), -EBUSY);
    zassert_equal(ad9361_periph_regRead(1, &data), -EBUSY);
    zassert_equal(ad9361_periph_setClkDiv(3), -EBUSY);

    zassert_equal(num_starts, 1);
    zassert_equal(regs[SPI_CLKDIV_REG / 4], CONFIG_AD9361_PERIPH_SPICLK_DIV);
    zassert_equal(data, 0x11);

    /* The driver operates again after the transaction. */
    k_busy_wait(SPI_TIME_LONG_US);
    spi_time_us = SPI_TIME_SHORT_US;
    zassert_ok(ad9361_periph_setClkDiv(3));
    zassert_equal(regs[SPI_CLKDIV_REG / 4], 3);
    zassert_ok(ad9361_periph_regRead(ID_ADDR, &data));
    zassert_equal(data, ID_VAL);
}

/* The last transaction completes while the next call waits. */
ZTEST(ad9361_periph_tests, test_recover)
{
    uint8_t data = 0;

    spi_time_us = 300;
    zassert_equal(ad9361_periph_regWrite(1, 0x55), -ETIMEDOUT);

    spi_time_us = SPI_TIME_SHORT_US;
    zassert_ok(ad9361_periph_regRead(1, &data));
    zassert_equal(data, 0x55);
}

/* The thread stops for longer than the time limit after it reads BUSY = 1.
   The driver must read BUSY again before it gives a timeout. */
ZTEST(ad9361_periph_tests, test_stall)
{
    uint8_t data = 0;

    spi_time_us = 100;
    stall_at_poll = 3;
    zassert_ok(ad9361_periph_regRead(ID_ADDR, &data));
    zassert_equal(data, ID_VAL);
    zassert_equal(num_polls, 4);
}

/* Each function changes only its bit of CONTROL. */
ZTEST(ad9361_periph_tests, test_control)
{
    uint32_t *control = &regs[CONTROL_REG / 4];

    zassert_ok(ad9361_periph_setChipRun(true));
    zassert_equal(*control, CONTROL_CHIP_RUN | CONTROL_MMCM_RST);
    zassert_ok(ad9361_periph_setMmcmReset(false));
    zassert_equal(*control, CONTROL_CHIP_RUN);
    zassert_ok(ad9361_periph_setMmcmReset(true));
    zassert_equal(*control, CONTROL_CHIP_RUN | CONTROL_MMCM_RST);
    zassert_ok(ad9361_periph_setChipRun(false));
    zassert_equal(*control, CONTROL_MMCM_RST);
    zassert_ok(ad9361_periph_setRxOn(true));
    zassert_equal(*control, CONTROL_MMCM_RST | CONTROL_RX_ON);
    zassert_ok(ad9361_periph_setTxOn(true));
    zassert_equal(*control, CONTROL_MMCM_RST | CONTROL_RX_ON | CONTROL_TX_ON);
    zassert_ok(ad9361_periph_setRxOn(false));
    zassert_equal(*control, CONTROL_MMCM_RST | CONTROL_TX_ON);
    zassert_ok(ad9361_periph_setTrxExtCtrl(true));
    zassert_equal(*control,
        CONTROL_MMCM_RST | CONTROL_TX_ON | CONTROL_TRX_EXT);
    zassert_ok(ad9361_periph_setTxOn(false));
    zassert_equal(*control, CONTROL_MMCM_RST | CONTROL_TRX_EXT);
    zassert_ok(ad9361_periph_setTrxExtCtrl(false));
    zassert_equal(*control, CONTROL_MMCM_RST);

    /* Each call is one write. There is no read. */
    zassert_equal(num_control_writes, 10);
    zassert_equal(num_control_reads, 0);
}

ZTEST(ad9361_periph_tests, test_is_locked)
{
    bool locked = true;

    /* The other status bits have no effect. */
    regs[STATUS_REG / 4] = STATUS_RX_OVF;
    zassert_ok(ad9361_periph_isLocked(&locked));
    zassert_false(locked);

    regs[STATUS_REG / 4] = STATUS_LOCKED;
    zassert_ok(ad9361_periph_isLocked(&locked));
    zassert_true(locked);
}

ZTEST(ad9361_periph_tests, test_ctrl_out)
{
    uint8_t pins = 0xff;

    zassert_ok(ad9361_periph_getCtrlOut(&pins));
    zassert_equal(pins, 0);

    /* The other bits of the register have no effect. */
    regs[STATUS_REG / 4] = 0xffff00ff | STATUS_CTRL_OUT(0xa5);
    zassert_ok(ad9361_periph_getCtrlOut(&pins));
    zassert_equal(pins, 0xa5);
    zassert_equal(num_starts, 0);
}

ZTEST(ad9361_periph_tests, test_over_range)
{
    ad9361_periph_overrange_t flags;

    for (uint32_t bit = 0; bit < 8; bit++)
    {
        memset(&flags, 0xff, sizeof(flags));
        regs[STATUS_REG / 4] = STATUS_LOCKED | STATUS_CTRL_OUT(BIT(bit));
        zassert_ok(ad9361_periph_getOverRange(&flags, false));
        zassert_equal(flags.rx1_lmt_high, bit == 6);
        zassert_equal(flags.rx1_adc_high, bit == 5);
        zassert_equal(flags.rx2_lmt_high, bit == 2);
        zassert_equal(flags.rx2_adc_high, bit == 1);
    }
    zassert_equal(num_starts, 0, "SPI transfer without clear");
}

ZTEST(ad9361_periph_tests, test_over_range_clear)
{
    static const struct
    {
        uint8_t pins;
        uint8_t resets;
    } cases[] = {
        {0x00, 0},
        {0x99, 0},      /* Pins without an over-range flag of this function. */
        {0x40, PD_RESET_RX1},
        {0x20, PD_RESET_RX1},
        {0x04, PD_RESET_RX2},
        {0x02, PD_RESET_RX2},
        {0x66, PD_RESET_RX1 | PD_RESET_RX2},
    };
    ad9361_periph_overrange_t flags;

    for (uint32_t i = 0; i < ARRAY_SIZE(cases); i++)
    {
        pd_resets = 0;
        num_starts = 0;
        regs[STATUS_REG / 4] = STATUS_CTRL_OUT(cases[i].pins);
        zassert_ok(ad9361_periph_getOverRange(&flags, true));
        zassert_equal(flags.rx1_lmt_high, (cases[i].pins & 0x40) != 0);
        zassert_equal(flags.rx2_adc_high, (cases[i].pins & 0x02) != 0);
        zassert_equal(pd_resets, cases[i].resets, "case %u", i);
        zassert_equal(num_starts, (cases[i].resets != 0) ? 3 : 0);
        zassert_equal(chip[PD_RESET_ADDR], SMALL_LMT_THRESH);
    }
}

ZTEST(ad9361_periph_tests, test_over_range_clear_error)
{
    ad9361_periph_overrange_t flags = {0};

    /* The SPI does not complete. The flags are correct. */
    spi_time_us = SPI_TIME_LONG_US;
    regs[STATUS_REG / 4] = STATUS_CTRL_OUT(0x40);
    zassert_equal(ad9361_periph_getOverRange(&flags, true), -ETIMEDOUT);
    zassert_true(flags.rx1_lmt_high);
    zassert_false(flags.rx1_adc_high);
    k_busy_wait(2 * SPI_TIME_LONG_US);
}

ZTEST(ad9361_periph_tests, test_reset_peak_detectors)
{
    zassert_ok(ad9361_periph_resetPeakDetectors(false, false));
    zassert_equal(num_starts, 0);

    zassert_ok(ad9361_periph_resetPeakDetectors(true, false));
    zassert_equal(pd_resets, PD_RESET_RX1);
    zassert_equal(chip[PD_RESET_ADDR], SMALL_LMT_THRESH);

    pd_resets = 0;
    zassert_ok(ad9361_periph_resetPeakDetectors(false, true));
    zassert_equal(pd_resets, PD_RESET_RX2);

    /* The function also releases a reset that was already set. */
    chip[PD_RESET_ADDR] = SMALL_LMT_THRESH | PD_RESET_RX2;
    zassert_ok(ad9361_periph_resetPeakDetectors(true, false));
    zassert_equal(chip[PD_RESET_ADDR], SMALL_LMT_THRESH);
}

/* An error at each step must not hold the detectors in reset. */
ZTEST(ad9361_periph_tests, test_reset_peak_detectors_error)
{
    uint8_t val;

    for (uint32_t step = 1; step <= 3; step++)
    {
        num_starts = 0;
        slow_start = step;
        zassert_equal(ad9361_periph_resetPeakDetectors(true, true),
            -ETIMEDOUT, "step %u", step);
        k_busy_wait(2 * SPI_TIME_TIMEOUT_US);
        slow_start = 0;
        zassert_ok(ad9361_periph_regRead(PD_RESET_ADDR, &val));
        zassert_equal(val, SMALL_LMT_THRESH, "step %u: 0x%02x", step, val);
    }
}
