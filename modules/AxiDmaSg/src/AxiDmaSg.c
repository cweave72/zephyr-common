/*******************************************************************************
 *  @file: AxiDmaSg.c
 *  
 *  @brief: Peripheral module for AXI DMA v7.1
    Provides register access to the AXI DMA peripheral registers.
*******************************************************************************/
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
//#include <zephyr/cache.h>
//#include <zephyr/linker/section_tags.h>
//#include <zephyr/sys/util.h>
#include <zephyr/logging/log.h>
#include "AxiDmaSg.h"
#include "AxiDmaSg_rx.h"
#include "SwTimer.h"

LOG_MODULE_REGISTER(AxiDmaSg, CONFIG_AXIDMASG_LOG_LEVEL);

#define MM2S_REG_OFFSET     0
#define S2MM_REG_OFFSET     0x30

/* Register map (byte offsets). */
#define MM2S_DMACR         0x00
#define MM2S_DMASR         0x04
#define MM2S_CURDESC       0x08
#define MM2S_CURDESC_MSB   0x0c
#define MM2S_TAILDESC      0x10
#define MM2S_TAILDESC_MSB  0x14
#define S2MM_DMACR         0x30
#define S2MM_DMASR         0x34
#define S2MM_CURDESC       0x38
#define S2MM_CURDESC_MSB   0x3c
#define S2MM_TAILDESC      0x40
#define S2MM_TAILDESC_MSB  0x44

/* Common masks for DMACR reg. */
#define DMACR_RS            ((uint32_t)(0x1) << 0)
#define DMACR_RESET         ((uint32_t)(0x1) << 2)
#define DMACR_KEYHOLE       ((uint32_t)(0x1) << 3)
#define DMACR_CYCLBDENA     ((uint32_t)(0x1) << 4)
#define DMACR_IOCIRQEN      ((uint32_t)(0x1) << 12)
#define DMACR_DLYIRQEN      ((uint32_t)(0x1) << 13)
#define DMACR_ERRIRQEN      ((uint32_t)(0x1) << 14)
#define DMACR_IRQTHRESH     ((uint32_t)(0xff) << 16)
#define DMACR_IRQDELAY      ((uint32_t)(0xff) << 24)

/* Common masks for DMASR reg. */
#define DMASR_HALTED        ((uint32_t)(0x1) << 0)
#define DMASR_IDLE          ((uint32_t)(0x1) << 1)
#define DMASR_SGINCLD       ((uint32_t)(0x1) << 3)
#define DMASR_DMAINTERR     ((uint32_t)(0x1) << 4)
#define DMASR_DMASLVERR     ((uint32_t)(0x1) << 5)
#define DMASR_DMADECERR     ((uint32_t)(0x1) << 6)
#define DMASR_SGINTERR      ((uint32_t)(0x1) << 8)
#define DMASR_SGSLVERR      ((uint32_t)(0x1) << 9)
#define DMASR_SGDECERR      ((uint32_t)(0x1) << 10)
#define DMASR_IOCIRQ        ((uint32_t)(0x1) << 12)
#define DMASR_DLYIRQ        ((uint32_t)(0x1) << 13)
#define DMASR_ERRIRQ        ((uint32_t)(0x1) << 14)

/*  Macro for setting/clearing a bit in a register.
    Clear first then conditionally set.
    @param[in] reg  Register to effect.
    @param[in] mask  Mask of the bit's location.
    @param[in] state  1 to set; 0 to clear.
*/
#define REG_BIT_WRITE(reg, mask, state)                   \
do {                                                      \
    (reg) = ((reg) & ~(mask)) | ((state) ? (mask) : 0);   \
} while (0)

/*  Macro for writing a value to a bit-field in a u32.
    Clear first then conditionally set.
    @param[in] reg  Register to effect.
    @param[in] field  Field mask of the bit-field.
    @param[in] value  Value to be applied.
*/
#define REG_FIELD_WRITE(reg, field, val)                                               \
do {                                                                                   \
    (reg) = ((reg) & ~(field)) | (((uint32_t)(val) * ((field) & -(field))) & (field)); \
} while (0)
    
