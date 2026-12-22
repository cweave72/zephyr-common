/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Transmit-only access to a Zynq PS UART that Linux owns.
 *
 * Linux configures the UART (baud rate, frame format, interrupt) and reads
 * the RX path. This driver does not reset or configure the UART. It waits
 * for space in the TX FIFO and writes one character. Characters from Linux
 * and from Zephyr can interleave. The driver writes a prefix at the start of
 * each line so that the Zephyr lines can be identified.
 */

#define DT_DRV_COMPAT adi_pluto_uart_tx

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/sys/sys_io.h>

/* Cadence UART registers. */
#define UART_SR		0x2c
#define UART_FIFO	0x30
#define UART_SR_TXFULL	BIT(4)

struct uart_tx_shared_config {
	DEVICE_MMIO_ROM;
	const char *prefix;
};

struct uart_tx_shared_data {
	DEVICE_MMIO_RAM;
	struct k_spinlock lock;
	bool line_start;
};

static void tx_char(mm_reg_t base, unsigned char c)
{
	while (sys_read32(base + UART_SR) & UART_SR_TXFULL) {
	}
	sys_write32(c, base + UART_FIFO);
}

static void uart_tx_shared_poll_out(const struct device *dev, unsigned char c)
{
	const struct uart_tx_shared_config *cfg = dev->config;
	struct uart_tx_shared_data *data = dev->data;
	mm_reg_t base = DEVICE_MMIO_GET(dev);
	k_spinlock_key_t key = k_spin_lock(&data->lock);

	if (data->line_start && c != '\r' && c != '\n') {
		for (const char *p = cfg->prefix; *p != '\0'; p++) {
			tx_char(base, *p);
		}
		data->line_start = false;
	}

	tx_char(base, c);

	if (c == '\n') {
		data->line_start = true;
	}

	k_spin_unlock(&data->lock, key);
}

/* Linux owns the RX path. */
static int uart_tx_shared_poll_in(const struct device *dev, unsigned char *c)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(c);

	return -1;
}

static const struct uart_driver_api uart_tx_shared_api = {
	.poll_in = uart_tx_shared_poll_in,
	.poll_out = uart_tx_shared_poll_out,
};

static int uart_tx_shared_init(const struct device *dev)
{
	struct uart_tx_shared_data *data = dev->data;

	/* Map the registers. Do not write them. */
	DEVICE_MMIO_MAP(dev, K_MEM_CACHE_NONE);
	data->line_start = true;

	return 0;
}

#define UART_TX_SHARED_INIT(n)                                                 \
	static const struct uart_tx_shared_config uart_tx_shared_cfg_##n = {   \
		DEVICE_MMIO_ROM_INIT(DT_DRV_INST(n)),                          \
		.prefix = DT_INST_PROP(n, line_prefix),                        \
	};                                                                     \
	static struct uart_tx_shared_data uart_tx_shared_data_##n;             \
	DEVICE_DT_INST_DEFINE(n, uart_tx_shared_init, NULL,                    \
			      &uart_tx_shared_data_##n,                        \
			      &uart_tx_shared_cfg_##n, PRE_KERNEL_1,           \
			      CONFIG_SERIAL_INIT_PRIORITY,                     \
			      &uart_tx_shared_api);

DT_INST_FOREACH_STATUS_OKAY(UART_TX_SHARED_INIT)
