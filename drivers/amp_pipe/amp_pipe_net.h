/* SPDX-License-Identifier: Apache-2.0 */
/*
 * AMP pipe: interface for the network driver (drivers/net/eth_amppipe).
 * Applications use amp_pipe.h or the network stack.
 */
#ifndef AMP_PIPE_NET_H
#define AMP_PIPE_NET_H

#include <stdbool.h>
#include "amp_pipe_shm.h"

/** @brief Function that the doorbell interrupt handler calls. */
typedef void (*amp_pipe_net_bell_t)(void *arg);

/**
 * @brief Get the network rings and connect the doorbell.
 *
 * @return 0, or -ENODEV if the link to Linux is not up.
 */
int amp_pipe_net_attach(struct amp_ring *rx, struct amp_ring *tx,
			amp_pipe_net_bell_t bell, void *arg);

/** @brief Tell Linux to set the carrier of amp0 on or off. */
void amp_pipe_net_enable(bool enable);

/** @brief Ring the doorbell of Linux. */
void amp_pipe_net_kick(void);

#endif /* AMP_PIPE_NET_H */
