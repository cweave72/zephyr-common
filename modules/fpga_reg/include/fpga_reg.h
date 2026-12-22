/*******************************************************************************
 *  @file: fpga_reg.h
 *
 *  @brief: Header defining FPGA register-based access object (Zephyr port).
 *
 *  The API is the same as the Linux library in common-linux/fpga_reg. The
 *  Zephyr port maps the physical register space with device_map() instead of
 *  mmap() of /dev/mem.
*******************************************************************************/
#ifndef FPGA_REG_H
#define FPGA_REG_H

#include <stdint.h>
#include <stdbool.h>
#include <zephyr/sys/device_mmio.h>

/** @brief FPGA register object.
*/
typedef struct fpga_reg_t
{
    uint32_t base_addr;     /**< Physical base address of the register space. */
    uint32_t size;          /**< Size of the register space (bytes). */
    mm_reg_t map_base;      /**< Address of base_addr in the Zephyr mapping.
                                 Equal to base_addr with the direct map. */
    bool mapped;            /**< true after a successful init. */

} fpga_reg_t;

/******************************************************************************
    fpga_reg_read32
*//**
    @brief Reads a 32-bit register.
    @param[in] reg  fpga_reg_t object.
    @param[in] offset  Register offset from base.
    @param[out] val  The value read.
    @return -EINVAL on error.
******************************************************************************/
#define fpga_reg_read32(reg, offset, val)\
    fpga_reg_readArray32((reg), (offset), (val), 1, true)

/******************************************************************************
    fpga_reg_write32
*//**
    @brief Writes a 32-bit register.
    @param[in] reg  fpga_reg_t object.
    @param[in] offset  Register offset from base.
    @param[in] val  Value to write.
    @return -EINVAL on error.
    @note The compound literal (uint32_t){ (val) } holds val, so that the
    array function gets a pointer.
******************************************************************************/
#define fpga_reg_write32(reg, offset, val)\
    fpga_reg_writeArray32((reg), (offset), &(uint32_t){ (val) }, 1, true)

/******************************************************************************
    [docexport fpga_reg_readArray32]
*//**
    @brief Reads an array of 32-bit registers.
    @param[in] reg  fpga_reg_t object.
    @param[in] offset  Register offset from base.
    @param[in] dest  Destination array.
    @param[in] len  Number of words to read.
    @param[in] keyhole  Perform keyhole reads (do not increment offset).
    @return -EINVAL on error.
******************************************************************************/
int
fpga_reg_readArray32(
    fpga_reg_t *reg,
    uint32_t offset,
    uint32_t *dest,
    uint32_t len,
    bool keyhole);

/******************************************************************************
    [docexport fpga_reg_writeArray32]
*//**
    @brief Writes an array of 32-bit registers.
    @param[in] reg  fpga_reg_t object.
    @param[in] offset  Register offset from base.
    @param[in] src  Source array.
    @param[in] len  Number of words to write.
    @param[in] keyhole  Perform keyhole writes (do not increment offset).
    @return -EINVAL on error.
******************************************************************************/
int
fpga_reg_writeArray32(
    fpga_reg_t *reg,
    uint32_t offset,
    const uint32_t *src,
    uint32_t len,
    bool keyhole);

/******************************************************************************
    [docexport fpga_reg_init_dev]
*//**
    @brief Initializes an fpga_reg object with a specified device.
    @param[in] reg  fpga_reg_t object (uninitialized).
    @param[in] dev  NULL or "/dev/mem": map the physical address. Zephyr has
    no device files. Other values return -ENOTSUP.
    @param[in] base_addr  Physical register base address.
    @param[in] size  Register space size (bytes).
    @return 0 on success, negative errno on error.
******************************************************************************/
int
fpga_reg_init_dev(
    fpga_reg_t *reg,
    const char *dev,
    uint32_t base_addr,
    uint32_t size);

/******************************************************************************
    [docexport fpga_reg_init]
*//**
    @brief Initializes an fpga_reg object for use. Maps the physical address.
    @param[in] reg  fpga_reg_t object (uninitialized).
    @param[in] base_addr  Physical register base address.
    @param[in] size  Register space size (bytes).
    @return 0 on success, negative errno on error.
******************************************************************************/
int
fpga_reg_init(fpga_reg_t *reg, uint32_t base_addr, uint32_t size);

/******************************************************************************
    [docexport fpga_reg_deinit]
*//**
    @brief Un-initializes an fpga_reg object. Removes the mapping.
    @param[in] reg  fpga_reg_t object.
******************************************************************************/
void
fpga_reg_deinit(fpga_reg_t *reg);
#endif
