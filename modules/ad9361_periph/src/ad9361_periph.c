/*******************************************************************************
 *  @file: ad9361_periph.c
 *  
 *  @brief: Peripheral driver for WbAD9361 FPGA module.
*******************************************************************************/
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <zephyr/logging/log.h>
#include "fpga_reg.h"
#include "SwTimer.h"
#include "ad9361_periph.h"

LOG_MODULE_REGISTER(ad9361, CONFIG_AD9361_PERIPH_LOG_LEVEL);

/* Register map (byte offsets).
SPI_CTRL (0x00): SPI command.
  A write starts one transaction.
  A write during a busy transaction sets Err_o and has no effect.
  A read returns all 32 bits of the last accepted command.
  [31:24] Reserved.
  [23]    W_NR    1 = chip register write. 0 = chip register read.
  [22:18] Reserved.
  [17:8]  ADDR    Chip register address.
  [7:0]   WRDATA  Chip register write data.

SPI_STATUS (0x04): SPI status.
  A write sets Err_o.
  [31:9]  Reserved.
  [8]     BUSY    1 = transaction in progress.
  [7:0]   RDDATA  Data from the last read. Read when BUSY = 0.

SPI_CLKDIV (0x08): SPI clock divider.
  Change this register only when BUSY = 0.
  [31:8]  Reserved.
  [7:0]   DIV     Spi_Clk period = 2 * (DIV + 1) SysClk cycles.

CONTROL (0x0C): Reset and enable control. Maskselect write: bit 0 gives the new
value of the bits that bits 31..1 select. The other bits do not change.
  [31:6]  Reserved.
  [5]     TRX_EXT   0 = the bits RX_ON and TX_ON control Enable and TxNRx.
                    1 = the ports Rx_on and Tx_on control Enable and TxNRx.
  [4]     TX_ON     TxNRx level when TRX_EXT = 0.
  [3]     RX_ON     Enable level when TRX_EXT = 0.
  [2]     MMCM_RST  1 = hold the MMCM and RF domain in reset.
  [1]     CHIP_RUN  0 = drive Rfic_Reset_n low. 1 = drive Rfic_Reset_n high.
  [0]     STATE     Write: new value of the selected bits. Read: 0.

STATUS (0x10): Interface status.
  RX_OVF and TX_UNF stay set until software clears them or the RF domain
  resets. A clear operation crosses to RfClk and requires a running DataClk.
  [31:16] Reserved.
  [15:8]  CTRL_OUT RO. Levels of the CtrlOut pins.
  [7:3]   Reserved.
  [2]     TX_UNF  W1C. 1 = TX FIFO was empty after the first TX sample.
  [1]     RX_OVF  W1C. 1 = RX FIFO was full and the module dropped a sample.
  [0]     LOCKED  RO.  1 = MMCM is locked. */
#define PERIPH_SPI_CTRL         0x0
#define PERIPH_SPI_STATUS       0x4
#define PERIPH_SPI_CLKDIV       0x8
#define PERIPH_CONTROL          0xc
#define PERIPH_STATUS           0x10
#define REG_SPACE_SIZE          0x14

/* Bit masks for SPI_CTRL reg */
#define PERIPH_SPI_CTRL_W_NR   ((uint32_t)(0x1 << 23))
#define PERIPH_SPI_CTRL_ADDR_MAX   0x3ff
#define PERIPH_SPI_CTRL_READ_PACK(addr)\
    (((uint32_t)(addr) & PERIPH_SPI_CTRL_ADDR_MAX) << 8)
#define PERIPH_SPI_CTRL_WRITE_PACK(addr, data)\
    (PERIPH_SPI_CTRL_W_NR | PERIPH_SPI_CTRL_READ_PACK(addr) |\
    ((uint32_t)(data) & 0xff))

/* Bit masks for SPI_STATUS reg */
#define PERIPH_SPI_STATUS_BUSY   ((uint32_t)(0x1 << 8))

/* Bit masks for CONTROL reg */
#define PERIPH_CONTROL_CHIP_RUN     ((uint32_t)(0x1 << 1))
#define PERIPH_CONTROL_MMCM_RESET   ((uint32_t)(0x1 << 2))
#define PERIPH_CONTROL_RX_ON        ((uint32_t)(0x1 << 3))
#define PERIPH_CONTROL_TX_ON        ((uint32_t)(0x1 << 4))
#define PERIPH_CONTROL_TRX_EXT      ((uint32_t)(0x1 << 5))

