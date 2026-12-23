/*******************************************************************************
 *  @file: main.c
 *
 *  @brief: Tests for the shared memory rings (amp_pipe_shm.h).
 *
 *  QEMU has one CPU. The tests have the two ends of a ring in one program.
 *  They do not show memory order errors between two CPUs. The stress tests
 *  use two threads and sleep only as the protocol permits, so a lost doorbell
 *  causes a timeout.
*******************************************************************************/
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/ztest.h>
#include "amp_pipe_shm.h"

#define RING_SIZE   64U
#define GUARD       0xa5U

static struct amp_ring_ctrl ctrl;
static uint8_t mem[RING_SIZE + 32];
static uint8_t *const data = &mem[16];
static struct amp_ring tx, rx;

static uint8_t shm[sizeof(struct amp_ctrl)] __aligned(32);

/* Attaches the two ends. start: first value of the indexes. */
static void
setup(uint32_t start)
{
    memset(mem, GUARD, sizeof(mem));
    memset(&ctrl, 0, sizeof(ctrl));
    amp_ring_init(&tx, &ctrl, data, RING_SIZE);
    amp_ring_init(&rx, &ctrl, data, RING_SIZE);
    tx.pos = rx.pos = ctrl.in = ctrl.out = start;
}

static void
before(void *fixture)
{
    ARG_UNUSED(fixture);
    setup(0);
}

/* No test writes outside the ring buffer. */
static void
after(void *fixture)
{
    ARG_UNUSED(fixture);
    for (int i = 0; i < 16; i++)
    {
        zassert_equal(mem[i], GUARD);
        zassert_equal(mem[16 + RING_SIZE + i], GUARD);
    }
}

ZTEST(amp_ring, test_empty_and_full)
{
    uint8_t in[RING_SIZE + 8], out[RING_SIZE + 8];
    bool kick;

    for (int i = 0; i < sizeof(in); i++)
    {
        in[i] = i;
    }

    zassert_equal(amp_ring_used(&rx), 0);
    zassert_equal(amp_ring_read(&rx, out, sizeof(out), &kick), 0);
    zassert_false(kick);

    /* The write stops when the ring is full. */
    zassert_equal(amp_ring_write(&tx, in, sizeof(in), &kick), RING_SIZE);
    zassert_equal(amp_ring_space(&tx), 0);
    zassert_equal(amp_ring_write(&tx, in, 1, &kick), 0);
    zassert_false(kick);

    zassert_equal(amp_ring_read(&rx, out, sizeof(out), &kick), RING_SIZE);
    zassert_mem_equal(in, out, RING_SIZE);
    zassert_equal(amp_ring_space(&tx), RING_SIZE);
}

/* All start positions and lengths, near the overflow of the 32-bit index. */
ZTEST(amp_ring, test_wrap)
{
    uint8_t in[RING_SIZE], out[RING_SIZE];
    bool kick;

    for (uint32_t start = 0; start < 2 * RING_SIZE; start++)
    {
        for (uint32_t len = 1; len <= RING_SIZE; len++)
        {
            setup(0U - RING_SIZE + start);
            for (uint32_t i = 0; i < len; i++)
            {
                in[i] = start + len + i;
            }
            zassert_equal(amp_ring_write(&tx, in, len, &kick), len);
            zassert_equal(amp_ring_used(&rx), len);
            zassert_equal(amp_ring_read(&rx, out, sizeof(out), &kick), len);
            zassert_mem_equal(in, out, len);
        }
    }
}

ZTEST(amp_ring, test_doorbell_data)
{
    uint8_t buf[8] = {0};
    bool kick;

    /* The ring was empty: ring. */
    amp_ring_write(&tx, buf, 4, &kick);
    zassert_true(kick);
    /* The consumer has data and is awake: do not ring. */
    amp_ring_write(&tx, buf, 4, &kick);
    zassert_false(kick);
    /* A partial read does not make the ring empty. */
    amp_ring_read(&rx, buf, 4, &kick);
    amp_ring_write(&tx, buf, 4, &kick);
    zassert_false(kick);
    /* Empty again: ring. */
    amp_ring_read(&rx, buf, 8, &kick);
    amp_ring_write(&tx, buf, 1, &kick);
    zassert_true(kick);
    /* No data: do not ring. */
    amp_ring_write(&tx, buf, 0, &kick);
    zassert_false(kick);
}

