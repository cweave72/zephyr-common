/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Remoteproc resource table for Zephyr on Zynq CPU1.
 *
 * Linux remoteproc reads the ELF section ".resource_table" (rsc_table.ld).
 * Without CONFIG_PLUTO_CPU1_TRACE_CONSOLE, the table has no entries. With the
 * option, it has one trace entry for the RAM console buffer. Linux then shows
 * the console output in /sys/kernel/debug/remoteproc/remoteproc0/trace0.
 */

#include <stddef.h>
#include <zephyr/devicetree.h>
#include "rsc_table.h"

#if defined(CONFIG_PLUTO_CPU1_TRACE_CONSOLE)
#define RSC_NUM	1
#else
#define RSC_NUM	0
#endif

struct pluto_rsc_table {
	struct rsc_table_hdr hdr;
#if RSC_NUM > 0
	uint32_t offset[RSC_NUM];
#endif
#if defined(CONFIG_PLUTO_CPU1_TRACE_CONSOLE)
	struct fw_rsc_trace trace;
#endif
} __packed;

__used __attribute__((section(".resource_table"), aligned(8)))
static struct pluto_rsc_table pluto_rsc_table = {
	.hdr = {
		.ver = RSC_TABLE_VERSION,
		.num = RSC_NUM,
	},
#if defined(CONFIG_PLUTO_CPU1_TRACE_CONSOLE)
	.offset = { offsetof(struct pluto_rsc_table, trace) },
	.trace = {
		.type = RSC_TRACE,
		.da = DT_REG_ADDR(DT_CHOSEN(zephyr_ram_console)),
		.len = CONFIG_RAM_CONSOLE_BUFFER_SIZE,
		.name = "zephyr_console",
	},
#endif
};
