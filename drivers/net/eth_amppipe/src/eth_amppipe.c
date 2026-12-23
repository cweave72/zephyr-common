/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Ethernet driver for the AMP pipe. Each frame is one record in a network
 * ring (drivers/amp_pipe/amp_pipe_shm.h). The other end is the Linux
 * interface amp0.
 */

#define DT_DRV_COMPAT cweave72_amp_pipe_eth

#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/ethernet.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_pkt.h>
#include "amp_pipe_net.h"

LOG_MODULE_REGISTER(eth_amppipe, CONFIG_ETH_AMPPIPE_LOG_LEVEL);

BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(DT_DRV_COMPAT) == 1);
BUILD_ASSERT(CONFIG_ETH_AMPPIPE_INIT_PRIORITY > CONFIG_AMP_PIPE_INIT_PRIORITY);

struct eth_amppipe_data {
	struct net_if *iface;
	uint8_t mac_addr[NET_ETH_ADDR_LEN];
	struct amp_ring rx;
	struct amp_ring tx;
	struct k_mutex tx_lock;
	struct k_sem rx_bell;
	struct k_sem tx_bell;
	struct k_thread rx_thread;

	K_KERNEL_STACK_MEMBER(rx_stack, CONFIG_ETH_AMPPIPE_RX_STACK_SIZE);
};

/* Interrupt context. */
static void doorbell(void *arg)
{
	struct eth_amppipe_data *data = arg;

	k_sem_give(&data->rx_bell);
	k_sem_give(&data->tx_bell);
}

/* Waits until the ring has space for one record. */
static int wait_for_space(struct eth_amppipe_data *data, uint32_t need)
{
	k_timepoint_t end =
		sys_timepoint_calc(K_MSEC(CONFIG_ETH_AMPPIPE_TX_TIMEOUT_MS));
	int32_t space = amp_ring_space(&data->tx);

	while (space >= 0 && space < (int32_t)need) {
		space = amp_ring_want_space(&data->tx);
		if (space < 0 || space >= (int32_t)need) {
			break;
		}
		if (k_sem_take(&data->tx_bell, sys_timepoint_timeout(end)) != 0) {
			return -ENOBUFS;
		}
		space = amp_ring_space(&data->tx);
	}
	return space < 0 ? -EIO : 0;
}

static int eth_amppipe_send(const struct device *dev, struct net_pkt *pkt)
{
	struct eth_amppipe_data *data = dev->data;
	size_t len = net_pkt_get_len(pkt);
	uint32_t off = AMP_REC_HDR;
	int ret;

	if (len == 0 || len > AMP_FRAME_MAX) {
		return -EMSGSIZE;
	}

	k_mutex_lock(&data->tx_lock, K_FOREVER);
	ret = wait_for_space(data, AMP_REC_SIZE(len));
	if (ret == 0) {
		amp_rec_start(&data->tx, len);
		for (struct net_buf *buf = pkt->buffer; buf; buf = buf->frags) {
			amp_ring_copy_in(&data->tx, off, buf->data, buf->len);
			off += buf->len;
		}
		if (amp_ring_commit(&data->tx, AMP_REC_SIZE(len))) {
			amp_pipe_net_kick();
		}
	}
	k_mutex_unlock(&data->tx_lock);

	if (ret != 0) {
		LOG_WRN("frame of %zu bytes dropped: %d", len, ret);
	}
	return ret;
}

/* Copies one record into a packet. The record can wrap in the ring. */
static int copy_record(struct eth_amppipe_data *data, struct net_pkt *pkt,
		       uint32_t len)
{
	uint32_t contig;
	const uint8_t *src = amp_ring_ptr(&data->rx, AMP_REC_HDR, &contig);
	uint32_t first = MIN(len, contig);

	if (net_pkt_write(pkt, src, first) != 0) {
		return -ENOBUFS;
	}
	if (first < len && net_pkt_write(pkt, data->rx.data, len - first) != 0) {
		return -ENOBUFS;
	}
	return 0;
}

