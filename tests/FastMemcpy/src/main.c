/** @brief Tests of the ARMv7-A memcpy() (modules/FastMemcpy). */
#include <string.h>
#include <zephyr/ztest.h>

#define GUARD   64
#define MAX_LEN 4200

/* A volatile pointer: the compiler must call the function. */
static void *(*volatile copy)(void *, const void *, size_t) = memcpy;

static uint8_t src_buf[MAX_LEN + 2 * GUARD] __aligned(64);
static uint8_t dst_buf[MAX_LEN + 2 * GUARD] __aligned(64);

static uint8_t
pattern(size_t i)
{
    return (uint8_t)(i * 7 + (i >> 8) * 13 + 1);
}

/* Copies, then examines the data, the bytes around it, and the result. */
static void
check(size_t d, size_t s, size_t len)
{
    size_t i;
    void *ret;

    memset(dst_buf, 0xa5, len + 2 * GUARD);
    ret = copy(&dst_buf[d], &src_buf[s], len);
    zassert_equal_ptr(ret, &dst_buf[d]);
    for (i = 0; i < len + 2 * GUARD; i++)
    {
        uint8_t want = 0xa5;

        if (i >= d && i < d + len)
        {
            want = pattern(s + i - d);
        }
        if (dst_buf[i] != want)
        {
            zassert_unreachable("dst+%zu src+%zu len %zu: byte %zu is %02x, not %02x",
                                d, s, len, i, dst_buf[i], want);
        }
    }
}

static void *
setup(void)
{
    for (size_t i = 0; i < sizeof(src_buf); i++)
    {
        src_buf[i] = pattern(i);
    }
    return NULL;
}

/* The object of the C library must not be in the program. */
ZTEST(fastmemcpy, test_is_arm_code)
{
    /* The C library is Thumb code: bit 0 of the address is 1. */
    zassert_equal((uintptr_t)copy & 1U, 0, "memcpy() of the C library");
}

ZTEST(fastmemcpy, test_all_alignments)
{
    for (size_t d = 0; d < 8; d++)
    {
        for (size_t s = 0; s < 8; s++)
        {
            for (size_t len = 0; len <= 140; len++)
            {
                check(d, s, len);
            }
        }
    }
}

ZTEST(fastmemcpy, test_large)
{
    static const size_t lens[] = { 1023, 1024, 1472, 1518, 4093, 4096, 4099 };

    for (size_t k = 0; k < ARRAY_SIZE(lens); k++)
    {
        for (size_t a = 0; a < 16; a++)
        {
            check(a & 3, a >> 2, lens[k]);
        }
    }
}

/* The byte loop of the C library permits an overlap with dst below src. */
ZTEST(fastmemcpy, test_overlap_down)
{
    for (size_t dist = 1; dist <= 40; dist++)
    {
        for (size_t len = 0; len <= 200; len++)
        {
            for (size_t i = 0; i < 300; i++)
            {
                dst_buf[i] = pattern(i);
            }
            copy(&dst_buf[5], &dst_buf[5 + dist], len);
            for (size_t i = 0; i < len; i++)
            {
                zassert_equal(dst_buf[5 + i], pattern(5 + dist + i),
                              "dist %zu len %zu byte %zu", dist, len, i);
            }
        }
    }
}

ZTEST_SUITE(fastmemcpy, NULL, setup, NULL, NULL, NULL);