/* Bit masks for STATUS reg */
#define PERIPH_STATUS_TXUNF         ((uint32_t)(0x1) << 2)
#define PERIPH_STATUS_RXOVF         ((uint32_t)(0x1) << 1)
#define PERIPH_STATUS_MMCM_LOCKED   ((uint32_t)(0x1))
#define PERIPH_STATUS_CTRL_OUT_GET(status)  ((uint8_t)((status) >> 8))

/* CtrlOut pins when the RFIC register 0x035 is
   AD9361_PERIPH_CTRL_OUT_OVERRANGE. */
#define CTRL_OUT_RX1_LMT_HIGH       (0x1 << 6)
#define CTRL_OUT_RX1_ADC_HIGH       (0x1 << 5)
#define CTRL_OUT_RX2_LMT_HIGH       (0x1 << 2)
#define CTRL_OUT_RX2_ADC_HIGH       (0x1 << 1)

/* RFIC register with the resets of the peak detectors. Bits 5..0 are the small
   LMT threshold. */
#define RFIC_REG_PD_RESET           0x107
#define RFIC_PD_RESET_RX1           (0x1 << 6)
#define RFIC_PD_RESET_RX2           (0x1 << 7)

/* Time limit of one SPI transaction. The maximum is approximately 128 us
   (DIV = 255, 100 MHz SysClk). */
#define SPI_TIMEOUT_US              200

/* Macros for register access. */
#define PERIPH_POKE(offset, val)\
    fpga_reg_write32(fpga_reg, (offset), (val))

#define PERIPH_PEEK(offset, pval)\
    fpga_reg_read32(fpga_reg, (offset), (pval))

#define PERIPH_POKE_BIT(offset, mask, state)\
    fpga_reg_writebit(fpga_reg, (offset), (mask), (state))

static fpga_reg_t *fpga_reg = NULL;

static K_MUTEX_DEFINE(mut);
#define lock()      k_mutex_lock(&mut, K_FOREVER)
#define unlock()    k_mutex_unlock(&mut)

/******************************************************************************
    check_init
*//**
    @brief Checks that the driver is initialized. Call with the lock held.
    @return 0 on success. -EINVAL if the driver is not initialized.
******************************************************************************/
static int
check_init(void)
{
    if (fpga_reg == NULL)
    {
        LOG_ERR("Driver is not initialized.");
        return -EINVAL;
    }

    return 0;
}

/******************************************************************************
    wait_spi_idle
*//**
    @brief Waits until no SPI transaction is in progress. Call with the lock
    held.
    @param[out] status  Last value of SPI_STATUS.
    @return 0 on success. -ETIMEDOUT if BUSY stays 1.
******************************************************************************/
static int
wait_spi_idle(uint32_t *status)
{
    SwTimer timer;
    bool expired;
    int ret;

    SwTimer_setUs(&timer, SPI_TIMEOUT_US);
    do
    {
        /* Test the timer before the read. Another thread can run for longer
           than the time limit. The last read then still finds BUSY = 0. */
        expired = SwTimer_test(&timer);

        if ((ret = PERIPH_PEEK(PERIPH_SPI_STATUS, status)) < 0)
        {
            return ret;
        }

        if (!(*status & PERIPH_SPI_STATUS_BUSY))
        {
            return 0;
        }
    } while (!expired);

    return -ETIMEDOUT;
}

/******************************************************************************
    write_spi_reg
*//**
    @brief Writes SPI_CTRL or SPI_CLKDIV when BUSY = 0. Call with the lock
    held. A write to SPI_CTRL when BUSY = 1 causes a bus error. The SPI can be
    busy here after a timeout of the last transaction.
    @param[in] offset  Register offset.
    @param[in] val  Value to write.
    @return 0 on success. -EINVAL if the driver is not initialized. -EBUSY if
    BUSY stays 1. There is no write on error.
******************************************************************************/
static int
write_spi_reg(uint32_t offset, uint32_t val)
{
    uint32_t status;
    int ret;

    if ((ret = check_init()) < 0)
    {
        return ret;
    }

    if ((ret = wait_spi_idle(&status)) < 0)
    {
        return (ret == -ETIMEDOUT) ? -EBUSY : ret;
    }

    return PERIPH_POKE(offset, val);
}

