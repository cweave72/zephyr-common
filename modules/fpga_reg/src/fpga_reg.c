/*******************************************************************************
 *  @file: fpga_reg.c
 *
 *  @brief: Library for register-level FPGA access (Zephyr port).
 *
 *  The Linux library maps /dev/mem with mmap(). This port maps the physical
 *  register space with device_map() as device memory (not cacheable). With
 *  CONFIG_KERNEL_DIRECT_MAP, the virtual address is equal to the physical
 *  address. Thus Zephyr uses the same addresses as Linux and the HDL.
*******************************************************************************/
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/sys/device_mmio.h>
#include <zephyr/logging/log.h>
#include "fpga_reg.h"

LOG_MODULE_REGISTER(fpga_reg, CONFIG_FPGA_REG_LOG_LEVEL);

#if defined(CONFIG_KERNEL_DIRECT_MAP)
#define FPGA_REG_MAP_FLAGS  (K_MEM_CACHE_NONE | K_MEM_DIRECT_MAP)
#else
#define FPGA_REG_MAP_FLAGS  K_MEM_CACHE_NONE
#endif

/** @brief State bit of a maskselect write word (WbReg32). */
#define MASKSELECT_STATE    BIT(0)

/** @brief Address of the register at offset from the register base. */
#define REG_ADDR(reg, offset)   ((reg)->map_base + (offset))

/******************************************************************************
    check_access
*//**
    @brief Checks that an access of len words at offset is aligned and stays
    in the register space.
    @return -EINVAL on error.
******************************************************************************/
static int
check_access(fpga_reg_t *reg, uint32_t offset, uint32_t len, bool keyhole)
{
    uint64_t end;

    if (!reg)
    {
        LOG_ERR("Register object is NULL.");
        return -EINVAL;
    }

    if (!reg->mapped)
    {
        LOG_ERR("Register space is not mapped.");
        return -EINVAL;
    }

    if ((offset & 0x3) != 0)
    {
        LOG_ERR("offset must be 32-bit aligned (0x%08x).", offset);
        return -EINVAL;
    }

    if (len == 0)
    {
        LOG_ERR("len must be 1 or more.");
        return -EINVAL;
    }

    /* Keyhole access uses one register. Use 64 bits to prevent overflow. */
    end = (uint64_t)offset + (keyhole ? 1 : (uint64_t)len) * 4;
    if (end > reg->size)
    {
        LOG_ERR("Access would over-run register space: "
            "base_addr=0x%08x, size=%u, offset=0x%08x, len=%u, keyhole=%d",
            reg->base_addr,
            reg->size,
            offset,
            len,
            keyhole);
        return -EINVAL;
    }

    return 0;
}

/******************************************************************************
    [docimport fpga_reg_readArray32]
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
    bool keyhole)
{
    mm_reg_t addr;
    int ret;

    ret = check_access(reg, offset, len, keyhole);
    if (ret != 0)
    {
        return ret;
    }

    addr = REG_ADDR(reg, offset);

    for (uint32_t i = 0; i < len; i++)
    {
        dest[i] = sys_read32(addr + (keyhole ? 0 : i * 4));
    }

    return 0;
}

/******************************************************************************
    [docimport fpga_reg_writeArray32]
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
    bool keyhole)
{
    mm_reg_t addr;
    int ret;

    ret = check_access(reg, offset, len, keyhole);
    if (ret != 0)
    {
        return ret;
    }

    addr = REG_ADDR(reg, offset);

    for (uint32_t i = 0; i < len; i++)
    {
        sys_write32(src[i], addr + (keyhole ? 0 : i * 4));
    }

    return 0;
}

/******************************************************************************
    [docimport fpga_reg_readbit]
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
fpga_reg_readbit(fpga_reg_t *reg, uint32_t offset, uint32_t mask)
{
    uint32_t val;

    if (fpga_reg_read32(reg, offset, &val) != 0)
    {
        return 0;
    }

    return ((val & mask) != 0) ? 1 : 0;
}

/******************************************************************************
    [docimport fpga_reg_writebit]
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
    uint8_t state)
{
    /* Bit 0 of the write word is the state. The mask uses bits 31..1. */
    if ((mask == 0) || ((mask & MASKSELECT_STATE) != 0))
    {
        LOG_ERR("mask must select bits 31..1 only (0x%08x).", mask);
        return -EINVAL;
    }

    return fpga_reg_write32(reg, offset,
        mask | ((state != 0) ? MASKSELECT_STATE : 0));
}

/******************************************************************************
    [docimport fpga_reg_init_dev]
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
    uint32_t size)
{
    /* Set safe values first. fpga_reg_deinit() and the lock can then run at
       any time, also after an init error. */
    k_mutex_init(&reg->lock);
    reg->mapped = false;
    reg->map_base = 0;
    reg->base_addr = base_addr;
    reg->size = size;

    if ((dev != NULL) && (strcmp(dev, "/dev/mem") != 0))
    {
        LOG_ERR("Device %s is not supported. Use NULL or /dev/mem.", dev);
        return -ENOTSUP;
    }

    if (size == 0)
    {
        LOG_ERR("size must be 1 or more.");
        return -EINVAL;
    }

    /* A mapping failure in the kernel causes k_panic(). Check the size and
       the address range here and return an error instead. */
    if (size > CONFIG_FPGA_REG_MAX_SIZE)
    {
        LOG_ERR("size %u is more than CONFIG_FPGA_REG_MAX_SIZE (%u).",
            size, (uint32_t)CONFIG_FPGA_REG_MAX_SIZE);
        return -EINVAL;
    }

    if ((uint64_t)base_addr + size > ((uint64_t)UINT32_MAX + 1))
    {
        LOG_ERR("Register space wraps past the end of the address space: "
            "base_addr=0x%08x, size=%u", base_addr, size);
        return -EINVAL;
    }

    device_map(&reg->map_base, base_addr, size, FPGA_REG_MAP_FLAGS);
    reg->mapped = true;

    LOG_DBG("Mapped memory: base_addr=0x%08x, size=%u, map_base=0x%08lx",
        base_addr, size, (unsigned long)reg->map_base);

    return 0;
}

/******************************************************************************
    [docimport fpga_reg_init]
*//**
    @brief Initializes an fpga_reg object for use. Maps the physical address.
    @param[in] reg  fpga_reg_t object (uninitialized).
    @param[in] base_addr  Physical register base address.
    @param[in] size  Register space size (bytes).
    @return 0 on success, negative errno on error.
******************************************************************************/
int
fpga_reg_init(fpga_reg_t *reg, uint32_t base_addr, uint32_t size)
{
    return fpga_reg_init_dev(reg, NULL, base_addr, size);
}

/******************************************************************************
    [docimport fpga_reg_deinit]
*//**
    @brief Un-initializes an fpga_reg object. Removes the mapping.
    @param[in] reg  fpga_reg_t object.
******************************************************************************/
void
fpga_reg_deinit(fpga_reg_t *reg)
{
    if (!reg->mapped)
    {
        return;
    }

#if defined(CONFIG_MMU)
    k_mem_unmap_phys_bare((uint8_t *)reg->map_base, reg->size);
#endif
    reg->mapped = false;
    reg->map_base = 0;
}