ZTEST(amp_ring, test_doorbell_space)
{
    uint8_t buf[RING_SIZE] = {0};
    bool kick;

    amp_ring_write(&tx, buf, RING_SIZE, &kick);

    /* The producer does not wait: do not ring. */
    amp_ring_read(&rx, buf, 4, &kick);
    zassert_false(kick);

    /* The producer waits: ring for each release until the next commit. */
    zassert_equal(amp_ring_want_space(&tx), 4);
    amp_ring_read(&rx, buf, 4, &kick);
    zassert_true(kick);
    amp_ring_read(&rx, buf, 4, &kick);
    zassert_true(kick);
    amp_ring_write(&tx, buf, 4, &kick);
    amp_ring_read(&rx, buf, 4, &kick);
    zassert_false(kick);
}

ZTEST(amp_ring, test_corrupt_index)
{
    uint8_t buf[4] = {0};
    bool kick = true;

    ctrl.in = RING_SIZE + 1;
    zassert_equal(amp_ring_used(&rx), AMP_ERR_CORRUPT);
    zassert_equal(amp_ring_read(&rx, buf, 4, &kick), AMP_ERR_CORRUPT);
    zassert_false(kick);
    zassert_equal(amp_rec_len(&rx, 60), AMP_ERR_CORRUPT);

    ctrl.out = 1;
    zassert_equal(amp_ring_space(&tx), AMP_ERR_CORRUPT);
    zassert_equal(amp_ring_write(&tx, buf, 4, &kick), AMP_ERR_CORRUPT);

    /* The other side cannot move the index of this side. */
    setup(0);
    ctrl.out = 32;
    zassert_equal(amp_ring_used(&rx), 0);
}

/* Records of all lengths, at all aligned positions. */
ZTEST(amp_ring, test_records)
{
    uint8_t in[RING_SIZE], out[RING_SIZE];
    const uint32_t max = RING_SIZE - AMP_REC_HDR;

    for (uint32_t start = 0; start < RING_SIZE; start += 4)
    {
        for (uint32_t len = 1; len <= max; len++)
        {
            setup(start);
            memset(in, len, sizeof(in));
            amp_rec_start(&tx, len);
            /* The consumer does not see an incomplete record. */
            zassert_equal(amp_rec_len(&rx, max), 0);
            /* Two fragments. */
            amp_ring_copy_in(&tx, AMP_REC_HDR, in, len / 2);
            amp_ring_copy_in(&tx, AMP_REC_HDR + len / 2, in + len / 2,
                             len - len / 2);
            zassert_true(amp_ring_commit(&tx, AMP_REC_SIZE(len)));

            zassert_equal(amp_rec_len(&rx, max), len);
            amp_ring_copy_out(&rx, AMP_REC_HDR, out, len);
            zassert_mem_equal(in, out, len);
            amp_ring_release(&rx, AMP_REC_SIZE(len));
            zassert_equal(amp_rec_len(&rx, max), 0);
        }
    }
}

static int32_t
bad_record(uint32_t len, uint32_t committed)
{
    setup(0);
    amp_rec_start(&tx, len);
    amp_ring_commit(&tx, committed);
    return amp_rec_len(&rx, 40);
}

ZTEST(amp_ring, test_corrupt_record)
{
    zassert_equal(bad_record(40, 44), 40);
    zassert_equal(bad_record(0, 44), AMP_ERR_CORRUPT);
    zassert_equal(bad_record(41, 60), AMP_ERR_CORRUPT);
    zassert_equal(bad_record(40, 40), AMP_ERR_CORRUPT);
    zassert_equal(bad_record(1, 2), AMP_ERR_CORRUPT);
    /* The length calculation does not overflow. */
    zassert_equal(bad_record(0xffffffffU, 44), AMP_ERR_CORRUPT);
    zassert_equal(bad_record(0xfffffffcU, 44), AMP_ERR_CORRUPT);
}

ZTEST(amp_ring, test_control_area)
{
    struct amp_ctrl *c = (struct amp_ctrl *)shm;

    memset(shm, 0xff, sizeof(shm));
    zassert_false(amp_side_ready(c, &c->linux_side));

    amp_ctrl_reset(shm);
    zassert_true(amp_side_ready(c, &c->linux_side));
    zassert_false(amp_side_ready(c, &c->zephyr_side));
    for (int i = 0; i < AMP_RING_COUNT; i++)
    {
        zassert_equal(c->ring[i].in, 0);
        zassert_equal(c->ring[i].out, 0);
        zassert_equal(c->ring[i].want_space, 0);
    }

    amp_side_set(&c->zephyr_side, AMP_STATE_READY);
    zassert_true(amp_side_ready(c, &c->zephyr_side));
    zassert_equal(c->zephyr_side.net, 0);
    c->zephyr_side.abi_version = AMP_ABI_VERSION + 1;
    zassert_false(amp_side_ready(c, &c->zephyr_side));
}

