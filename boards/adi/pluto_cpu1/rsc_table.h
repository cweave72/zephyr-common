/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Remoteproc resource table format. The layout must agree with the Linux
 * definitions in include/linux/remoteproc.h (version 1).
 */

#ifndef PLUTO_CPU1_RSC_TABLE_H_
#define PLUTO_CPU1_RSC_TABLE_H_

#include <stdint.h>
#include <zephyr/toolchain.h>

#define RSC_TABLE_VERSION	1
#define RSC_TRACE		2

struct rsc_table_hdr {
	uint32_t ver;
	uint32_t num;
	uint32_t reserved[2];
} __packed;

/* RSC_TRACE entry: Linux shows the buffer in debugfs. */
struct fw_rsc_trace {
	uint32_t type;
	uint32_t da;
	uint32_t len;
	uint32_t reserved;
	uint8_t name[32];
} __packed;

#endif /* PLUTO_CPU1_RSC_TABLE_H_ */
