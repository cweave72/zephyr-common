/*******************************************************************************
 *  @file: main.c
 *
 *  @brief: Tests for the WbIrqCtrl module.
 *
 *  QEMU has no PL. The tests map a free DDR area as the register space.
 *  RAM operates as read/write registers: a read gives the last word that
 *  was written. The test handlers write IRQNUM to simulate the next pending
 *  IRQ. The tests call WbIrqCtrl_ISR() directly from the test thread.
*******************************************************************************/
#include <stdint.h>
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include "fpga_reg.h"
#include "WbIrqCtrl.h"

#define TEST_BASE   0x10000000U
#define TEST_SIZE   0x1000U
#define FILL_WORD   0x5a5a5a5aU

#define MAX_CALLS   8

/* Register map of the HDL module (byte offsets). */
#define IRQMASK_REG     0x0
#define IRQACK_REG      0x4
#define IRQNUM_REG      0x8
#define REG_SPACE_SIZE  0xc

static fpga_reg_t reg;

/* Record of the handler calls. */
static uint32_t calls[MAX_CALLS];
static uint32_t num_calls;
static uint32_t ack_seen;

static uint32_t
peek(uint32_t offset)
{
    uint32_t val = 0;

    zassert_ok(fpga_reg_read32(&reg, offset, &val));
    return val;
}

static void
poke(uint32_t offset, uint32_t val)
{
    zassert_ok(fpga_reg_write32(&reg, offset, val));
}

/* Records the call. ctx is the IRQ number of the entry. The handler then
   writes the next IRQ number to IRQNUM. */
static void
record(void *ctx, uint32_t next)
{
    if (num_calls < MAX_CALLS)
    {
        calls[num_calls] = (uint32_t)(uintptr_t)ctx;
    }
    num_calls++;
    poke(IRQNUM_REG, next);
}

static void
handler_next5(void *ctx)
{
    record(ctx, 5);
}

static void
handler_last(void *ctx)
{
    ack_seen = peek(IRQACK_REG);
    record(ctx, 0);
}

/* Does not clear the source: IRQNUM does not change. */
static void
handler_stuck(void *ctx)
{
    if (num_calls < MAX_CALLS)
    {
        calls[num_calls] = (uint32_t)(uintptr_t)ctx;
    }
    num_calls++;
}

static void
before_each(void *fixture)
{
    ARG_UNUSED(fixture);

    num_calls = 0;
    ack_seen = 0;
    memset(calls, 0, sizeof(calls));

    zassert_ok(fpga_reg_init(&reg, TEST_BASE, TEST_SIZE));
    for (uint32_t off = 0; off < REG_SPACE_SIZE; off += 4)
    {
        poke(off, FILL_WORD);
    }
    zassert_ok(WbIrqCtrl_init(&reg));
}

static void
after_each(void *fixture)
{
    ARG_UNUSED(fixture);
    fpga_reg_deinit(&reg);
}

ZTEST(WbIrqCtrl_tests, test_init)
{
    fpga_reg_t unmapped;
    fpga_reg_t small;

    /* Init disables all IRQs (maskselect, state 0) and acks all IRQs. */
    zassert_equal(peek(IRQMASK_REG), 0xfffffffeU);
    zassert_equal(peek(IRQACK_REG), 0xfffffffeU);
    zassert_equal(peek(IRQNUM_REG), FILL_WORD);

    zassert_equal(WbIrqCtrl_init(NULL), -EINVAL);

    memset(&unmapped, 0, sizeof(unmapped));
    zassert_equal(WbIrqCtrl_init(&unmapped), -EINVAL);

    zassert_ok(fpga_reg_init(&small, TEST_BASE, REG_SPACE_SIZE - 4));
    zassert_equal(WbIrqCtrl_init(&small), -EINVAL);
    fpga_reg_deinit(&small);
}

ZTEST(WbIrqCtrl_tests, test_enable_disable)
{
    zassert_ok(WbIrqCtrl_enable_irq(3));
    zassert_equal(peek(IRQMASK_REG), 0x00000009U);

    zassert_ok(WbIrqCtrl_disable_irq(3));
    zassert_equal(peek(IRQMASK_REG), 0x00000008U);

    zassert_ok(WbIrqCtrl_enable_irq(31));
    zassert_equal(peek(IRQMASK_REG), 0x80000001U);

    zassert_ok(WbIrqCtrl_enable_irq(1));
    zassert_equal(peek(IRQMASK_REG), 0x00000003U);

    /* Range errors do not write. */
    zassert_equal(WbIrqCtrl_enable_irq(0), -EINVAL);
    zassert_equal(WbIrqCtrl_enable_irq(32), -EINVAL);
    zassert_equal(WbIrqCtrl_disable_irq(0), -EINVAL);
    zassert_equal(WbIrqCtrl_disable_irq(32), -EINVAL);
    zassert_equal(peek(IRQMASK_REG), 0x00000003U);
}

