/*******************************************************************************
 *  @file: AxiDmaSg_rx.c
 *  
 *  @brief: Rx-side DMA handling (S2MM)
*******************************************************************************/
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/cache.h>
#include <zephyr/linker/section_tags.h>
#include <zephyr/sys/util.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/barrier.h>
#include <zephyr/logging/log.h>
#include "AxiDmaSg.h"
#include "AxiDmaSg_rx.h"

LOG_MODULE_REGISTER(AxiDmaSg_rx, CONFIG_AXIDMASG_LOG_LEVEL);

static K_SEM_DEFINE(sem_start, 0, 1);
static K_SEM_DEFINE(sem, 0, 1);

#define RX_HANDLER_STACK    CONFIG_AXIDMASG_RX_HANDLER_STACK
#define RX_HANDLER_PRIO     CONFIG_AXIDMASG_RX_HANDLER_PRIO

static void rx_handler(void *p1, void *p2, void *p3);

K_THREAD_DEFINE(
    rx_handler_tid,
    RX_HANDLER_STACK,
    rx_handler,
    NULL, NULL, NULL,
    RX_HANDLER_PRIO,
    0, 0);

#define NUM_DESCR   CONFIG_AXIDMASG_NUM_DESCR
#define BUF_SIZE    (CONFIG_AXIDMASG_NUM_DATABLKS*64)

/* Declare descriptor ring. */
static AxiDmaSg_desc_t volatile __nocache desc_chain[NUM_DESCR];

/* Declare data buffers */
#ifndef CONFIG_AXIDMASG_USE_CACHED_BUFFERS
#define CACHE_ATTR __nocache
#else
#define CACHE_ATTR
#endif

static uint8_t __aligned(64) CACHE_ATTR buffers[NUM_DESCR][BUF_SIZE];

static bool running = false;
static size_t chain_idx;

static AxiDmaSg_rx_cb *rx_cb = NULL;
static void *cb_ctx = NULL;

static atomic_t irq_flags = ATOMIC_INIT(0);
static atomic_t stop_req = ATOMIC_INIT(0);

#define CR  AXIDMASG_S2MM_DMACR
#define SR  AXIDMASG_S2MM_DMASR

#define HALT_TIMEOUT    100

#define regReadCheck(reg, pval)                 \
do {                                            \
    int retc = AxiDmaSg_regRead((reg), (pval)); \
    if (retc < 0) {                             \
        return retc;                            \
    }                                           \
} while (0)

#define regWriteCheck(reg, val)                 \
do {                                            \
    int retc = AxiDmaSg_regWrite((reg), (val)); \
    if (retc < 0) {                             \
        return retc;                            \
    }                                           \
} while (0)

/******************************************************************************
    prepareChain
*//**
    @brief Prepares the descriptor chain for use.
    Called after a reset or halting/restarting the engine RS -> 0 to 1.
******************************************************************************/
static void
prepareChain(void)
{
    /* Init the tracked chain index. */
    chain_idx = 0;

    /* Initialize each descriptor in the chain. */
    for (size_t i = 0; i < NUM_DESCR; i++)
    {
        size_t next_idx = (i + 1) % NUM_DESCR;

        desc_chain[i].nextdesc        = (uint32_t)&desc_chain[next_idx];
        desc_chain[i].nextdesc_msb    = 0U;
        desc_chain[i].buffer_addr     = (uint32_t)buffers[i];
        desc_chain[i].buffer_addr_msb = 0U;
        desc_chain[i].control         = (uint32_t)BUF_SIZE & 0x03ffffff;
        desc_chain[i].status          = 0U;

#ifdef CONFIG_AXIDMASG_USE_CACHED_BUFFERS
        /*  Pre-invalidate buffer so no dirty cache lines get evicted over 
            top of incoming data. */
        sys_cache_data_invd_range(buffers[i], BUF_SIZE);
#endif
    }

    /* Ensure CPU stores to uncached memory is complete before returning. */
    barrier_dsync_fence_full();
}

