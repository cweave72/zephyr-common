/*******************************************************************************
 *  @file: rfic_model.h
 *
 *  @brief: Model of the RFIC registers. It replaces the ad9361_periph
 *  functions regRead, regWrite, and setChipRun. Each calibration completes
 *  immediately, and each PLL locks. The state register follows ENSM_CONFIG_1.
*******************************************************************************/
#ifndef RFIC_MODEL_H
#define RFIC_MODEL_H

#include <stdint.h>
#include <stdbool.h>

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
    bool no_mmcm_lock;      /**< The MMCM does not lock. */
    bool mmcm_run;
    bool rx_on;
    bool tx_on;
    uint8_t held_gain;      /**< RX gain that the chip holds while RX is off. */
    bool gain_is_held;
    uint8_t cals;           /**< Calibrations that the driver started. */
} rfic_model_t;

extern rfic_model_t model;

/** @brief Sets the model to its start state. */
void
model_init(void);
#endif
