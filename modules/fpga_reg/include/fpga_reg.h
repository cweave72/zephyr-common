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
#include <zephyr/kernel.h>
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
    struct k_mutex lock;    /**< Caller-held lock (fpga_reg_lock()). */

} fpga_reg_t;

/******************************************************************************
    fpga_reg_lock
*//**
    @brief Locks the fpga_reg object. Blocks until the lock is available.
    @param[in] reg  fpga_reg_t object.
    @return 0 on success.
    @note The access functions do not use the lock. A single access (read32,
    write32, readbit, writebit) is one bus access and needs no lock. Hold the
    lock across a sequence of accesses that other threads must not
    interrupt, for example an index write and a data read, or a FIFO burst.
    The lock is a k_mutex: use it in thread context only, not in an ISR. The
    same thread can lock again (the lock counts).
******************************************************************************/
#define fpga_reg_lock(reg)\
    k_mutex_lock(&(reg)->lock, K_FOREVER)

/******************************************************************************
    fpga_reg_unlock
*//**
    @brief Unlocks the fpga_reg object.
    @param[in] reg  fpga_reg_t object.
    @return 0 on success. -EINVAL if the object is not locked. -EPERM if
    another thread holds the lock.
******************************************************************************/
#define fpga_reg_unlock(reg)\
    k_mutex_unlock(&(reg)->lock)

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
    [docexport fpga_reg_readbit]
*//**
    @brief Reads the state of the bit that mask selects. For a WbReg32
    maskselect register, the read value has the register bits in bits 31..1,
    so use the same mask as for fpga_reg_writebit().
    @param[in] reg  fpga_reg_t object.
    @param[in] offset  Register offset from base.
    @param[in] mask  Bit select mask. Use one bit. With more bits, the state
    is 1 if one or more of the bits is 1.
    @return 1 if the bit is 1, 0 if the bit is 0. An access error returns 0
    and writes an error log message.
******************************************************************************/
uint8_t
fpga_reg_readbit(fpga_reg_t *reg, uint32_t offset, uint32_t mask);

/******************************************************************************
    [docexport fpga_reg_writebit]
*//**
    @brief Maskselect write (WbReg32 CTRL, ICREG, and CCREG registers).
    Writes one word: bits 31..1 are the mask, bit 0 is the state. The
    hardware sets the register bits that the mask selects to the state. The
    other register bits do not change. There is no read.
    @param[in] reg  fpga_reg_t object.
    @param[in] offset  Register offset from base.
    @param[in] mask  Register bits to change (bits 31..1). Bit 0 must be 0.
    @param[in] state  0: clear the bits. Other values: set the bits.
    @return -EINVAL on error (also if mask is 0 or bit 0 of mask is 1).
    @note The write is one bus access. Thus it is atomic with other bus
    masters (for example Linux on CPU0).
******************************************************************************/
int
fpga_reg_writebit(
    fpga_reg_t *reg,
    uint32_t offset,
    uint32_t mask,
    uint8_t state);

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
