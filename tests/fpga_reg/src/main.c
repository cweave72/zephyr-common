/*******************************************************************************
 *  @file: main.c
 *
 *  @brief: Tests for the fpga_reg module.
 *
 *  QEMU has no PL. The tests map a free DDR area as the register space.
 *  RAM operates as read/write registers. The area is outside the Zephyr
 *  image.
*******************************************************************************/
#include <stdint.h>
#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include "fpga_reg.h"

#define TEST_BASE   0x10000000U
#define TEST_SIZE   0x1000U
/* The words after the register space. The tests make sure that they do not
   change. The guard object maps them. */
#define GUARD_BASE  (TEST_BASE + TEST_SIZE)
#define GUARD_SIZE  0x1000U
#define GUARD_WORD  0xa5a5a5a5U

static fpga_reg_t reg;
static fpga_reg_t guard;

static void
fill_guard(void)
{
    for (uint32_t off = 0; off < GUARD_SIZE; off += 4)
    {
        zassert_ok(fpga_reg_write32(&guard, off, GUARD_WORD));
    }
}

static void
check_guard(void)
{
    uint32_t val;

    for (uint32_t off = 0; off < GUARD_SIZE; off += 4)
    {
        zassert_ok(fpga_reg_read32(&guard, off, &val));
        zassert_equal(val, GUARD_WORD, "guard word at 0x%x changed: 0x%08x",
            off, val);
    }
}

static void
before(void *fixture)
{
    ARG_UNUSED(fixture);

    zassert_ok(fpga_reg_init(&reg, TEST_BASE, TEST_SIZE));
    zassert_ok(fpga_reg_init(&guard, GUARD_BASE, GUARD_SIZE));
    fill_guard();
}

static void
after(void *fixture)
{
    ARG_UNUSED(fixture);

    check_guard();
    fpga_reg_deinit(&reg);
    fpga_reg_deinit(&guard);
}

ZTEST_SUITE(fpga_reg_tests, NULL, NULL, before, after, NULL);

ZTEST(fpga_reg_tests, test_init_errors)
{
    fpga_reg_t r;

    zassert_equal(fpga_reg_init(&r, TEST_BASE, 0), -EINVAL);
    zassert_equal(fpga_reg_init(&r, TEST_BASE,
        CONFIG_FPGA_REG_MAX_SIZE + 4), -EINVAL);
    zassert_equal(fpga_reg_init(&r, 0xfffff000U, 0x2000), -EINVAL);
    zassert_equal(fpga_reg_init_dev(&r, "/tmp/regs.bin", TEST_BASE,
        TEST_SIZE), -ENOTSUP);

    /* A failed init leaves an object that deinit and access accept. */
    fpga_reg_deinit(&r);
    zassert_equal(fpga_reg_write32(&r, 0, 1), -EINVAL);

    zassert_ok(fpga_reg_init_dev(&r, "/dev/mem", TEST_BASE, TEST_SIZE));
    fpga_reg_deinit(&r);
    zassert_ok(fpga_reg_init_dev(&r, NULL, TEST_BASE, TEST_SIZE));
    fpga_reg_deinit(&r);
}

ZTEST(fpga_reg_tests, test_read_write32)
{
    static const uint32_t patterns[] = {
        0x00000000, 0xffffffff, 0x12345678, 0xdeadbeef, 0x5a5aa5a5,
    };
    static const uint32_t offsets[] = { 0x0, 0x4, 0x100, TEST_SIZE - 4 };
    uint32_t val;

    ARRAY_FOR_EACH(offsets, i)
    {
        ARRAY_FOR_EACH(patterns, j)
        {
            zassert_ok(fpga_reg_write32(&reg, offsets[i], patterns[j]));
            zassert_ok(fpga_reg_read32(&reg, offsets[i], &val));
            zassert_equal(val, patterns[j], "offset 0x%x: 0x%08x != 0x%08x",
                offsets[i], val, patterns[j]);
        }
    }
}

ZTEST(fpga_reg_tests, test_array)
{
    uint32_t src[16];
    uint32_t dest[16];
    uint32_t val;

    for (uint32_t i = 0; i < ARRAY_SIZE(src); i++)
    {
        src[i] = 0xc0de0000U + i;
    }

    zassert_ok(fpga_reg_writeArray32(&reg, 0x200, src, ARRAY_SIZE(src),
        false));
    zassert_ok(fpga_reg_readArray32(&reg, 0x200, dest, ARRAY_SIZE(dest),
        false));
    zassert_mem_equal(dest, src, sizeof(src));

    /* Each word is at its own offset. */
    zassert_ok(fpga_reg_read32(&reg, 0x200 + 4 * 7, &val));
    zassert_equal(val, src[7]);

    /* An array that ends at the last word is permitted. */
    zassert_ok(fpga_reg_writeArray32(&reg, TEST_SIZE - sizeof(src), src,
        ARRAY_SIZE(src), false));
}