/******************************************************************************
    set_control
*//**
    @brief Sets or clears bits of the CONTROL register with one maskselect
    write. The other bits do not change.
    @param[in] mask  Bits to change.
    @param[in] state  true: set the bits. false: clear the bits.
    @return 0 on success, negative errno on error.
******************************************************************************/
static int
set_control(uint32_t mask, bool state)
{
    int ret;

    lock();
    if ((ret = check_init()) == 0)
    {
        ret = PERIPH_POKE_BIT(PERIPH_CONTROL, mask, state ? 1 : 0);
    }
    unlock();

    if (ret < 0)
    {
        LOG_ERR("CONTROL access failed: %d", ret);
    }
    return ret;
}

/******************************************************************************
    [docimport ad9361_periph_setClkDiv]
*//**
    @brief Sets the SPI clock divider.
    @param[in] divider  Clock divider. Spi clk period = 2*(divider+1) system
    clock cycles. Try divider=8 for 18 system ticks per Spi clock period.
    @return 0 on success. -EINVAL if the driver is not initialized. -EBUSY if
    the last SPI transaction does not complete.
******************************************************************************/
int
ad9361_periph_setClkDiv(uint8_t divider)
{
    int ret;

    lock();
    ret = write_spi_reg(PERIPH_SPI_CLKDIV, (uint32_t)divider);
    unlock();

    if (ret < 0)
    {
        LOG_ERR("setClkDiv failed: %d", ret);
    }
    return ret;
}

/******************************************************************************
    [docimport ad9361_periph_regWrite]
*//**
    @brief Performs an RFIC register write.
    @param[in] addr  RFIC addr (0 to 0x3ff).
    @param[in] data  Data to write.
    @return 0 on success. -EINVAL if addr is out of range or the driver is not
    initialized. -EBUSY if the last SPI transaction does not complete.
    -ETIMEDOUT if this SPI transaction does not complete.
******************************************************************************/
int
ad9361_periph_regWrite(uint16_t addr, uint8_t data)
{
    uint32_t reg = PERIPH_SPI_CTRL_WRITE_PACK(addr, data);
    uint32_t status;
    int ret;

    if (addr > PERIPH_SPI_CTRL_ADDR_MAX)
    {
        LOG_ERR("regWrite: addr=0x%04x is out of range.", addr);
        return -EINVAL;
    }

    lock();
    if ((ret = write_spi_reg(PERIPH_SPI_CTRL, reg)) < 0)
    {
        LOG_ERR("regWrite failed: SPI_CTRL write=%d", ret);
        goto exit;
    }

    /* Wait until transaction complete. */
    if ((ret = wait_spi_idle(&status)) < 0)
    {
        LOG_ERR("regWrite failed: ret=%d; addr=0x%04x; data=0x%02x",
            ret, addr, data);
    }

exit:
    unlock();
    return ret;
}

/******************************************************************************
    [docimport ad9361_periph_regRead]
*//**
    @brief Performs an RFIC register read.
    @param[in] addr  RFIC addr (0 to 0x3ff).
    @param[out] data  Returned read data. Does not change on error.
    @return 0 on success. -EINVAL if addr is out of range or the driver is not
    initialized. -EBUSY if the last SPI transaction does not complete.
    -ETIMEDOUT if this SPI transaction does not complete.
******************************************************************************/
int
ad9361_periph_regRead(uint16_t addr, uint8_t *data)
{
    uint32_t reg = PERIPH_SPI_CTRL_READ_PACK(addr);
    uint32_t status;
    int ret;

    if (addr > PERIPH_SPI_CTRL_ADDR_MAX)
    {
        LOG_ERR("regRead: addr=0x%04x is out of range.", addr);
        return -EINVAL;
    }

    lock();
    /* Start the SPI read cycle. */
    if ((ret = write_spi_reg(PERIPH_SPI_CTRL, reg)) < 0)
    {
        LOG_ERR("regRead failed: SPI_CTRL write=%d", ret);
        goto exit;
    }

    /* Wait until transaction complete. */
    if ((ret = wait_spi_idle(&status)) < 0)
    {
        LOG_ERR("regRead failed: ret=%d; addr=0x%04x", ret, addr);
        goto exit;
    }

    /* Return lower byte as the data read. */
    *data = (uint8_t)(status & 0xff);

exit:
    unlock();
    return ret;
}

/******************************************************************************
    [docimport ad9361_periph_setChipRun]
*//**
    @brief Controls the reset pin of the RFIC. The FPGA reset holds the RFIC in
    reset. Set run to true before the first RFIC register access.
    @param[in] run  true: release the RFIC from reset. false: hold the RFIC in
    reset.
    @return 0 on success. -EINVAL if the driver is not initialized.
******************************************************************************/
int
ad9361_periph_setChipRun(bool run)
{
    return set_control(PERIPH_CONTROL_CHIP_RUN, run);
}