ZTEST(amp_ring, test_attach)
{
    static const uint32_t end[AMP_RING_COUNT] = {
        AMP_NET_Z2L_OFFSET, AMP_DATA_L2Z_OFFSET, AMP_DATA_Z2L_OFFSET,
        AMP_RINGS_END,
    };
    struct amp_ctrl *c = (struct amp_ctrl *)shm;
    struct amp_ring r;

    for (int i = 0; i < AMP_RING_COUNT; i++)
    {
        amp_ring_attach(&r, shm, i);
        zassert_equal_ptr(r.ctrl, &c->ring[i]);
        zassert_equal((uintptr_t)r.data - (uintptr_t)shm + r.size, end[i]);
    }
}

/* ---- Stress: producer thread, and the test thread as the consumer ---- */

#define STRESS_BYTES    200000U
#define WAIT            K_SECONDS(2)

static K_SEM_DEFINE(rx_bell, 0, 1);
static K_SEM_DEFINE(tx_bell, 0, 1);
static K_THREAD_STACK_DEFINE(tx_stack, 2048);
static struct k_thread tx_thread;
static volatile int tx_result;

/* Small pseudo-random generator. Each thread has its own state. */
static uint32_t
rnd(uint32_t *s)
{
    *s = *s * 1103515245U + 12345U;
    return *s >> 16;
}

static void
producer(void *p1, void *p2, void *p3)
{
    uint32_t sent = 0, seed = 1;
    uint8_t buf[RING_SIZE];
    bool kick;

    while (sent < STRESS_BYTES)
    {
        uint32_t len = 1 + rnd(&seed) % sizeof(buf);

        /* MIN() evaluates its arguments two times. Do not use rnd() in it. */
        len = MIN(len, STRESS_BYTES - sent);

        for (uint32_t i = 0; i < len; i++)
        {
            buf[i] = (sent + i) % 251;
        }
        while (amp_ring_space(&tx) < (int32_t)len)
        {
            if (amp_ring_want_space(&tx) < (int32_t)len &&
                k_sem_take(&tx_bell, WAIT) != 0)
            {
                tx_result = -1;
                return;
            }
        }
        amp_ring_write(&tx, buf, len, &kick);
        if (kick)
        {
            k_sem_give(&rx_bell);
        }
        sent += len;
    }
    tx_result = 1;
}

static void
stress(int prio)
{
    uint32_t received = 0, seed = 7;
    uint8_t buf[RING_SIZE];
    bool kick;

    k_sem_reset(&rx_bell);
    k_sem_reset(&tx_bell);
    tx_result = 0;
    k_thread_create(&tx_thread, tx_stack, K_THREAD_STACK_SIZEOF(tx_stack),
                    producer, NULL, NULL, NULL, prio, 0, K_NO_WAIT);

    while (received < STRESS_BYTES)
    {
        int32_t n = amp_ring_read(&rx, buf, 1 + rnd(&seed) % sizeof(buf),
                                  &kick);

        zassert_true(n >= 0);
        if (n == 0)
        {
            zassert_ok(k_sem_take(&rx_bell, WAIT), "lost doorbell at %u",
                       received);
            continue;
        }
        for (int32_t i = 0; i < n; i++)
        {
            zassert_equal(buf[i], (received + i) % 251);
        }
        received += n;
        if (kick)
        {
            k_sem_give(&tx_bell);
        }
    }
    zassert_ok(k_thread_join(&tx_thread, WAIT));
    zassert_equal(tx_result, 1);
    zassert_equal(received, STRESS_BYTES);
    zassert_equal(amp_ring_used(&rx), 0);
}

/* A producer with a higher, then a lower priority than the consumer. */
ZTEST(amp_ring, test_stress_producer_first)
{
    stress(k_thread_priority_get(k_current_get()) - 1);
}

ZTEST(amp_ring, test_stress_consumer_first)
{
    k_thread_priority_set(k_current_get(), K_PRIO_PREEMPT(2));
    stress(K_PRIO_PREEMPT(3));
}

ZTEST_SUITE(amp_ring, NULL, NULL, before, after, NULL);
