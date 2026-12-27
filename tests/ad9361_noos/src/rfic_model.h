/*******************************************************************************
 *  @file: rfic_model.h
 *
 *  @brief: Model of the RFIC registers. It replaces the functions of
 *  ad9361_periph that the module uses. Each calibration completes immediately,
 *  and each PLL locks. The state register follows ENSM_CONFIG_1 and
 *  the pins.
*******************************************************************************/
#ifndef RFIC_MODEL_H
#define RFIC_MODEL_H

#include <stdint.h>
#include <stdbool.h>
#include <zephyr/kernel.h>

#define MODEL_NUM_REGS  0x400
#define MODEL_MAX_LOG   16

/** @brief One register access. */
typedef struct model_access_t
{
    bool write;
    uint16_t addr;
    uint8_t data;
} model_access_t;

/** @brief State of the model. */
typedef struct rfic_model_t
{
    uint8_t regs[MODEL_NUM_REGS];
    model_access_t log[MODEL_MAX_LOG];  /**< The first accesses. */
    uint32_t num_accesses;
    uint32_t fail_at;       /**< Access number that fails (1 = first).
                                 0 = no failure. */
    bool chip_run;
    uint32_t num_resets;    /**< Number of changes from run to reset. */
    bool no_lock;           /**< The BBPLL does not lock. */
    bool no_rx_lock;        /**< The RX LO PLL does not lock. */
    bool no_tx_lock;        /**< The TX LO PLL does not lock. */
    uint8_t quad_bits[2];   /**< Result bits of the TX calibration. */
    bool ext_ctrl;          /**< The HDL controls the pins. */
    uint32_t num_pin_errors;    /**< TXNRX changes during a TDD burst. */
    bool no_mmcm_lock;      /**< The MMCM does not lock. */
    bool mmcm_run;
    bool rx_on;
    bool tx_on;
    uint8_t held_gain[2];   /**< RX gains that the chip holds while RX is off. */
    bool gain_is_held;
    uint8_t over_range[2];  /**< Latched overload flags of RX1 and RX2. */
    bool use_gate;          /**< The next access waits for model_gate. */
    bool pins_fail;         /**< The read of the CtrlOut pins fails. */
    uint8_t cals;           /**< Calibrations that the driver started. */
} rfic_model_t;

/** @brief Result of ad9361_periph_init(). model_init() does not change it. */
extern int model_periph_ret;

extern struct k_sem model_gate;
extern struct k_sem model_waits;     /**< An access waits. */
extern rfic_model_t model;

/** @brief Sets the model to its start state. */
void
model_init(void);

/** @brief Calls ad9361_if_init() one time. The first call also tests the
    functions before the initialization. */
void
model_init_if(void);
#endif