ZTEST(WbIrqCtrl_tests, test_is_enabled)
{
    /* A read of IRQMASK gives the enable bits in bits N..1. */
    poke(IRQMASK_REG, BIT(3) | BIT(31));

    zassert_true(WbIrqCtrl_is_enabled(3));
    zassert_true(WbIrqCtrl_is_enabled(31));
    zassert_false(WbIrqCtrl_is_enabled(4));
    zassert_false(WbIrqCtrl_is_enabled(1));
    zassert_false(WbIrqCtrl_is_enabled(0));
    zassert_false(WbIrqCtrl_is_enabled(32));
}

ZTEST(WbIrqCtrl_tests, test_register_errors)
{
    WbIrqCtrl_entry_t entry = { .handler = handler_last, .handler_ctx = NULL };
    WbIrqCtrl_entry_t no_handler = { .handler = NULL, .handler_ctx = NULL };

    zassert_equal(WbIrqCtrl_register_handler(&entry, 0), -EINVAL);
    zassert_equal(WbIrqCtrl_register_handler(&entry, 32), -EINVAL);
    zassert_equal(WbIrqCtrl_register_handler(NULL, 1), -EINVAL);
    zassert_equal(WbIrqCtrl_register_handler(&no_handler, 1), -EINVAL);
    zassert_ok(WbIrqCtrl_register_handler(&entry, 31));

    zassert_equal(WbIrqCtrl_unregister_handler(0), -EINVAL);
    zassert_equal(WbIrqCtrl_unregister_handler(32), -EINVAL);
    zassert_ok(WbIrqCtrl_unregister_handler(31));
}

ZTEST(WbIrqCtrl_tests, test_dispatch)
{
    static WbIrqCtrl_entry_t entry2 =
        { .handler = handler_next5, .handler_ctx = (void *)2 };
    static WbIrqCtrl_entry_t entry5 =
        { .handler = handler_last, .handler_ctx = (void *)5 };

    zassert_ok(WbIrqCtrl_register_handler(&entry2, 2));
    zassert_ok(WbIrqCtrl_register_handler(&entry5, 5));

    poke(IRQNUM_REG, 2);
    WbIrqCtrl_ISR(NULL);

    zassert_equal(num_calls, 2);
    zassert_equal(calls[0], 2);
    zassert_equal(calls[1], 5);

    /* The ISR acks IRQ 2 before it calls the handler of IRQ 5, and acks
       IRQ 5 after the handler. The ack word has only the IRQ bit. */
    zassert_equal(ack_seen, BIT(2));
    zassert_equal(peek(IRQACK_REG), BIT(5));

    /* The ISR does not change the enable bits. */
    zassert_equal(peek(IRQMASK_REG), 0xfffffffeU);
}

ZTEST(WbIrqCtrl_tests, test_no_handler)
{
    /* A pending IRQ without an entry gets disabled (maskselect, state 0).
       IRQNUM stays 7, so the ISR must stop after one service. */
    poke(IRQNUM_REG, 7);
    WbIrqCtrl_ISR(NULL);

    zassert_equal(peek(IRQMASK_REG), BIT(7));
    zassert_equal(peek(IRQACK_REG), 0xfffffffeU);
}

ZTEST(WbIrqCtrl_tests, test_stuck_source)
{
    static WbIrqCtrl_entry_t entry =
        { .handler = handler_stuck, .handler_ctx = (void *)4 };

    zassert_ok(WbIrqCtrl_register_handler(&entry, 4));

    /* IRQNUM stays 4 after the ack. The ISR calls the handler one time and
       returns. */
    poke(IRQNUM_REG, 4);
    WbIrqCtrl_ISR(NULL);

    zassert_equal(num_calls, 1);
    zassert_equal(calls[0], 4);
    zassert_equal(peek(IRQACK_REG), BIT(4));
}

ZTEST(WbIrqCtrl_tests, test_unregister)
{
    static WbIrqCtrl_entry_t entry =
        { .handler = handler_last, .handler_ctx = (void *)6 };

    zassert_ok(WbIrqCtrl_register_handler(&entry, 6));
    zassert_ok(WbIrqCtrl_enable_irq(6));
    zassert_equal(peek(IRQMASK_REG), BIT(6) | BIT(0));

    /* Unregister disables the IRQ. */
    zassert_ok(WbIrqCtrl_unregister_handler(6));
    zassert_equal(peek(IRQMASK_REG), BIT(6));

    /* The ISR does not call the removed handler. */
    poke(IRQMASK_REG, FILL_WORD);
    poke(IRQNUM_REG, 6);
    WbIrqCtrl_ISR(NULL);

    zassert_equal(num_calls, 0);
    zassert_equal(peek(IRQMASK_REG), BIT(6));
}

ZTEST(WbIrqCtrl_tests, test_irqnum_range)
{
    /* An IRQNUM value above CONFIG_WBIRQCTRL_NUM_IRQS stops the ISR. The
       ISR writes no register. */
    poke(IRQACK_REG, FILL_WORD);
    poke(IRQMASK_REG, FILL_WORD);
    poke(IRQNUM_REG, 32);
    WbIrqCtrl_ISR(NULL);

    zassert_equal(peek(IRQACK_REG), FILL_WORD);
    zassert_equal(peek(IRQMASK_REG), FILL_WORD);
}

ZTEST_SUITE(WbIrqCtrl_tests, NULL, NULL, before_each, after_each, NULL);