/*  Macro for reading a bit in a register.
    Evaluates to a 1 if the bit is set, 0 otherwise.
    @param[in] reg  Register to read.
    @param[in] mask  Mask of the bit's location.
*/
#define REG_BIT_READ(reg, mask)  (!!((reg) & (mask)))

/*  Macro for reading a field in a register.
    Evaluates to the field value.
    @param[in] reg  Register to read.
    @param[in] field  field mask of the field's location.
*/
#define REG_FIELD_READ(reg, field)  (((reg) & (field)) / ((field) & -(field)))

/* Set/Get macros for DMACR Fields. */
#define DMACR_RS_SET(reg, state)        REG_BIT_WRITE((reg), DMACR_RS, (state))
#define DMACR_RS_GET(reg)               REG_BIT_READ((reg), DMACR_RS)

#define DMACR_RESET_SET(reg, state)     REG_BIT_WRITE((reg), DMACR_RESET, (state))
#define DMACR_RESET_GET(reg)            REG_BIT_READ((reg), DMACR_RESET)

#define DMACR_KEYHOLE_SET(reg, state)   REG_BIT_WRITE((reg), DMACR_KEYHOLE, (state))
#define DMACR_KEYHOLE_GET(reg)          REG_BIT_READ((reg), DMACR_KEYHOLE)

#define DMACR_CYCLBDENA_SET(reg, state) REG_BIT_WRITE((reg), DMACR_CYCLBDENA, (state))
#define DMACR_CYCLBDENA_GET(reg)        REG_BIT_READ((reg), DMACR_CYCLBDENA)

#define DMACR_IOCIRQEN_SET(reg, state)  REG_BIT_WRITE((reg), DMACR_IOCIRQEN, (state))
#define DMACR_IOCIRQEN_GET(reg)         REG_BIT_READ((reg), DMACR_IOCIRQEN)

#define DMACR_DLYIRQEN_SET(reg, state)  REG_BIT_WRITE((reg), DMACR_DLYIRQEN, (state))
#define DMACR_DLYIRQEN_GET(reg)         REG_BIT_READ((reg), DMACR_DLYIRQEN)

#define DMACR_ERRIRQEN_SET(reg, state)  REG_BIT_WRITE((reg), DMACR_ERRIRQEN, (state))
#define DMACR_ERRIRQEN_GET(reg)         REG_BIT_READ((reg), DMACR_ERRIRQEN)

#define DMACR_IRQTHRESH_SET(reg, val)   REG_FIELD_WRITE((reg), DMACR_IRQTHRESH, (val))
#define DMACR_IRQTHRESH_GET(reg)        REG_FIELD_READ((reg), DMACR_IRQTHRESH)

#define DMACR_IRQDELAY_SET(reg, val)    REG_FIELD_WRITE((reg), DMACR_IRQDELAY, (val))
#define DMACR_IRQDELAY_GET(reg)         REG_FIELD_READ((reg), DMACR_IRQDELAY)

