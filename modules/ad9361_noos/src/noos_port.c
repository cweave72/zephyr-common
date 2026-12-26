/*******************************************************************************
 *  @file: noos_port.c
 *
 *  @brief: The no-OS platform functions that the AD9361 driver calls.
 *
 *  The SPI functions and the reset GPIO use the ad9361_periph module. The
 *  board has one RFIC. Thus the descriptors are static, and the platform_ops
 *  of the no-OS parameters have no function.
*******************************************************************************/
#include <errno.h>
#include <stdint.h>
#include <stdbool.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include "no_os_spi.h"
#include "no_os_gpio.h"
#include "no_os_delay.h"
#include "ad9361_periph.h"

LOG_MODULE_REGISTER(ad9361_noos, CONFIG_AD9361_NOOS_LOG_LEVEL);

/* AD9361 SPI command (2 bytes, MSB first).
  [15]    1 = write. 0 = read.
  [14:12] Number of data bytes - 1.
  [11:10] Not used.
  [9:0]   Address of the first data byte. The address of each subsequent byte
          is 1 less. */
#define SPI_CMD_LEN             2
#define SPI_CMD_WRITE           0x8000
#define SPI_CMD_NUM(cmd)        ((((cmd) >> 12) & 0x7) + 1)
#define SPI_CMD_ADDR(cmd)       ((cmd) & 0x3ff)

/* GPIO number of an unused pin, and of the reset pin. The values are equal to
   AD9361_NOOS_GPIO_NONE and AD9361_NOOS_GPIO_RESETB in ad9361_noos.h. */
#define GPIO_NONE               (-1)
#define GPIO_RESETB             0

/* Shorter delays do not release the CPU. */
#define MIN_SLEEP_US            100

static struct no_os_spi_desc spi_desc;
static struct no_os_gpio_desc resetb_desc;
static uint32_t spi_errors;

/******************************************************************************
    [docimport ad9361_noos_getSpiErrors]
*//**
    @brief Gets the number of SPI transfers that failed since the last SPI
    initialization. ad9361_init() initializes the SPI. The no-OS driver
    ignores the return value of many register writes. Thus make sure that the
    number is 0 after ad9361_init().
    @return The number of failed transfers.
******************************************************************************/
uint32_t
ad9361_noos_getSpiErrors(void)
{
    return spi_errors;
}

/******************************************************************************
    no_os_spi_init
*//**
    @brief Gives the SPI descriptor. The parameters have no function.
******************************************************************************/
int32_t
no_os_spi_init(
    struct no_os_spi_desc **desc,
    const struct no_os_spi_init_param *param)
{
    ARG_UNUSED(param);

    spi_errors = 0;
    *desc = &spi_desc;
    return 0;
}

/******************************************************************************
    no_os_spi_remove
******************************************************************************/
int32_t
no_os_spi_remove(struct no_os_spi_desc *desc)
{
    ARG_UNUSED(desc);
    return 0;
}

/******************************************************************************
    no_os_spi_write_and_read
*//**
    @brief Performs one AD9361 SPI transfer. The HDL moves one data byte for
    each transaction. Thus the function divides the transfer into single
    register accesses.
    @param[in] desc  Not used.
    @param[in,out] data  The command (2 bytes) and the data bytes. A read
    replaces the data bytes.
    @param[in] bytes_number  Number of bytes in data.
    @return 0 on success, negative errno on error. After an error, there are
    no more accesses.
******************************************************************************/
int32_t
no_os_spi_write_and_read(
    struct no_os_spi_desc *desc,
    uint8_t *data,
    uint16_t bytes_number)
{
    uint16_t cmd;
    uint16_t addr;
    uint32_t num;
    int ret = 0;

    ARG_UNUSED(desc);

    if (bytes_number <= SPI_CMD_LEN)
    {
        spi_errors++;
        return -EINVAL;
    }

    cmd = ((uint16_t)data[0] << 8) | data[1];
    addr = SPI_CMD_ADDR(cmd);
    num = SPI_CMD_NUM(cmd);
    data += SPI_CMD_LEN;

    if ((num != (uint32_t)(bytes_number - SPI_CMD_LEN)) || (num > addr + 1U))
    {
        LOG_ERR("Invalid SPI transfer: cmd=0x%04x, bytes=%u", cmd,
            bytes_number);
        spi_errors++;
        return -EINVAL;
    }

    for (uint32_t i = 0; (i < num) && (ret == 0); i++)
    {
        if ((cmd & SPI_CMD_WRITE) != 0)
        {
            ret = ad9361_periph_regWrite(addr - i, data[i]);
        }
        else
        {
            ret = ad9361_periph_regRead(addr - i, &data[i]);
        }
    }

    if (ret != 0)
    {
        spi_errors++;
    }
    return ret;
}

