/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * AMP pipe: Zephyr side of the shared memory rings (amp_pipe_shm.h).
 *
 * Linux clears the rings and writes the magic number before it starts CPU1.
 * The driver examines this at init. If Linux has no amp_pipe module, the
 * memory has no valid magic number, and the driver does not use it.
 */

#define DT_DRV_COMPAT cweave72_amp_pipe

#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/dt-bindings/interrupt-controller/arm-gic.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <pluto_cpu1.h>
#include "amp_pipe.h"
#include "amp_pipe_net.h"
#include "amp_pipe_shm.h"

LOG_MODULE_REGISTER(amp_pipe, CONFIG_AMP_PIPE_LOG_LEVEL);

#define DOORBELL_SGI DT_INST_PROP(0, doorbell_sgi)

BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(DT_DRV_COMPAT) == 1);
BUILD_ASSERT(DT_INST_REG_SIZE(0) == AMP_SHM_SIZE);

struct amp_pipe_config {
	DEVICE_MMIO_ROM;
};

struct amp_pipe_data {
	DEVICE_MMIO_RAM;
	struct amp_ctrl *ctrl;
	/* Network driver. It gets a call at each doorbell interrupt. */
	amp_pipe_net_bell_t net_bell;
	void *net_arg;
	bool ready;
	struct amp_ring rx;
	struct amp_ring tx;
	struct k_mutex rx_lock;
	struct k_mutex tx_lock;
	/* The doorbell interrupt gives both semaphores. */
	struct k_sem rx_bell;
	struct k_sem tx_bell;
};

static struct amp_pipe_data pipe_data;

static void kick(void)
{
	pluto_cpu1_sgi_to_linux(DOORBELL_SGI);
}

static void doorbell_isr(const void *arg)
{
	ARG_UNUSED(arg);

	k_sem_give(&pipe_data.rx_bell);
	k_sem_give(&pipe_data.tx_bell);
	if (pipe_data.net_bell != NULL) {
		pipe_data.net_bell(pipe_data.net_arg);
	}
}

static int ring_error(const char *name)
{
	LOG_ERR("%s ring: index not valid. Restart CPU1.", name);
	pipe_data.ready = false;
	return -EIO;
}

ssize_t amp_pipe_read(void *buf, size_t len, k_timeout_t timeout)
{
	struct amp_pipe_data *p = &pipe_data;
	k_timepoint_t end = sys_timepoint_calc(timeout);
	bool ring_bell;
	ssize_t n;

	if (len == 0) {
		return 0;
	}
	if (!p->ready) {
		return -ENODEV;
	}
	if (k_mutex_lock(&p->rx_lock, timeout) != 0) {
		return -EAGAIN;
	}

	for (;;) {
		n = amp_ring_read(&p->rx, buf, MIN(len, INT32_MAX), &ring_bell);
		if (n != 0) {
			break;
		}
		if (k_sem_take(&p->rx_bell, sys_timepoint_timeout(end)) != 0) {
			n = -EAGAIN;
			break;
		}
	}

	if (n == AMP_ERR_CORRUPT) {
		n = ring_error("receive");
	} else if (n > 0 && ring_bell) {
		kick();
	}
	k_mutex_unlock(&p->rx_lock);
	return n;
}

ssize_t amp_pipe_write(const void *buf, size_t len, k_timeout_t timeout)
{
	struct amp_pipe_data *p = &pipe_data;
	k_timepoint_t end = sys_timepoint_calc(timeout);
	const uint8_t *src = buf;
	size_t done = 0;
	int err = 0;

	if (!p->ready) {
		return -ENODEV;
	}
	if (k_mutex_lock(&p->tx_lock, timeout) != 0) {
		return -EAGAIN;
	}

	while (done < len) {
		bool ring_bell;
		int32_t n = amp_ring_write(&p->tx, src + done,
					   MIN(len - done, INT32_MAX), &ring_bell);

		if (n < 0) {
			err = ring_error("transmit");
			break;
		}
		if (ring_bell) {
			kick();
		}
		done += n;
		if (n != 0) {
			continue;
		}
		/* An index error here also gives an error in the next write. */
		if (amp_ring_want_space(&p->tx) != 0) {
			continue;
		}
		if (k_sem_take(&p->tx_bell, sys_timepoint_timeout(end)) != 0) {
			err = -EAGAIN;
			break;
		}
	}

	k_mutex_unlock(&p->tx_lock);
	return done > 0 ? (ssize_t)done : err;
}

int amp_pipe_net_attach(struct amp_ring *rx, struct amp_ring *tx,
			amp_pipe_net_bell_t bell, void *arg)
{
	struct amp_pipe_data *p = &pipe_data;
	unsigned int key;

	if (!p->ready) {
		return -ENODEV;
	}
	amp_ring_attach(rx, p->ctrl, AMP_RING_NET_L2Z);
	amp_ring_attach(tx, p->ctrl, AMP_RING_NET_Z2L);

	key = irq_lock();
	p->net_arg = arg;
	p->net_bell = bell;
	irq_unlock(key);
	return 0;
}

void amp_pipe_net_enable(bool enable)
{
	AMP_WRITE(pipe_data.ctrl->zephyr_side.net, enable ? 1 : 0);
	kick();
}

void amp_pipe_net_kick(void)
{
	kick();
}

static int amp_pipe_init(const struct device *dev)
{
	struct amp_pipe_data *p = dev->data;
	struct amp_ctrl *ctrl;

	k_mutex_init(&p->rx_lock);
	k_mutex_init(&p->tx_lock);
	k_sem_init(&p->rx_bell, 0, 1);
	k_sem_init(&p->tx_bell, 0, 1);

	/* Cacheable and Shareable, the same as the Linux mapping. */
	DEVICE_MMIO_MAP(dev, K_MEM_CACHE_WB);
	ctrl = (struct amp_ctrl *)DEVICE_MMIO_GET(dev);

	if (!amp_side_ready(ctrl, &ctrl->linux_side)) {
		LOG_ERR("no link: magic 0x%08x, Linux ABI version %u, Zephyr %u",
			AMP_READ(ctrl->magic),
			AMP_READ(ctrl->linux_side.abi_version), AMP_ABI_VERSION);
		return -ENODEV;
	}

	p->ctrl = ctrl;
	amp_ring_attach(&p->rx, ctrl, AMP_RING_DATA_L2Z);
	amp_ring_attach(&p->tx, ctrl, AMP_RING_DATA_Z2L);
	p->ready = true;

	IRQ_CONNECT(DOORBELL_SGI, IRQ_DEFAULT_PRIORITY, doorbell_isr, NULL, 0);
	irq_enable(DOORBELL_SGI);

	amp_side_set(&ctrl->zephyr_side, AMP_STATE_READY);
	kick();
	LOG_INF("link ready");
	return 0;
}

static const struct amp_pipe_config pipe_config = {
	DEVICE_MMIO_ROM_INIT(DT_DRV_INST(0)),
};

DEVICE_DT_INST_DEFINE(0, amp_pipe_init, NULL, &pipe_data, &pipe_config,
		      POST_KERNEL, CONFIG_AMP_PIPE_INIT_PRIORITY, NULL);
