/*******************************************************************************
 *  @file: WbIrqCtrl.c
 *
 *  @brief: Source for the FPGA Wishbone IRQ controller.
 *
 *  Hardware rules (WbIrqCtrl.vhd):
 *  - IRQ numbers are 1 to NUM_IRQS. Bit n of a register is IRQ n. Bit 0 is
 *    the state bit of the IRQMASK maskselect write.
 *  - A rising edge of (input and mask) sets pending. A disable clears
 *    pending. An acknowledge clears pending only if the input is low.
*******************************************************************************/
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <zephyr/logging/log.h>
#include "WbIrqCtrl.h"

LOG_MODULE_REGISTER(WbIrqCtrl, CONFIG_WBIRQCTRL_LOG_LEVEL);

#define NUM_IRQS            CONFIG_WBIRQCTRL_NUM_IRQS

/* Register map (byte offsets). */
#define IRQMASK_REG         0x0     /* Maskselect write. 1 = enabled. */
#define IRQACK_REG          0x4     /* Write 1 to bit n: ack IRQ n. */
#define IRQNUM_REG          0x8     /* Lowest pending IRQ. 0 = none. */
#define REG_SPACE_SIZE      0xc

/* Mask of an IRQ number. */
#define IRQNUM_MASK(irqnum) BIT(irqnum)

/* Mask of all IRQs (bits NUM_IRQS..1). */
#define ALL_IRQS_MASK       GENMASK(NUM_IRQS, 1)

/* Macros for register access. */
#define PERIPH_POKE(offset, val)\
    fpga_reg_write32(fpga_reg, (offset), (val))

#define PERIPH_PEEK(offset, pval)\
    fpga_reg_read32(fpga_reg, (offset), (pval))

#define PERIPH_POKE_BIT(offset, mask, state)\
    fpga_reg_writebit(fpga_reg, (offset), (mask), (state))

#define PERIPH_PEEK_BIT(offset, mask)\
    fpga_reg_readbit(fpga_reg, (offset), (mask))

static fpga_reg_t *fpga_reg = NULL;

/* Entry of each IRQ. Index 0 is not used. */
static WbIrqCtrl_entry_t *handlers[NUM_IRQS + 1];

/******************************************************************************
    check_irqnum
*//**
    @brief Checks that the controller is initialized and irqnum is valid.
    @return -EINVAL on error.
******************************************************************************/
static int
check_irqnum(uint32_t irqnum)
{
    if (fpga_reg == NULL)
    {
        LOG_ERR("Controller is not initialized.");
        return -EINVAL;
    }

    if ((irqnum == 0) || (irqnum > NUM_IRQS))
    {
        LOG_ERR("Invalid irqnum (%u). Range is 1 to %u.",
            irqnum, (unsigned int)NUM_IRQS);
        return -EINVAL;
    }

    return 0;
}

/******************************************************************************
    getRegisteredEntry
*//**
    @brief Gets the registered entry of an IRQ.
    @param[in] irqnum  IRQ number (1 to NUM_IRQS).
    @return The entry. NULL if irqnum has no entry or is not valid.
******************************************************************************/
static WbIrqCtrl_entry_t *
getRegisteredEntry(uint32_t irqnum)
{
    if ((irqnum == 0) || (irqnum > NUM_IRQS))
    {
        return NULL;
    }

    return handlers[irqnum];
}

/******************************************************************************
    [docimport WbIrqCtrl_enable_irq]
*//**
    @brief Enables an IRQ. If the IRQ input is high, the enable sets the IRQ
    pending.
    @param[in] irqnum  IRQ number (1 to CONFIG_WBIRQCTRL_NUM_IRQS).
    @return -EINVAL on error.
******************************************************************************/
int
WbIrqCtrl_enable_irq(uint32_t irqnum)
{
    int ret = check_irqnum(irqnum);

    if (ret != 0)
    {
        return ret;
    }

    return PERIPH_POKE_BIT(IRQMASK_REG, IRQNUM_MASK(irqnum), 1);
}

/******************************************************************************
    [docimport WbIrqCtrl_disable_irq]
*//**
    @brief Disables an IRQ. The disable also clears the pending bit of the
    IRQ.
    @param[in] irqnum  IRQ number (1 to CONFIG_WBIRQCTRL_NUM_IRQS).
    @return -EINVAL on error.
******************************************************************************/
int
WbIrqCtrl_disable_irq(uint32_t irqnum)
{
    int ret = check_irqnum(irqnum);

    if (ret != 0)
    {
        return ret;
    }

    return PERIPH_POKE_BIT(IRQMASK_REG, IRQNUM_MASK(irqnum), 0);
}

/******************************************************************************
    [docimport WbIrqCtrl_is_enabled]
*//**
    @brief Reads the enable state of an IRQ.
    @param[in] irqnum  IRQ number (1 to CONFIG_WBIRQCTRL_NUM_IRQS).
    @return true if the IRQ is enabled. false if not, or on error.
******************************************************************************/
bool
WbIrqCtrl_is_enabled(uint32_t irqnum)
{
    if (check_irqnum(irqnum) != 0)
    {
        return false;
    }

    return PERIPH_PEEK_BIT(IRQMASK_REG, IRQNUM_MASK(irqnum)) != 0;
}