/* Helper macros for getting DMASR bits. */
#define DMASR_HALTED_GET(reg)           REG_BIT_READ((reg), DMASR_HALTED)
#define DMASR_IDLE_GET(reg)             REG_BIT_READ((reg), DMASR_IDLE)
#define DMASR_SGINCLD_GET(reg)          REG_BIT_READ((reg), DMASR_SGINCLD)
#define DMASR_DMAINTERR_GET(reg)        REG_BIT_READ((reg), DMASR_DMAINTERR)
#define DMASR_DMASLVERR_GET(reg)        REG_BIT_READ((reg), DMASR_DMASLVERR)
#define DMASR_DMADECERR_GET(reg)        REG_BIT_READ((reg), DMASR_DMADECERR)
#define DMASR_SGINTERR_GET(reg)         REG_BIT_READ((reg), DMASR_SGINTERR)
#define DMASR_SGSLVERR_GET(reg)         REG_BIT_READ((reg), DMASR_SGSLVERR)
#define DMASR_SGDECERR_GET(reg)         REG_BIT_READ((reg), DMASR_SGDECERR)
#define DMASR_IOCIRQ_GET(reg)           REG_BIT_READ((reg), DMASR_IOCIRQ)
#define DMASR_DLYIRQ_GET(reg)           REG_BIT_READ((reg), DMASR_DLYIRQ)
#define DMASR_ERRIRQ_GET(reg)           REG_BIT_READ((reg), DMASR_ERRIRQ)
/* Clearing IRQs (write 1 to clear). */
#define DMASR_IOCIRQ_CLR(reg)           REG_BIT_WRITE((reg), DMASR_IOCIRQ, 1)
#define DMASR_DLYIRQ_CLR(reg)           REG_BIT_WRITE((reg), DMASR_DLYIRQ, 1)
#define DMASR_ERRIRQ_CLR(reg)           REG_BIT_WRITE((reg), DMASR_ERRIRQ, 1)

/* Macros for register access. */
#define PERIPH_POKE(offset, val)\
    fpga_reg_write32(fpga_reg, (offset), (val))

#define PERIPH_PEEK(offset, pval)\
    fpga_reg_read32(fpga_reg, (offset), (pval))


static fpga_reg_t *fpga_reg = NULL;

static K_MUTEX_DEFINE(mut);
#define lock()                         \
do {                                   \
    if (!k_is_in_isr())                \
    {                                  \
        k_mutex_lock(&mut, K_FOREVER); \
    }                                  \
} while (0)

#define unlock()                       \
do {                                   \
    if (!k_is_in_isr())                \
    {                                  \
        k_mutex_unlock(&mut);          \
    }                                  \
} while (0)


/******************************************************************************
    check_periph_access
*//**
    @brief Checks peripheral access.
******************************************************************************/
static int
check_periph_access(void)
{
    uint32_t reg;
    int ret;

    if ((ret = PERIPH_PEEK(AXIDMASG_MM2S_DMASR, &reg)) < 0)
    {
        return ret;
    }

    return 0;
}

/******************************************************************************
    is_sg_included
*//**
    @brief Checks if scatter-gather is included.
******************************************************************************/
static bool
is_sg_included(void)
{
    uint32_t reg;

    lock();
    PERIPH_PEEK(AXIDMASG_MM2S_DMASR, &reg);
    unlock();

    if (!DMASR_SGINCLD_GET(reg))
    {
        LOG_ERR("Scatter-gather not present in AXI DMA IP. (dmasr=0x%08x)", reg);
        return false;
    }

    return true;
}

/******************************************************************************
    [docimport AxiDmaSg_isHalted]
*//**
    @brief Queries if the DMA is halted.
    @param[in] path  Which DMA direction see AxiDmaSg.h
    @param[out] halted  Halted state.
    @return Returns 0 on success, negative on error.
******************************************************************************/
int
AxiDmaSg_isHalted(AxiDmaSg_path_t path, bool *halted)
{
    uint32_t reg = 0;
    uint32_t offset;
    int ret = 0;

    *halted = true;

    switch (path)
    {
    case AXIDMASG_MM2S: offset = (uint32_t)AXIDMASG_MM2S_DMASR; break;
    case AXIDMASG_S2MM: offset = (uint32_t)AXIDMASG_S2MM_DMASR; break;
    default: LOG_ERR("Invalid DMA path."); ret = -EINVAL; break;
    }

    if (ret < 0)
    {
        return ret;
    }

    lock();
    ret = PERIPH_PEEK(offset, &reg);
    unlock();

    if (!(reg & AXIDMASG_DMASR_HALTED))
    {
        /* DMA is not halted. */
        *halted = false;
    }

    return ret;
}