/******************************************************************************
    rx_stop
*//**
    @brief Stops the DMA engine gracefully.
******************************************************************************/
static int
rx_stop(void)
{
    int ret;
    uint32_t reg;
    bool halted;
    uint32_t elapsed = 0;

    /* Clear DMACR[RS]. */
    regReadCheck(CR, &reg);
    regWriteCheck(CR, reg & ~AXIDMASG_DMACR_RS);

    while (1)
    {
        ret = AxiDmaSg_isHalted(AXIDMASG_S2MM, &halted);
        if (ret < 0) { return ret; }

        if (halted)
        {
            break;
        }

        k_busy_wait(1);
        elapsed++;

        if (elapsed >= HALT_TIMEOUT)
        {
            LOG_ERR("Timeout on halt after stop.");
            return -ETIMEDOUT;
        }
    }

    /* Clear any latched IRQ bits. */
    regReadCheck(SR, &reg);
    regWriteCheck(SR,
        reg | (AXIDMASG_DMASR_IOCIRQ |
               AXIDMASG_DMASR_DLYIRQ |
               AXIDMASG_DMASR_ERRIRQ));

    running = false;

    return 0;
}

/******************************************************************************
    rx_start
*//**
    @brief Start the DMA engine.
******************************************************************************/
static int
rx_start(void)
{
    uint32_t reg;
    bool halted;
    int ret;
    uint32_t elapsed = 0;

    /* Check DMACR[RS] == 0. */
    regReadCheck(CR, &reg);
    if (reg & AXIDMASG_DMACR_RS)
    {
        LOG_ERR("Attempt to start DMA when RS == 1.");
        return -EINVAL;
    }

    /* Prepare the descriptor chain. */
    prepareChain();
    atomic_clear(&irq_flags);

    /* Point CURDESC to the first descriptor. */
    uint32_t head_desc = (uint32_t)&desc_chain[0];
    regWriteCheck(AXIDMASG_S2MM_CURDESC, head_desc);

    /* Start and enable IRQs. */
    regReadCheck(CR, &reg);
    reg |= AXIDMASG_DMACR_RS | AXIDMASG_DMACR_IOCIRQEN | AXIDMASG_DMACR_ERRIRQEN;
    regWriteCheck(CR, reg);
    
    /* Wait for halted to clear to confirm DMA is running. */
    while (1)
    {
        ret = AxiDmaSg_isHalted(AXIDMASG_S2MM, &halted);
        if (ret < 0) { return ret; }

        if (!halted)
        {
            break;
        }

        k_busy_wait(1);
        elapsed++;

        if (elapsed >= HALT_TIMEOUT)
        {
            LOG_ERR("Timeout on halt after start.");
            return -ETIMEDOUT;
        }
    }

    /* Write the tail descriptor to trigger the descritor fetch. */
    reg = (uint32_t)&desc_chain[NUM_DESCR-1];
    regWriteCheck(AXIDMASG_S2MM_TAILDESC, reg);

    running = true;

    return 0;
}

/******************************************************************************
    [docimport AxiDmaSg_rx_resetRecover]
*//**
    @brief Recovers from a core reset.
******************************************************************************/
void
AxiDmaSg_rx_resetRecover(void)
{
    LOG_INF("RX DMA recovery (%u).", running);
    if (running)
    {
        rx_stop();
        rx_start();
    }
}

/******************************************************************************
    [docimport AxiDmaSg_rx_init]
*//**
    @brief Initializes RX DMA.
    @param[in] cb  Callback for each received buffer.
    @param[in] ctx  Context pointer for the callback.
    @note Call this function one time, after AxiDmaSg_init(). After this call,
    do not call AxiDmaSg_reset(): only the RX handler thread can reset the
    core.
******************************************************************************/
void
AxiDmaSg_rx_init(AxiDmaSg_rx_cb *cb, void *ctx)
{
    LOG_INF("Enabling RX DMA.");

    rx_cb = cb;
    cb_ctx = ctx;

    k_sem_give(&sem_start);
}

/******************************************************************************
    [docimport AxiDmaSg_rx_deinit]
*//**
    @brief Disables RX DMA. Waits until the RX handler thread stops.
    @note Call this function one time, after AxiDmaSg_rx_init(). Do not call
    it from the callback: the thread cannot wait for itself.
******************************************************************************/
void
AxiDmaSg_rx_deinit(void)
{
    LOG_INF("Disabling RX DMA.");
    atomic_set(&stop_req, 1);
    k_sem_give(&sem);
    k_thread_join(rx_handler_tid, K_FOREVER);
}

