/*******************************************************************************
 *  @file: AxiDmaSg.h
 *   
 *  @brief: Header for AXI DMA with Scatter-Gather
*******************************************************************************/
#ifndef AXIDMASG_H
#define AXIDMASG_H

#include <stdint.h>
#include <stdbool.h>
#include "fpga_reg.h"

/** @brief Axi DMA descriptor object. */
typedef struct AxiDmaSg_desc_t
{
    uint32_t nextdesc;
    uint32_t nextdesc_msb;
    uint32_t buffer_addr;
    uint32_t buffer_addr_msb;
    uint32_t rsvd[2];
    uint32_t control;
    uint32_t status;
    uint32_t app[5];
} __attribute__((aligned(64))) AxiDmaSg_desc_t;

typedef enum AxiDmaSg_path_t
{
    AXIDMASG_MM2S = 0,
    AXIDMASG_S2MM = 1,
    AXIDMASG_TX   = AXIDMASG_MM2S,
    AXIDMASG_RX   = AXIDMASG_S2MM
} AxiDmaSg_path_t;

/* Reg byte offsets. */
typedef enum AxiDmaSg_reg_t
{
    AXIDMASG_MM2S_DMACR         = 0x00,
    AXIDMASG_MM2S_DMASR         = 0x04,
    AXIDMASG_MM2S_CURDESC       = 0x08,
    AXIDMASG_MM2S_CURDESC_MSB   = 0x0c,
    AXIDMASG_MM2S_TAILDESC      = 0x10,
    AXIDMASG_MM2S_TAILDESC_MSB  = 0x14,
    AXIDMASG_S2MM_DMACR         = 0x30,
    AXIDMASG_S2MM_DMASR         = 0x34,
    AXIDMASG_S2MM_CURDESC       = 0x38,
    AXIDMASG_S2MM_CURDESC_MSB   = 0x3c,
    AXIDMASG_S2MM_TAILDESC      = 0x40,
    AXIDMASG_S2MM_TAILDESC_MSB  = 0x44
    
} AxiDmaSg_reg_t;

/* Common masks for DMACR reg. */
#define AXIDMASG_DMACR_RS            ((uint32_t)(0x1) << 0)
#define AXIDMASG_DMACR_RESET         ((uint32_t)(0x1) << 2)
#define AXIDMASG_DMACR_KEYHOLE       ((uint32_t)(0x1) << 3)
#define AXIDMASG_DMACR_CYCLBDENA     ((uint32_t)(0x1) << 4)
#define AXIDMASG_DMACR_IOCIRQEN      ((uint32_t)(0x1) << 12)
#define AXIDMASG_DMACR_DLYIRQEN      ((uint32_t)(0x1) << 13)
#define AXIDMASG_DMACR_ERRIRQEN      ((uint32_t)(0x1) << 14)
#define AXIDMASG_DMACR_IRQTHRESH     ((uint32_t)(0xff) << 16)
#define AXIDMASG_DMACR_IRQDELAY      ((uint32_t)(0xff) << 24)

/* Common masks for DMASR reg. */
#define AXIDMASG_DMASR_HALTED        ((uint32_t)(0x1) << 0)
#define AXIDMASG_DMASR_IDLE          ((uint32_t)(0x1) << 1)
#define AXIDMASG_DMASR_SGINCLD       ((uint32_t)(0x1) << 3)
#define AXIDMASG_DMASR_DMAINTERR     ((uint32_t)(0x1) << 4)
#define AXIDMASG_DMASR_DMASLVERR     ((uint32_t)(0x1) << 5)
#define AXIDMASG_DMASR_DMADECERR     ((uint32_t)(0x1) << 6)
#define AXIDMASG_DMASR_SGINTERR      ((uint32_t)(0x1) << 8)
#define AXIDMASG_DMASR_SGSLVERR      ((uint32_t)(0x1) << 9)
#define AXIDMASG_DMASR_SGDECERR      ((uint32_t)(0x1) << 10)
#define AXIDMASG_DMASR_IOCIRQ        ((uint32_t)(0x1) << 12)
#define AXIDMASG_DMASR_DLYIRQ        ((uint32_t)(0x1) << 13)
#define AXIDMASG_DMASR_ERRIRQ        ((uint32_t)(0x1) << 14)

/* Descriptor control masks. */
#define AXIDMASG_DESC_CONTROL_BUF_LEN   (uint32_t)0x03ffffff

/* Descriptor status masks. */
#define AXIDMASG_DESC_STATUS_XFER_LEN   (uint32_t)0x03ffffff
#define AXIDMASG_DESC_STATUS_EOF        (uint32_t)(0x1 << 26) /* S2MM only */
#define AXIDMASG_DESC_STATUS_SOF        (uint32_t)(0x1 << 27) /* S2MM only */
#define AXIDMASG_DESC_STATUS_INTERR     (uint32_t)(0x1 << 28)
#define AXIDMASG_DESC_STATUS_SLVERR     (uint32_t)(0x1 << 29)
#define AXIDMASG_DESC_STATUS_DECERR     (uint32_t)(0x1 << 30)
#define AXIDMASG_DESC_STATUS_CMPLT      (uint32_t)(0x1 << 31)

/******************************************************************************
    [docexport AxiDmaSg_isHalted]
*//**
    @brief Queries if the DMA is halted.
    @param[in] path  Which DMA direction see AxiDmaSg.h
    @param[out] halted  Halted state.
    @return Returns 0 on success, negative on error.
******************************************************************************/
int
AxiDmaSg_isHalted(AxiDmaSg_path_t path, bool *halted);

/******************************************************************************
    [docexport AxiDmaSg_regRead]
*//**
    @brief Wrapper for peripheral register reads.
    @param[in] reg  Which register offset.
    @param[out] val  The register offset content read.
    @return Returns 0 on success, negative on error.
******************************************************************************/
int
AxiDmaSg_regRead(AxiDmaSg_reg_t reg, uint32_t *val);

/******************************************************************************
    [docexport AxiDmaSg_regWrite]
*//**
    @brief Wrapper for peripheral register writes.
    @param[in] reg  Which register offset.
    @param[in] val  The register offset content to write.
    @return Returns 0 on success, negative on error.
******************************************************************************/
int
AxiDmaSg_regWrite(AxiDmaSg_reg_t reg, uint32_t val);

/******************************************************************************
    [docexport AxiDmaSg_reset]
*//**
    @brief IP core reset.
    @return Returns 0 on succes, -1 on error.
******************************************************************************/
int
AxiDmaSg_reset(void);

/******************************************************************************
    [docexport AxiDmaSg_init]
*//**
    @brief Initializes the peripheral.

    @param[in] reg  fpga_reg_t object of the controller registers
    (initialized, size 0x48 bytes or more).
    @return -EINVAL on error.
******************************************************************************/
int
AxiDmaSg_init(fpga_reg_t *reg);
#endif