/******************************************************************************
    [docimport ad9361_periph_setMmcmReset]
*//**
    @brief Controls the reset of the MMCM and the RF domain. The FPGA reset
    holds them in reset. Release the reset only when DataClk runs.
    @param[in] reset  true: hold in reset. false: release from reset.
    @return 0 on success. -EINVAL if the driver is not initialized.
******************************************************************************/
int
ad9361_periph_setMmcmReset(bool reset)
{
    return set_control(PERIPH_CONTROL_MMCM_RESET, reset);
}

/******************************************************************************
    [docimport ad9361_periph_setTrxExtCtrl]
*//**
    @brief Selects the source of the ENABLE and TXNRX pins of the RFIC. The FPGA
    reset selects setRxOn and setTxOn.
    @param[in] enable  true: the HDL ports Rx_on and Tx_on control the pins.
    false: setRxOn and setTxOn control the pins.
    @return 0 on success. -EINVAL if the driver is not initialized.
******************************************************************************/
int
ad9361_periph_setTrxExtCtrl(bool enable)
{
    return set_control(PERIPH_CONTROL_TRX_EXT, enable);
}

/******************************************************************************
    [docimport ad9361_periph_setRxOn]
*//**
    @brief Controls the ENABLE pin of the RFIC. In FDD independent mode, the pin
    turns the receiver on and off. The pin changes only while the MMCM is
    locked. The value has no effect while the
    HDL ports control the pin (setTrxExtCtrl).
    @param[in] on  true: drive the pin high. false: drive the pin low.
    @return 0 on success. -EINVAL if the driver is not initialized.
******************************************************************************/
int
ad9361_periph_setRxOn(bool on)
{
    return set_control(PERIPH_CONTROL_RX_ON, on);
}

/******************************************************************************
    [docimport ad9361_periph_setTxOn]
*//**
    @brief Controls the TXNRX pin of the RFIC. In FDD independent mode, the pin
    turns the transmitter on and off. The pin changes only while the MMCM is
    locked. The value has no effect while the
    HDL ports control the pin (setTrxExtCtrl).
    @param[in] on  true: drive the pin high. false: drive the pin low.
    @return 0 on success. -EINVAL if the driver is not initialized.
******************************************************************************/
int
ad9361_periph_setTxOn(bool on)
{
    return set_control(PERIPH_CONTROL_TX_ON, on);
}

/******************************************************************************
    [docimport ad9361_periph_isLocked]
*//**
    @brief Reads the lock state of the MMCM. The MMCM locks only when DataClk
    runs at the frequency of the HDL design and the MMCM reset is released.
    @param[out] locked  true if the MMCM is locked. Does not change on error.
    @return 0 on success. -EINVAL if the driver is not initialized.
******************************************************************************/
int
ad9361_periph_isLocked(bool *locked)
{
    uint32_t status;
    int ret;

    lock();
    if (((ret = check_init()) == 0) &&
        ((ret = PERIPH_PEEK(PERIPH_STATUS, &status)) == 0))
    {
        *locked = ((status & PERIPH_STATUS_MMCM_LOCKED) != 0);
    }
    unlock();

    return ret;
}

/******************************************************************************
    [docimport ad9361_periph_getCtrlOut]
*//**
    @brief Reads the CtrlOut pins of the RFIC. The RFIC register 0x035 selects
    the signals on the pins.
    @param[out] value  Pin levels. Bit 0 is CtrlOut(0). Does not change on
    error.
    @return 0 on success. -EINVAL if the driver is not initialized.
    @note A bitstream without the field CTRL_OUT gives 0.
******************************************************************************/
int
ad9361_periph_getCtrlOut(uint8_t *value)
{
    uint32_t status;
    int ret;

    lock();
    if (((ret = check_init()) == 0) &&
        ((ret = PERIPH_PEEK(PERIPH_STATUS, &status)) == 0))
    {
        *value = PERIPH_STATUS_CTRL_OUT_GET(status);
    }
    unlock();

    return ret;
}