/******************************************************************************
    no_os_gpio_get
*//**
    @brief Gives the descriptor of a pin. Only the reset pin is available.
    @return 0 on success. -ENODEV for other pins. *desc is then NULL.
******************************************************************************/
int32_t
no_os_gpio_get(
    struct no_os_gpio_desc **desc,
    const struct no_os_gpio_init_param *param)
{
    *desc = NULL;

    if ((param == NULL) || (param->number != GPIO_RESETB))
    {
        LOG_ERR("GPIO %d is not available.",
            (param != NULL) ? (int)param->number : GPIO_NONE);
        return -ENODEV;
    }

    resetb_desc.number = param->number;
    *desc = &resetb_desc;
    return 0;
}

/******************************************************************************
    no_os_gpio_get_optional
*//**
    @brief Gives the descriptor of a pin, or NULL for an unused pin.
******************************************************************************/
int32_t
no_os_gpio_get_optional(
    struct no_os_gpio_desc **desc,
    const struct no_os_gpio_init_param *param)
{
    if ((param == NULL) || (param->number == GPIO_NONE))
    {
        *desc = NULL;
        return 0;
    }

    return no_os_gpio_get(desc, param);
}

/******************************************************************************
    no_os_gpio_remove
******************************************************************************/
int32_t
no_os_gpio_remove(struct no_os_gpio_desc *desc)
{
    ARG_UNUSED(desc);
    return 0;
}

/******************************************************************************
    no_os_gpio_set_value
*//**
    @brief Sets the level of a pin. An unused pin (NULL) has no effect.
******************************************************************************/
int32_t
no_os_gpio_set_value(struct no_os_gpio_desc *desc, uint8_t value)
{
    if (desc == NULL)
    {
        return 0;
    }

    /* RESETB is active low. */
    return ad9361_periph_setChipRun(value != NO_OS_GPIO_LOW);
}

/******************************************************************************
    no_os_gpio_direction_output
*//**
    @brief Sets the level of a pin. The reset pin is always an output.
******************************************************************************/
int32_t
no_os_gpio_direction_output(struct no_os_gpio_desc *desc, uint8_t value)
{
    return no_os_gpio_set_value(desc, value);
}

/******************************************************************************
    no_os_gpio_direction_input
*//**
    @brief There are no input pins.
******************************************************************************/
int32_t
no_os_gpio_direction_input(struct no_os_gpio_desc *desc)
{
    return (desc == NULL) ? 0 : -ENOTSUP;
}

/******************************************************************************
    no_os_udelay
*//**
    @brief Waits for usecs or more. A long delay releases the CPU.
******************************************************************************/
void
no_os_udelay(uint32_t usecs)
{
    int32_t left;

    if (usecs < MIN_SLEEP_US)
    {
        k_busy_wait(usecs);
        return;
    }

    /* k_usleep() returns the time that is left if k_wakeup() stops it. */
    left = (int32_t)MIN(usecs, (uint32_t)INT32_MAX);
    while (left > 0)
    {
        left = k_usleep(left);
    }
}

/******************************************************************************
    no_os_mdelay
*//**
    @brief Waits for msecs or more. Releases the CPU.
******************************************************************************/
void
no_os_mdelay(uint32_t msecs)
{
    int32_t left = (int32_t)MIN(msecs, (uint32_t)INT32_MAX);

    while (left > 0)
    {
        left = k_msleep(left);
    }
}