/******************************************************************************
    [docimport WbIrqCtrl_register_handler]
*//**
    @brief Registers a handler for an IRQ. Replaces a registered entry. Does
    not enable the IRQ: call WbIrqCtrl_enable_irq() after this function.
    @param[in] entry  Pointer to an initialized WbIrqCtrl_entry_t object.
    @param[in] irqnum  IRQ number (1 to CONFIG_WBIRQCTRL_NUM_IRQS).
    @return -EINVAL on error.
******************************************************************************/
int
WbIrqCtrl_register_handler(WbIrqCtrl_entry_t *entry, uint32_t irqnum)
{
    unsigned int key;
    int ret = check_irqnum(irqnum);

    if (ret != 0)
    {
        return ret;
    }

    if ((entry == NULL) || (entry->handler == NULL))
    {
        LOG_ERR("entry and entry->handler must be non-NULL.");
        return -EINVAL;
    }

    /* Prevent a change while WbIrqCtrl_ISR() reads the entry. */
    key = irq_lock();
    handlers[irqnum] = entry;
    irq_unlock(key);

    LOG_INF("Registered handler for IRQNUM %u.", irqnum);
    return 0;
}

/******************************************************************************
    [docimport WbIrqCtrl_unregister_handler]
*//**
    @brief Disables an IRQ and removes its entry.
    @param[in] irqnum  IRQ number (1 to CONFIG_WBIRQCTRL_NUM_IRQS).
    @return -EINVAL on error.
******************************************************************************/
int
WbIrqCtrl_unregister_handler(uint32_t irqnum)
{
    unsigned int key;
    int ret = check_irqnum(irqnum);

    if (ret != 0)
    {
        return ret;
    }

    /* Disable first. The IRQ can then not become pending without an
       entry. */
    ret = WbIrqCtrl_disable_irq(irqnum);

    key = irq_lock();
    handlers[irqnum] = NULL;
    irq_unlock(key);
    return ret;
}

/******************************************************************************
    [docimport WbIrqCtrl_ISR]
*//**
    @brief Primary interrupt service routine. Connect it with IRQ_CONNECT().
    For each pending IRQ: calls the handler, then acknowledges the IRQ. A
    pending IRQ without an entry gets disabled. Each IRQ gets service one
    time for each call.
    @param[in] arg  Not used.
    @note The acknowledge clears the pending bit only if the IRQ input is
    low. A handler of a level source must thus clear the source before it
    returns.
******************************************************************************/
void
WbIrqCtrl_ISR(const void *arg)
{
    uint32_t irqnum;
    uint32_t serviced = 0;
    WbIrqCtrl_entry_t *entry;

    ARG_UNUSED(arg);

    if (fpga_reg == NULL)
    {
        return;
    }

    while (PERIPH_PEEK(IRQNUM_REG, &irqnum) == 0)
    {
        /* 0: no IRQ is pending. */
        if (irqnum == 0)
        {
            break;
        }

        if (irqnum > NUM_IRQS)
        {
            LOG_ERR("IRQNUM %u is more than CONFIG_WBIRQCTRL_NUM_IRQS.",
                irqnum);
            break;
        }

        /* The IRQ is pending again after its acknowledge: the source is
           still high. Stop here, so that the loop does not lock the CPU.
           The GIC starts the ISR again while the line stays high. */
        if ((serviced & IRQNUM_MASK(irqnum)) != 0)
        {
            break;
        }
        serviced |= IRQNUM_MASK(irqnum);

        entry = getRegisteredEntry(irqnum);
        if (entry == NULL)
        {
            /* No entry. The disable clears pending, also for a source
               that stays high. */
            LOG_WRN("IRQ %u has no handler. IRQ disabled.", irqnum);
            PERIPH_POKE_BIT(IRQMASK_REG, IRQNUM_MASK(irqnum), 0);
            continue;
        }

        entry->handler(entry->handler_ctx);

        /* IRQACK is not a maskselect register: write the IRQ bit only. */
        PERIPH_POKE(IRQACK_REG, IRQNUM_MASK(irqnum));
    }
}

/******************************************************************************
    [docimport WbIrqCtrl_init]
*//**
    @brief Initializes the controller. Disables and acknowledges all IRQs,
    and removes all entries. Call before IRQ_CONNECT() and irq_enable().
    @param[in] reg  fpga_reg_t object of the controller registers
    (initialized, size 0xc bytes or more).
    @return -EINVAL on error.
******************************************************************************/
int
WbIrqCtrl_init(fpga_reg_t *reg)
{
    int ret;

    if ((reg == NULL) || !reg->mapped || (reg->size < REG_SPACE_SIZE))
    {
        LOG_ERR("reg must be an initialized fpga_reg_t object of "
            "%u bytes or more.", (unsigned int)REG_SPACE_SIZE);
        return -EINVAL;
    }

    fpga_reg = reg;
    memset(handlers, 0x00, sizeof(handlers));

    /* A remoteproc restart of CPU1 does not reset the PL. Thus the
       controller can have IRQs enabled from the last program. The disable
       also clears all pending bits. */
    ret = PERIPH_POKE_BIT(IRQMASK_REG, ALL_IRQS_MASK, 0);
    if (ret == 0)
    {
        ret = PERIPH_POKE(IRQACK_REG, ALL_IRQS_MASK);
    }

    if (ret != 0)
    {
        fpga_reg = NULL;
    }

    return ret;
}
