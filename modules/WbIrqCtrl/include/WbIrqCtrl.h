/*******************************************************************************
 *  @file: WbIrqCtrl.h
 *
 *  @brief: Header for the FPGA Wishbone IRQ controller (WbIrqCtrl HDL module).
 *
 *  The controller merges the PL interrupts (IRQ 1 to
 *  CONFIG_WBIRQCTRL_NUM_IRQS) into one interrupt line to the PS. The
 *  application connects WbIrqCtrl_ISR() to the GIC interrupt of that line.
 *  WbIrqCtrl_ISR() calls the registered handler of each pending IRQ.
*******************************************************************************/
#ifndef WBIRQCTRL_H
#define WBIRQCTRL_H

#include <stdint.h>
#include <stdbool.h>
#include "fpga_reg.h"

/******************************************************************************
    WbIrqCtrl_handler_t
*//**
    @brief Handler prototype. WbIrqCtrl_ISR() calls the handler in interrupt
    context.
    @param[in] ctx  handler_ctx of the entry.
******************************************************************************/
typedef void
WbIrqCtrl_handler_t(void *ctx);

/** @brief Handler entry. The entry must stay valid while it is registered.
*/
typedef struct WbIrqCtrl_entry_t
{
    WbIrqCtrl_handler_t *handler;   /**< Handler. Must not be NULL. */
    void *handler_ctx;              /**< Argument for the handler. */

} WbIrqCtrl_entry_t;

/******************************************************************************
    [docexport WbIrqCtrl_enable_irq]
*//**
    @brief Enables an IRQ. If the IRQ input is high, the enable sets the IRQ
    pending.
    @param[in] irqnum  IRQ number (1 to CONFIG_WBIRQCTRL_NUM_IRQS).
    @return -EINVAL on error.
******************************************************************************/
int
WbIrqCtrl_enable_irq(uint32_t irqnum);

/******************************************************************************
    [docexport WbIrqCtrl_disable_irq]
*//**
    @brief Disables an IRQ. The disable also clears the pending bit of the
    IRQ.
    @param[in] irqnum  IRQ number (1 to CONFIG_WBIRQCTRL_NUM_IRQS).
    @return -EINVAL on error.
******************************************************************************/
int
WbIrqCtrl_disable_irq(uint32_t irqnum);

/******************************************************************************
    [docexport WbIrqCtrl_is_enabled]
*//**
    @brief Reads the enable state of an IRQ.
    @param[in] irqnum  IRQ number (1 to CONFIG_WBIRQCTRL_NUM_IRQS).
    @return true if the IRQ is enabled. false if not, or on error.
******************************************************************************/
bool
WbIrqCtrl_is_enabled(uint32_t irqnum);

/******************************************************************************
    [docexport WbIrqCtrl_register_handler]
*//**
    @brief Registers a handler for an IRQ. Replaces a registered entry. Does
    not enable the IRQ: call WbIrqCtrl_enable_irq() after this function.
    @param[in] entry  Pointer to an initialized WbIrqCtrl_entry_t object.
    @param[in] irqnum  IRQ number (1 to CONFIG_WBIRQCTRL_NUM_IRQS).
    @return -EINVAL on error.
******************************************************************************/
int
WbIrqCtrl_register_handler(WbIrqCtrl_entry_t *entry, uint32_t irqnum);

/******************************************************************************
    [docexport WbIrqCtrl_unregister_handler]
*//**
    @brief Disables an IRQ and removes its entry.
    @param[in] irqnum  IRQ number (1 to CONFIG_WBIRQCTRL_NUM_IRQS).
    @return -EINVAL on error.
******************************************************************************/
int
WbIrqCtrl_unregister_handler(uint32_t irqnum);

/******************************************************************************
    [docexport WbIrqCtrl_ISR]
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
WbIrqCtrl_ISR(const void *arg);

/******************************************************************************
    [docexport WbIrqCtrl_init]
*//**
    @brief Initializes the controller. Disables and acknowledges all IRQs,
    and removes all entries. Call before IRQ_CONNECT() and irq_enable().
    @param[in] reg  fpga_reg_t object of the controller registers
    (initialized, size 0xc bytes or more).
    @return -EINVAL on error.
******************************************************************************/
int
WbIrqCtrl_init(fpga_reg_t *reg);
#endif