ZTEST(fpga_reg_tests, test_keyhole)
{
    static const uint32_t src[3] = { 0x11111111, 0x22222222, 0x33333333 };
    uint32_t dest[8];
    uint32_t val;

    zassert_ok(fpga_reg_write32(&reg, 0x304, 0));

    /* A keyhole write writes each word to the same register. */
    zassert_ok(fpga_reg_writeArray32(&reg, 0x300, src, ARRAY_SIZE(src),
        true));
    zassert_ok(fpga_reg_read32(&reg, 0x300, &val));
    zassert_equal(val, src[2]);
    zassert_ok(fpga_reg_read32(&reg, 0x304, &val));
    zassert_equal(val, 0, "keyhole write changed the next register");

    /* A keyhole read reads the same register again. */
    zassert_ok(fpga_reg_readArray32(&reg, 0x300, dest, 4, true));
    for (int i = 0; i < 4; i++)
    {
        zassert_equal(dest[i], src[2]);
    }

    /* A keyhole access at the last register is permitted for any len. */
    zassert_ok(fpga_reg_readArray32(&reg, TEST_SIZE - 4, dest,
        ARRAY_SIZE(dest), true));
}

ZTEST(fpga_reg_tests, test_access_errors)
{
    uint32_t buf[4] = { 0x99999999, 0x99999999, 0x99999999, 0x99999999 };

    zassert_equal(fpga_reg_write32(&reg, 0x2, 1), -EINVAL);
    zassert_equal(fpga_reg_readArray32(&reg, 0x0, buf, 0, false), -EINVAL);
    zassert_equal(fpga_reg_write32(&reg, TEST_SIZE, 1), -EINVAL);
    zassert_equal(fpga_reg_writeArray32(&reg, TEST_SIZE - 8, buf, 4,
        false), -EINVAL);
    zassert_equal(fpga_reg_readArray32(&reg, TEST_SIZE - 8, buf, 4,
        false), -EINVAL);
    zassert_equal(fpga_reg_write32(&reg, 0xfffffffcU, 1), -EINVAL);

    /* after() makes sure that the guard words did not change. */
}

ZTEST(fpga_reg_tests, test_deinit)
{
    uint32_t val;

    zassert_ok(fpga_reg_write32(&reg, 0x10, 0xfeedf00d));
    fpga_reg_deinit(&reg);
    zassert_equal(fpga_reg_read32(&reg, 0x10, &val), -EINVAL);

    /* A second deinit is safe. */
    fpga_reg_deinit(&reg);

    /* The data stays in the memory. A new mapping reads it. */
    zassert_ok(fpga_reg_init(&reg, TEST_BASE, TEST_SIZE));
    zassert_ok(fpga_reg_read32(&reg, 0x10, &val));
    zassert_equal(val, 0xfeedf00d);
}

ZTEST(fpga_reg_tests, test_direct_map)
{
    Z_TEST_SKIP_IFNDEF(CONFIG_KERNEL_DIRECT_MAP);

    zassert_equal(reg.map_base, (mm_reg_t)TEST_BASE,
        "map_base 0x%08lx is not the physical address",
        (unsigned long)reg.map_base);
}

ZTEST(fpga_reg_tests, test_readbit)
{
    zassert_ok(fpga_reg_write32(&reg, 0x400, 0x80000005));

    zassert_equal(fpga_reg_readbit(&reg, 0x400, BIT(0)), 1);
    zassert_equal(fpga_reg_readbit(&reg, 0x400, BIT(1)), 0);
    zassert_equal(fpga_reg_readbit(&reg, 0x400, BIT(2)), 1);
    zassert_equal(fpga_reg_readbit(&reg, 0x400, BIT(31)), 1);

    /* More than one bit: 1 if one or more of the bits is 1. */
    zassert_equal(fpga_reg_readbit(&reg, 0x400, BIT(1) | BIT(2)), 1);
    zassert_equal(fpga_reg_readbit(&reg, 0x400, BIT(1) | BIT(3)), 0);

    /* An access error returns 0. */
    zassert_equal(fpga_reg_readbit(&reg, 0x402, BIT(0)), 0);
    zassert_equal(fpga_reg_readbit(&reg, TEST_SIZE, BIT(0)), 0);
}

