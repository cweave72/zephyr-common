/* SPDX-License-Identifier: Apache-2.0 */
/*
 * AMP pipe: data channel between Zephyr (CPU1) and Linux (CPU0).
 *
 * The channel is a byte stream in each direction. It keeps no message
 * boundaries. The Linux side is the device /dev/amp_pipe0.
 *
 * Threads can call these functions. Interrupt handlers cannot.
 */
#ifndef AMP_PIPE_H
#define AMP_PIPE_H

#include <stddef.h>
#include <sys/types.h>
#include <zephyr/kernel.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Read the bytes that are available. Wait only if there are none.
 *
 * @param buf Destination.
 * @param len Size of the destination.
 * @param timeout Maximum time to wait for the first byte.
 * @return Number of bytes (1 or more), -EAGAIN after the timeout, -ENODEV if
 *         the link is not up, or -EIO after a ring error.
 */
ssize_t amp_pipe_read(void *buf, size_t len, k_timeout_t timeout);

/**
 * @brief Write bytes. Wait until the ring has all of them.
 *
 * @param buf Source.
 * @param len Number of bytes.
 * @param timeout Maximum time for the full operation.
 * @return Number of bytes. This can be less than len after the timeout.
 *         -EAGAIN if the timeout occurs before the first byte, -ENODEV if the
 *         link is not up, or -EIO after a ring error.
 */
ssize_t amp_pipe_write(const void *buf, size_t len, k_timeout_t timeout);

#ifdef __cplusplus
}
#endif

#endif /* AMP_PIPE_H */