/******************************************************************************
    [docimport ad9361_periph_getOverRange]
*//**
    @brief Reads the over-range flags from the CtrlOut pins. The RFIC holds a
    flag until the RX gain changes or resetPeakDetectors() resets it. The read
    does not use SPI.
    @param[out] flags  Flags. Does not change if the read fails.
    @param[in] clear  true: also reset the peak detectors of the channels that
    have a flag. If no flag is set, there is no SPI transfer.
    @return 0 on success. -EINVAL if the driver is not initialized. Other
    negative errno if the reset fails. The flags are then correct.
    @note The flags are correct only if the RFIC register 0x035 is
    AD9361_PERIPH_CTRL_OUT_OVERRANGE. The function does not check this.
    @note With clear, the function can lose an over-range that occurs between
    the read and the reset. See also the note of resetPeakDetectors().
******************************************************************************/
int
ad9361_periph_getOverRange(ad9361_periph_overrange_t *flags, bool clear)
{
    uint8_t pins;
    int ret;

    lock();
    if ((ret = ad9361_periph_getCtrlOut(&pins)) == 0)
    {
        flags->rx1_lmt_high = ((pins & CTRL_OUT_RX1_LMT_HIGH) != 0);
        flags->rx1_adc_high = ((pins & CTRL_OUT_RX1_ADC_HIGH) != 0);
        flags->rx2_lmt_high = ((pins & CTRL_OUT_RX2_LMT_HIGH) != 0);
        flags->rx2_adc_high = ((pins & CTRL_OUT_RX2_ADC_HIGH) != 0);

        if (clear)
        {
            ret = ad9361_periph_resetPeakDetectors(
                flags->rx1_lmt_high || flags->rx1_adc_high,
                flags->rx2_lmt_high || flags->rx2_adc_high);
        }
    }
    unlock();

    return ret;
}

/******************************************************************************
    [docimport ad9361_periph_resetPeakDetectors]
*//**
    @brief Resets the peak detectors of the RFIC. This clears the over-range
    flags. A flag comes back immediately if the overload continues.
    @param[in] rx1  true: reset the detectors of RX1.
    @param[in] rx2  true: reset the detectors of RX2.
    @return 0 on success. The errors are the same as for regRead and regWrite.
    @note The function changes the RFIC register 0x107, which the no-OS driver
    also changes. If the application uses that driver, call this function from
    the thread that owns the driver, or use ad9361_if.
******************************************************************************/
int
ad9361_periph_resetPeakDetectors(bool rx1, bool rx2)
{
    uint8_t mask = (rx1 ? RFIC_PD_RESET_RX1 : 0) |
        (rx2 ? RFIC_PD_RESET_RX2 : 0);
    uint8_t reg;
    int ret;

    if (mask == 0)
    {
        return 0;
    }

    lock();
    if ((ret = ad9361_periph_regRead(RFIC_REG_PD_RESET, &reg)) == 0)
    {
        reg &= ~(RFIC_PD_RESET_RX1 | RFIC_PD_RESET_RX2);
        ret = ad9361_periph_regWrite(RFIC_REG_PD_RESET, reg | mask);

        /* Always release the reset. A write that failed can have an effect. */
        for (int i = 0; i < 2; i++)
        {
            int ret2 = ad9361_periph_regWrite(RFIC_REG_PD_RESET, reg);

            ret = (ret != 0) ? ret : ret2;
            if (ret2 == 0)
            {
                break;
            }
        }
    }
    unlock();

    return ret;
}

/******************************************************************************
    [docimport ad9361_periph_init]
*//**
    @brief Initializes the peripheral. Call before all other functions. After
    -EBUSY, the driver is not initialized. Call the function again.
    @param[in] reg  fpga_reg_t object of the controller registers
    (initialized, size 0x14 bytes or more).
    @return 0 on success. -EINVAL if reg is NULL, not mapped, or too small.
    -EBUSY if the last SPI transaction does not complete.
******************************************************************************/
int
ad9361_periph_init(fpga_reg_t *reg)
{
    int ret;

    if ((reg == NULL) || !reg->mapped || (reg->size < REG_SPACE_SIZE))
    {
        LOG_ERR("reg must be an initialized fpga_reg_t object of "
            "%u bytes or more.", (unsigned int)REG_SPACE_SIZE);
        return -EINVAL;
    }

    lock();
    fpga_reg = reg;

    /* Set the default SPI clock divider. */
    ret = ad9361_periph_setClkDiv(CONFIG_AD9361_PERIPH_SPICLK_DIV);
    if (ret < 0)
    {
        fpga_reg = NULL;
    }
    unlock();

    return ret;
}