/******************************************************************************
    [docimport AxiDmaSg_rx_isr]
*//**
    @brief Interrupt service handler for the RX dma.
******************************************************************************/
void
AxiDmaSg_rx_isr(void *ctx)
{
    uint32_t sr;
    ARG_UNUSED(ctx);

    AxiDmaSg_regRead(SR, &sr);
    /* Writes to IRQ bits clear the state - clear the bits that are set. */
    AxiDmaSg_regWrite(SR,
        sr & (AXIDMASG_DMASR_IOCIRQ |
              AXIDMASG_DMASR_DLYIRQ |
              AXIDMASG_DMASR_ERRIRQ));

    atomic_or(&irq_flags, sr);

    /* Wake up the rx handler thread. */
    k_sem_give(&sem);
}

/******************************************************************************
    serviceChain
*//**
    @brief Services the descriptor chain.
******************************************************************************/
static void
serviceChain(size_t *chain_idx, bool *err)
{
    size_t idx = *chain_idx;
    *err = false;

    while (1)
    {
        if (atomic_get(&stop_req))
        {
            break;
        }

        AxiDmaSg_desc_t volatile *desc = &desc_chain[idx];

        if (!(desc->status & AXIDMASG_DESC_STATUS_CMPLT))
        {
            /* Current chain index descriptor is not complete. */
            break;
        }

#ifdef CONFIG_AXIDMASG_USE_CACHED_BUFFERS
        barrier_dsync_fence_full();
#endif

        /* Test if any error flags are set. */
        if (desc->status & (AXIDMASG_DESC_STATUS_INTERR |
                            AXIDMASG_DESC_STATUS_SLVERR |
                            AXIDMASG_DESC_STATUS_DECERR))
        {
            LOG_ERR("Error in status: 0x%08x", desc->status);
            *err = true;
            return;
        }

        uint32_t xfer_bytes = desc->status & AXIDMASG_DESC_STATUS_XFER_LEN;

#ifdef CONFIG_AXIDMASG_USE_CACHED_BUFFERS
        /* Invalidate CPU data cache so CPU reads fresh DDR samples. */
        sys_cache_data_invd_range(buffers[idx], BUF_SIZE);
#endif

        /* Call provided callback with received data. */
        if (rx_cb)
        {
            uint32_t app[5];
            for (size_t i = 0; i < ARRAY_SIZE(app); i++)
            {
                app[i] = desc->app[i];
            }
            rx_cb(cb_ctx, buffers[idx], xfer_bytes, app);
        }

        /* Reset descriptor for the next go. */
        desc->control = BUF_SIZE;
        desc->status = 0U;

        barrier_dsync_fence_full();

        /* Advance TAILDESC to hand this recycled descriptor back to the DMA. */
        uint32_t tail_ptr = (uint32_t)desc;
        AxiDmaSg_regWrite(AXIDMASG_S2MM_TAILDESC, tail_ptr);

        /* Advance to the next descriptor. */
        idx = (idx + 1) % NUM_DESCR;
    }
    
    *chain_idx = idx;
}

/******************************************************************************
    rx_handler
*//**
    @brief Interrupt handler for the RX path.
******************************************************************************/
static void
rx_handler(void *p1, void *p2, void *p3)
{
    int ret;
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    /* Wait until init is called. */
    k_sem_take(&sem_start, K_FOREVER);
    ret = rx_start();
    if (ret < 0)
    {
        LOG_ERR("Error starting RX DMA (%d).", ret);
    }

    while (1)
    {
        atomic_val_t sr;
        bool err = false;

        /* Wait for indication of an IRQ. */
        k_sem_take(&sem, K_FOREVER);

        if (atomic_get(&stop_req))
        {
            LOG_WRN("Stopping RX DMA.");
            ret = rx_stop();
            if (ret < 0)
            {
                LOG_ERR("Error stopping RX DMA (%d).", ret);
            }
            return;
        }

        sr = atomic_clear(&irq_flags);

        /* Only process if we are running. */
        if (!running)
        {
            continue;
        }

        if (sr & AXIDMASG_DMASR_IOCIRQ)
        {
            serviceChain(&chain_idx, &err);
        }

        if (sr & AXIDMASG_DMASR_DLYIRQ)
        {
        }

        if (sr & AXIDMASG_DMASR_ERRIRQ)
        {
            LOG_ERR("Err Irq: sr=0x%08x", (uint32_t)sr);
            err = true;
        }

        if (err && ((AxiDmaSg_reset() < 0) || !running))
        {
            LOG_ERR("RX DMA recovery failed. RX is stopped.");
        }
    }
}