static void rx_thread(void *p1, void *p2, void *p3)
{
	struct eth_amppipe_data *data = p1;

	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	for (;;) {
		int32_t len = amp_rec_len(&data->rx, AMP_FRAME_MAX);
		struct net_pkt *pkt;

		if (len == 0) {
			k_sem_take(&data->rx_bell, K_FOREVER);
			continue;
		}
		if (len < 0) {
			LOG_ERR("receive ring: record not valid. Restart CPU1.");
			net_eth_carrier_off(data->iface);
			amp_pipe_net_enable(false);
			return;
		}

		/* While this waits, the frames stay in the ring. */
		pkt = net_pkt_rx_alloc_with_buffer(data->iface, len, AF_UNSPEC,
						   0, K_MSEC(100));
		if (pkt != NULL && copy_record(data, pkt, len) != 0) {
			net_pkt_unref(pkt);
			pkt = NULL;
		}
		if (amp_ring_release(&data->rx, AMP_REC_SIZE(len))) {
			amp_pipe_net_kick();
		}

		if (pkt == NULL) {
			LOG_WRN("frame of %d bytes dropped: no buffer", len);
		} else if (net_recv_data(data->iface, pkt) < 0) {
			/* The interface is not up. */
			net_pkt_unref(pkt);
		}
	}
}

static int eth_amppipe_start(const struct device *dev)
{
	ARG_UNUSED(dev);

	amp_pipe_net_enable(true);
	return 0;
}

static int eth_amppipe_stop(const struct device *dev)
{
	ARG_UNUSED(dev);

	amp_pipe_net_enable(false);
	return 0;
}

static enum ethernet_hw_caps eth_amppipe_caps(const struct device *dev)
{
	ARG_UNUSED(dev);

	return ETHERNET_LINK_1000BASE_T;
}

static void eth_amppipe_iface_init(struct net_if *iface)
{
	struct eth_amppipe_data *data = net_if_get_device(iface)->data;

	data->iface = iface;
	net_if_set_link_addr(iface, data->mac_addr, sizeof(data->mac_addr),
			     NET_LINK_ETHERNET);
	ethernet_init(iface);

	k_thread_create(&data->rx_thread, data->rx_stack,
			K_KERNEL_STACK_SIZEOF(data->rx_stack), rx_thread, data,
			NULL, NULL,
			K_PRIO_PREEMPT(CONFIG_ETH_AMPPIPE_RX_PRIORITY), 0,
			K_NO_WAIT);
	k_thread_name_set(&data->rx_thread, "eth_amppipe_rx");
}

static int eth_amppipe_init(const struct device *dev)
{
	struct eth_amppipe_data *data = dev->data;
	int ret;

	k_mutex_init(&data->tx_lock);
	k_sem_init(&data->rx_bell, 0, 1);
	k_sem_init(&data->tx_bell, 0, 1);

	ret = amp_pipe_net_attach(&data->rx, &data->tx, doorbell, data);
	if (ret != 0) {
		LOG_ERR("no link to Linux: %d", ret);
	}
	return ret;
}

static const struct ethernet_api eth_amppipe_api = {
	.iface_api.init = eth_amppipe_iface_init,
	.start = eth_amppipe_start,
	.stop = eth_amppipe_stop,
	.get_capabilities = eth_amppipe_caps,
	.send = eth_amppipe_send,
};

static struct eth_amppipe_data eth_data = {
	.mac_addr = DT_INST_PROP(0, local_mac_address),
};

ETH_NET_DEVICE_DT_INST_DEFINE(0, eth_amppipe_init, NULL, &eth_data, NULL,
			      CONFIG_ETH_AMPPIPE_INIT_PRIORITY,
			      &eth_amppipe_api, NET_ETH_MTU);