/******************************************************************************
    [docimport AxiDmaSg_regRead]
*//**
    @brief Wrapper for peripheral register reads.
    @param[in] reg  Which register offset.
    @param[out] val  The register offset content read.
    @return Returns 0 on success, negative on error.
******************************************************************************/
int
AxiDmaSg_regRead(AxiDmaSg_reg_t reg, uint32_t *val)
{
    int ret;

    if (!val)
    {
        return -EINVAL;
    }

    *val = 0;

    if (reg > AXIDMASG_S2MM_TAILDESC_MSB)
    {
        LOG_ERR("Invalid register offset: 0x%02x", reg);
        return -EINVAL;
    }

    lock();
    ret = PERIPH_PEEK((uint32_t)reg, val);
    unlock();
    return ret;
}

/******************************************************************************
    [docimport AxiDmaSg_regWrite]
*//**
    @brief Wrapper for peripheral register writes.
    @param[in] reg  Which register offset.
    @param[in] val  The register offset content to write.
    @return Returns 0 on success, negative on error.
******************************************************************************/
int
AxiDmaSg_regWrite(AxiDmaSg_reg_t reg, uint32_t val)
{
    int ret;

    if (reg > AXIDMASG_S2MM_TAILDESC_MSB)
    {
        LOG_ERR("Invalid register offset: 0x%02x", reg);
        return -EINVAL;
    }

    lock();
    ret = PERIPH_POKE((uint32_t)reg, val);
    unlock();
    return ret;
}

/******************************************************************************
    [docimport AxiDmaSg_reset]
*//**
    @brief IP core reset.
    @return Returns 0 on succes, -1 on error.
******************************************************************************/
int
AxiDmaSg_reset(void)
{
    uint32_t reg = 0;
    uint8_t tickcnt = 10;
    int ret = 0;
    bool halted;

    LOG_WRN("Resetting DMA.");

    /* Lock the entire reset procedure. */
    lock();

    /* Set DMACR reset bit. */
    DMACR_RESET_SET(reg, 1);
    PERIPH_POKE((uint32_t)AXIDMASG_MM2S_DMACR, reg);

    SwTimer_sleepUs(10);
    PERIPH_PEEK((uint32_t)AXIDMASG_MM2S_DMACR, &reg);

    /* Wait for reset bit to clear. */
    while (DMACR_RESET_GET(reg))
    {
        k_sleep(K_TICKS(1));
        PERIPH_PEEK((uint32_t)AXIDMASG_MM2S_DMACR, &reg);
        tickcnt--;
        if (tickcnt == 0)
        {
            LOG_ERR("Timeout waiting for reset to complete.");
            ret = -ETIMEDOUT;
            goto exit;
        }
    }

    /* Ensure halted state (direction does not matter). */
    AxiDmaSg_isHalted(AXIDMASG_MM2S, &halted);
    if (!halted)
    {
        LOG_ERR("DMA did not halt after reset.");
        ret = -1;
    }

exit:
    unlock();

    /* On successful reset, call each channel reset recovery function. */
    if (ret == 0)
    {
        AxiDmaSg_rx_resetRecover();
        //AxiDmaSg_tx_resetRecover();
    }

    return ret;
}

/******************************************************************************
    [docimport AxiDmaSg_init]
*//**
    @brief Initializes the peripheral.

    @param[in] reg  fpga_reg_t object of the controller registers
    (initialized, size 0x48 bytes or more).
    @return -EINVAL on error.
******************************************************************************/
int
AxiDmaSg_init(fpga_reg_t *reg)
{
    int ret;

    if ((reg == NULL) || !reg->mapped)
    {
        LOG_ERR("reg must be an initialized fpga_reg_t object.");
        return -EINVAL;
    }

    fpga_reg = reg;

    ret = check_periph_access();
    if (ret < 0)
    {
        LOG_ERR("Error reading from peripheral: %d", ret);
        fpga_reg = NULL;
        return -EINVAL;
    }

    /* Ensure Scatter-gather is present. */
    if (!is_sg_included())
    {
        return -EINVAL;
    }

    /* Register initializations. */
    ret = AxiDmaSg_reset();
    if (ret < 0)
    {
        return -1;
    }

    return 0;
}
