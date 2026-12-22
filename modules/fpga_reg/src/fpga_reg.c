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
    /* Set safe values first. fpga_reg_deinit() can then run at any time. */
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
