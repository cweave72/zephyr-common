/*******************************************************************************
 *  @file: AxiDmaSg_rx.h
 *   
 *  @brief: Header for RX-side AXI DMA (S2MM).
*******************************************************************************/
#ifndef AXIDMASG_RX_H
#define AXIDMASG_RX_H

#include <stdint.h>

/** @brief RX callback. Runs in the RX handler thread for each received buffer.
    @param[in] ctx  Context pointer from AxiDmaSg_rx_init().
    @param[in] data  Received data. Valid only until the callback returns.
    @param[in] len  Number of received bytes.
    @param[in] user  Five app words of the descriptor. Valid only until the
    callback returns.
*/
typedef void
AxiDmaSg_rx_cb(void *ctx, uint8_t *data, uint32_t len, uint32_t *user);


/******************************************************************************
    [docexport AxiDmaSg_rx_resetRecover]
*//**
    @brief Recovers from a core reset.
******************************************************************************/
void
AxiDmaSg_rx_resetRecover(void);

/******************************************************************************
    [docexport AxiDmaSg_rx_init]
*//**
    @brief Initializes RX DMA.
    @param[in] cb  Callback for each received buffer.
    @param[in] ctx  Context pointer for the callback.
    @note Call this function one time, after AxiDmaSg_init(). After this call,
    do not call AxiDmaSg_reset(): only the RX handler thread can reset the
    core.
******************************************************************************/
void
AxiDmaSg_rx_init(AxiDmaSg_rx_cb *cb, void *ctx);

/******************************************************************************
    [docexport AxiDmaSg_rx_deinit]
*//**
    @brief Disables RX DMA. Waits until the RX handler thread stops.
    @note Call this function one time, after AxiDmaSg_rx_init(). Do not call
    it from the callback: the thread cannot wait for itself.
******************************************************************************/
void
AxiDmaSg_rx_deinit(void);

/******************************************************************************
    [docexport AxiDmaSg_rx_isr]
*//**
    @brief Interrupt service handler for the RX dma.
******************************************************************************/
void
AxiDmaSg_rx_isr(void *ctx);
#endif
