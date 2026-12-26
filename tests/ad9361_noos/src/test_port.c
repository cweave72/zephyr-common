/*******************************************************************************
 *  @file: test_port.c
 *
 *  @brief: Tests for the platform functions of the ad9361_noos module.
*******************************************************************************/
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include "ad9361_noos.h"
#include "no_os_delay.h"
#include "rfic_model.h"

static struct no_os_spi_desc *spi;

static void
before_each(void *fixture)
{
    ARG_UNUSED(fixture);

    model_init();
    zassert_ok(no_os_spi_init(&spi, NULL));
    zassert_not_null(spi);
}

ZTEST_SUITE(ad9361_noos_port, NULL, NULL, before_each, NULL, NULL);

static void
check_access(uint32_t i, bool write, uint16_t addr, uint8_t data)
{
    zassert_equal(model.log[i].write, write, "access %u", i);
    zassert_equal(model.log[i].addr, addr, "access %u: addr 0x%03x", i,
        model.log[i].addr);
    zassert_equal(model.log[i].data, data, "access %u", i);
}

/* The functions of the no-OS driver make the SPI command. */
ZTEST(ad9361_noos_port, test_single)
{
    zassert_ok(ad9361_spi_write(spi, 0x3f5, 0xa5));
    zassert_equal(ad9361_spi_read(spi, 0x3f5), 0xa5);

    zassert_equal(model.num_accesses, 2);
    check_access(0, true, 0x3f5, 0xa5);
    check_access(1, false, 0x3f5, 0);
    zassert_equal(ad9361_noos_getSpiErrors(), 0);
}

ZTEST(ad9361_noos_port, test_multi_read)
{
    uint8_t buf[8];

    for (uint32_t i = 0; i < 8; i++)
    {
        model.regs[0x230 + i] = 0x10 + i;
    }

    /* The first byte is the register with the highest address. */
    zassert_ok(ad9361_spi_readm(spi, 0x237, buf, 8));
    zassert_equal(model.num_accesses, 8);
    for (uint32_t i = 0; i < 8; i++)
    {
        check_access(i, false, 0x237 - i, 0);
        zassert_equal(buf[i], 0x17 - i);
    }
}

ZTEST(ad9361_noos_port, test_multi_write)
{
    /* Write, 3 bytes, start address 0x275. */
    uint8_t data[] = { 0xa2, 0x75, 0x11, 0x22, 0x33 };

    zassert_ok(no_os_spi_write_and_read(spi, data, sizeof(data)));
    zassert_equal(model.num_accesses, 3);
    check_access(0, true, 0x275, 0x11);
    check_access(1, true, 0x274, 0x22);
    check_access(2, true, 0x273, 0x33);
}

ZTEST(ad9361_noos_port, test_invalid_transfer)
{
    /* Read, 3 bytes. */
    uint8_t data[] = { 0x20, 0x37, 0, 0, 0 };
    /* Read, 3 bytes, start address 1. The last address is less than 0. */
    uint8_t wrap[] = { 0x20, 0x01, 0, 0, 0 };

    zassert_equal(no_os_spi_write_and_read(spi, data, 2), -EINVAL);
    zassert_equal(no_os_spi_write_and_read(spi, data, 4), -EINVAL);
    zassert_equal(no_os_spi_write_and_read(spi, wrap, 5), -EINVAL);
    zassert_equal(model.num_accesses, 0);
    zassert_equal(ad9361_noos_getSpiErrors(), 3);
}

/* The transfer stops at the first error. */
ZTEST(ad9361_noos_port, test_spi_error)
{
    uint8_t buf[4];

    model.fail_at = 2;
    zassert_equal(ad9361_spi_readm(spi, 0x237, buf, 4), -ETIMEDOUT);
    zassert_equal(model.num_accesses, 2);
    zassert_equal(ad9361_noos_getSpiErrors(), 1);

    /* An initialization clears the count. */
    zassert_ok(no_os_spi_init(&spi, NULL));
    zassert_equal(ad9361_noos_getSpiErrors(), 0);
}

ZTEST(ad9361_noos_port, test_reset_pin)
{
    struct no_os_gpio_init_param param = { .number = AD9361_NOOS_GPIO_RESETB };
    struct no_os_gpio_desc *desc = NULL;

    zassert_ok(no_os_gpio_get(&desc, &param));
    zassert_not_null(desc);

    /* RESETB is active low. */
    zassert_ok(no_os_gpio_direction_output(desc, 1));
    zassert_true(model.chip_run);
    zassert_ok(no_os_gpio_set_value(desc, 0));
    zassert_false(model.chip_run);
    zassert_ok(no_os_gpio_set_value(desc, 1));
    zassert_true(model.chip_run);
    zassert_equal(model.num_resets, 1);
    zassert_ok(no_os_gpio_remove(desc));
}

ZTEST(ad9361_noos_port, test_unused_pins)
{
    struct no_os_gpio_init_param none = { .number = AD9361_NOOS_GPIO_NONE };
    struct no_os_gpio_init_param other = { .number = 5 };
    struct no_os_gpio_desc *desc = (struct no_os_gpio_desc *)&none;

    zassert_ok(no_os_gpio_get_optional(&desc, &none));
    zassert_is_null(desc);

    /* The driver uses the NULL descriptor. */
    model.chip_run = true;
    zassert_ok(no_os_gpio_direction_output(NULL, 0));
    zassert_ok(no_os_gpio_direction_input(NULL));
    zassert_ok(no_os_gpio_set_value(NULL, 0));
    zassert_ok(no_os_gpio_remove(NULL));
    zassert_true(model.chip_run);

    zassert_equal(no_os_gpio_get(&desc, &none), -ENODEV);
    zassert_equal(no_os_gpio_get_optional(&desc, &other), -ENODEV);
    zassert_is_null(desc);
}

/* A delay must not be shorter than the request. */
ZTEST(ad9361_noos_port, test_delays)
{
    static const uint32_t us[] = { 1, 20, 99, 100, 120, 1200 };
    uint32_t start;
    uint32_t elapsed;

    ARRAY_FOR_EACH(us, i)
    {
        start = k_cycle_get_32();
        no_os_udelay(us[i]);
        elapsed = k_cyc_to_us_ceil32(k_cycle_get_32() - start);
        zassert_true(elapsed >= us[i], "%u us: %u", us[i], elapsed);
    }

    start = k_cycle_get_32();
    no_os_mdelay(2);
    elapsed = k_cyc_to_us_ceil32(k_cycle_get_32() - start);
    zassert_true(elapsed >= 2000, "2 ms: %u us", elapsed);

    no_os_udelay(0);
    no_os_mdelay(0);
}