ZTEST(fpga_reg_tests, test_writebit)
{
    uint32_t val;

    /*
     * QEMU has no WbReg32. RAM keeps the word that the function writes.
     * Make sure that the word is the WbReg32 maskselect format: bits 31..1
     * are the mask, bit 0 is the state. The function must not read.
     */
    zassert_ok(fpga_reg_write32(&reg, 0x500, 0xffffffff));

    zassert_ok(fpga_reg_writebit(&reg, 0x500, BIT(1), 1));
    zassert_ok(fpga_reg_read32(&reg, 0x500, &val));
    zassert_equal(val, 0x00000003, "word 0x%08x", val);

    zassert_ok(fpga_reg_writebit(&reg, 0x500, BIT(4), 0));
    zassert_ok(fpga_reg_read32(&reg, 0x500, &val));
    zassert_equal(val, 0x00000010, "word 0x%08x", val);

    /* Any state other than 0 sets the bits. */
    zassert_ok(fpga_reg_writebit(&reg, 0x500, BIT(31), 0x80));
    zassert_ok(fpga_reg_read32(&reg, 0x500, &val));
    zassert_equal(val, 0x80000001, "word 0x%08x", val);

    /* A mask with more than one bit. */
    zassert_ok(fpga_reg_writebit(&reg, 0x500, 0x00ff0000, 1));
    zassert_ok(fpga_reg_read32(&reg, 0x500, &val));
    zassert_equal(val, 0x00ff0001, "word 0x%08x", val);
    zassert_ok(fpga_reg_writebit(&reg, 0x500, 0xfffffffe, 0));
    zassert_ok(fpga_reg_read32(&reg, 0x500, &val));
    zassert_equal(val, 0xfffffffe, "word 0x%08x", val);

    /* Mask errors: bit 0 is the state, and a mask of 0 selects no bit. The
       register does not change. */
    zassert_equal(fpga_reg_writebit(&reg, 0x500, BIT(0), 1), -EINVAL);
    zassert_equal(fpga_reg_writebit(&reg, 0x500, 0x3, 1), -EINVAL);
    zassert_equal(fpga_reg_writebit(&reg, 0x500, 0, 1), -EINVAL);

    /* Access errors. */
    zassert_equal(fpga_reg_writebit(&reg, 0x501, BIT(1), 1), -EINVAL);
    zassert_equal(fpga_reg_writebit(&reg, TEST_SIZE, BIT(1), 1), -EINVAL);
    zassert_ok(fpga_reg_read32(&reg, 0x500, &val));
    zassert_equal(val, 0xfffffffe, "word 0x%08x", val);
}

static K_THREAD_STACK_DEFINE(lock_stack, 1024);
static struct k_thread lock_thread;
static volatile int lock_thread_ret;
static volatile int unlock_thread_ret;

static void
lock_thread_func(void *p1, void *p2, void *p3)
{
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    /* The main thread holds the lock: a try to lock must fail. */
    lock_thread_ret = k_mutex_lock(&((fpga_reg_t *)p1)->lock, K_NO_WAIT);

    /* A thread that does not hold the lock cannot unlock it. */
    unlock_thread_ret = fpga_reg_unlock((fpga_reg_t *)p1);
}

ZTEST(fpga_reg_tests, test_lock)
{
    uint32_t val;

    zassert_ok(fpga_reg_lock(&reg));

    /* The lock counts: the same thread can lock again. */
    zassert_ok(fpga_reg_lock(&reg));
    zassert_ok(fpga_reg_write32(&reg, 0x600, 0x1234));
    zassert_ok(fpga_reg_read32(&reg, 0x600, &val));
    zassert_equal(val, 0x1234);
    zassert_ok(fpga_reg_unlock(&reg));

    /* Another thread cannot get the lock. */
    lock_thread_ret = 1;
    unlock_thread_ret = 1;
    k_thread_create(&lock_thread, lock_stack, K_THREAD_STACK_SIZEOF(lock_stack),
        lock_thread_func, &reg, NULL, NULL, K_PRIO_PREEMPT(1), 0, K_NO_WAIT);
    zassert_ok(k_thread_join(&lock_thread, K_SECONDS(1)));
    zassert_equal(lock_thread_ret, -EBUSY);
    zassert_equal(unlock_thread_ret, -EPERM);

    zassert_ok(fpga_reg_unlock(&reg));

    /* An unlock of an object that is not locked fails. */
    zassert_equal(fpga_reg_unlock(&reg), -EINVAL);

    /* The lock is valid after an init error. */
    fpga_reg_t bad;
    zassert_equal(fpga_reg_init(&bad, TEST_BASE, 0), -EINVAL);
    zassert_ok(fpga_reg_lock(&bad));
    zassert_ok(fpga_reg_unlock(&bad));
}
