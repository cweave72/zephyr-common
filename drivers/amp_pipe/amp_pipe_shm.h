/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
/*
 * AMP pipe: shared memory layout and ring functions.
 *
 * Linux (CPU0) and Zephyr (CPU1) on the Zynq-7000 compile this file.
 *
 * TWO COPIES OF THIS FILE EXIST. They must be identical.
 *   Master: zephyr-common, drivers/amp_pipe/amp_pipe_shm.h
 *   Copy:   meta-pluto-platform, recipes-kernel/amp-pipe/files/amp_pipe_shm.h
 * To change the file: change the master, run tests/amp_pipe, copy the master
 * to the Yocto layer, then run scripts/check-amp-pipe-abi.sh in
 * pluto-yocto-wks. Increment AMP_ABI_VERSION when the layout or the protocol
 * changes.
 *
 * Rules for this file:
 * - No pointers in shared memory. The two systems use different addresses.
 * - Each shared field has one writer.
 * - No operating system functions. The drivers supply the mapping, the locks,
 *   the doorbell interrupt, and the waits.
 */
#ifndef AMP_PIPE_SHM_H
#define AMP_PIPE_SHM_H

#if defined(__KERNEL__)
#include <linux/compiler.h>
#include <linux/stddef.h>
#include <linux/string.h>
#include <linux/types.h>
#include <asm/barrier.h>
#define AMP_MB()		virt_mb()
#define AMP_RMB()		virt_rmb()
#define AMP_WMB()		virt_wmb()
#define AMP_READ(x)		READ_ONCE(x)
#define AMP_WRITE(x, v)		WRITE_ONCE(x, v)
#elif defined(__ZEPHYR__)
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <zephyr/sys/barrier.h>
#define AMP_MB()		barrier_dmem_fence_full()
#define AMP_RMB()		barrier_dmem_fence_full()
#define AMP_WMB()		barrier_dmem_fence_full()
#define AMP_READ(x)		(*(const volatile uint32_t *)&(x))
#define AMP_WRITE(x, v)		(*(volatile uint32_t *)&(x) = (v))
#else
#error "amp_pipe_shm.h: compile this file for Linux or for Zephyr"
#endif

#define AMP_MAGIC		0x50504d41U	/* "AMPP" */
#define AMP_ABI_VERSION		1U
#define AMP_SHM_SIZE		0x100000U

/* System states (amp_side.state). */
#define AMP_STATE_DOWN		0U
#define AMP_STATE_READY		1U

/* Rings. L2Z: Linux to Zephyr. Z2L: Zephyr to Linux. */
#define AMP_RING_NET_L2Z	0
#define AMP_RING_NET_Z2L	1
#define AMP_RING_DATA_L2Z	2
#define AMP_RING_DATA_Z2L	3
#define AMP_RING_COUNT		4

/* Ring buffers: offset from the start of the shared memory, and size. */
#define AMP_NET_RING_SIZE	0x40000U
#define AMP_DATA_RING_SIZE	0x20000U
#define AMP_NET_L2Z_OFFSET	0x02000U
#define AMP_NET_Z2L_OFFSET	(AMP_NET_L2Z_OFFSET + AMP_NET_RING_SIZE)
#define AMP_DATA_L2Z_OFFSET	(AMP_NET_Z2L_OFFSET + AMP_NET_RING_SIZE)
#define AMP_DATA_Z2L_OFFSET	(AMP_DATA_L2Z_OFFSET + AMP_DATA_RING_SIZE)
#define AMP_RINGS_END		(AMP_DATA_Z2L_OFFSET + AMP_DATA_RING_SIZE)

/* Largest Ethernet frame: header, VLAN tag, 1500 bytes. No FCS. */
#define AMP_FRAME_MAX		1518U

/* Result: the other side wrote a value that is not valid. */
#define AMP_ERR_CORRUPT		(-1)

/* Each part is one 32-byte cache line of the Cortex-A9. */
struct amp_ring_ctrl {
	/* The producer writes this line. */
	uint32_t in;
	uint32_t want_space;
	uint32_t reserved0[6];
	/* The consumer writes this line. */
	uint32_t out;
	uint32_t reserved1[7];
};

struct amp_side {
	uint32_t state;
	uint32_t abi_version;
	uint32_t net;		/* 1: a network driver uses the network rings. */
	uint32_t reserved[5];
};

/* Start of the shared memory. Linux clears it before each start of CPU1. */
struct amp_ctrl {
	uint32_t magic;
	uint32_t reserved[7];
	struct amp_side linux_side;	/* Linux writes this part. */
	struct amp_side zephyr_side;	/* Zephyr writes this part. */
	uint32_t reserved1[8];
	struct amp_ring_ctrl ring[AMP_RING_COUNT];
};

_Static_assert(sizeof(struct amp_ring_ctrl) == 64, "amp_ring_ctrl size");
_Static_assert(offsetof(struct amp_ring_ctrl, out) == 32, "out offset");
_Static_assert(offsetof(struct amp_ctrl, linux_side) == 0x20, "linux_side offset");
_Static_assert(offsetof(struct amp_ctrl, zephyr_side) == 0x40, "zephyr_side offset");
_Static_assert(offsetof(struct amp_ctrl, ring) == 0x80, "ring offset");
_Static_assert(sizeof(struct amp_ctrl) == 0x180, "amp_ctrl size");
_Static_assert(sizeof(struct amp_ctrl) <= AMP_NET_L2Z_OFFSET, "control area");
_Static_assert(AMP_RINGS_END <= AMP_SHM_SIZE, "shared memory size");
_Static_assert((AMP_NET_RING_SIZE & (AMP_NET_RING_SIZE - 1)) == 0, "power of 2");
_Static_assert((AMP_DATA_RING_SIZE & (AMP_DATA_RING_SIZE - 1)) == 0, "power of 2");

/*
 * One end of a ring, in the private memory of one system.
 *
 * pos is the index that this end writes: "in" for the producer, "out" for the
 * consumer. This end never reads its own index from the shared memory. Thus
 * the other system cannot change it.
 *
 * The indexes count bytes and overflow at 2^32. The driver lets only one
 * context at a time use a ring end.
 */
struct amp_ring {
	struct amp_ring_ctrl *ctrl;
	uint8_t *data;
	uint32_t size;
	uint32_t pos;
	bool want;
};

/* Attaches to a ring that amp_ctrl_reset() cleared. size: a power of 2. */
static inline void amp_ring_init(struct amp_ring *r, struct amp_ring_ctrl *ctrl,
				 void *data, uint32_t size)
{
	r->ctrl = ctrl;
	r->data = (uint8_t *)data;
	r->size = size;
	r->pos = 0;
	r->want = false;
}

/* Attaches to ring AMP_RING_*. base: local address of the shared memory. */
static inline void amp_ring_attach(struct amp_ring *r, void *base, int ring)
{
	static const uint32_t offset[AMP_RING_COUNT] = {
		AMP_NET_L2Z_OFFSET, AMP_NET_Z2L_OFFSET,
		AMP_DATA_L2Z_OFFSET, AMP_DATA_Z2L_OFFSET,
	};
	struct amp_ctrl *ctrl = (struct amp_ctrl *)base;

	amp_ring_init(r, &ctrl->ring[ring], (uint8_t *)base + offset[ring],
		      ring <= AMP_RING_NET_Z2L ? AMP_NET_RING_SIZE :
						 AMP_DATA_RING_SIZE);
}

/* Linux only, while CPU1 does not run. The magic number is the last write. */
static inline void amp_ctrl_reset(void *base)
{
	struct amp_ctrl *ctrl = (struct amp_ctrl *)base;

	AMP_WRITE(ctrl->magic, 0);
	AMP_WMB();
	memset(ctrl, 0, sizeof(*ctrl));
	AMP_WRITE(ctrl->linux_side.abi_version, AMP_ABI_VERSION);
	AMP_WRITE(ctrl->linux_side.state, AMP_STATE_READY);
	AMP_WMB();
	AMP_WRITE(ctrl->magic, AMP_MAGIC);
	AMP_WMB();
}

/*
 * Writes the state of one side. The version goes first, so that a reader of
 * the state always finds the version.
 */
static inline void amp_side_set(struct amp_side *side, uint32_t state)
{
	AMP_WRITE(side->abi_version, AMP_ABI_VERSION);
	AMP_WMB();
	AMP_WRITE(side->state, state);
	AMP_MB();
}

/* True if the side is ready and uses the same ABI version. */
static inline bool amp_side_ready(struct amp_ctrl *ctrl, struct amp_side *side)
{
	if (AMP_READ(ctrl->magic) != AMP_MAGIC ||
	    AMP_READ(side->state) != AMP_STATE_READY) {
		return false;
	}
	AMP_RMB();
	return AMP_READ(side->abi_version) == AMP_ABI_VERSION;
}

/* ---- Buffer access ---- */

/*
 * Gives the address of the byte at pos + off. *contig is the number of bytes
 * from there to the end of the buffer.
 */
static inline uint8_t *amp_ring_ptr(const struct amp_ring *r, uint32_t off,
				    uint32_t *contig)
{
	uint32_t i = (r->pos + off) & (r->size - 1);

	*contig = r->size - i;
	return r->data + i;
}

/* Copies into the free space. The consumer does not see the data yet. */
static inline void amp_ring_copy_in(struct amp_ring *r, uint32_t off,
				    const void *src, uint32_t len)
{
	uint32_t contig;
	uint8_t *p = amp_ring_ptr(r, off, &contig);
	uint32_t n = len < contig ? len : contig;

	memcpy(p, src, n);
	memcpy(r->data, (const uint8_t *)src + n, len - n);
}

/* Copies from the used space. The data stays in the ring. */
static inline void amp_ring_copy_out(const struct amp_ring *r, uint32_t off,
				     void *dst, uint32_t len)
{
	uint32_t contig;
	const uint8_t *p = amp_ring_ptr(r, off, &contig);
	uint32_t n = len < contig ? len : contig;

	memcpy(dst, p, n);
	memcpy((uint8_t *)dst + n, r->data, len - n);
}

/* ---- Producer ---- */

/* Number of free bytes, or AMP_ERR_CORRUPT. */
static inline int32_t amp_ring_space(const struct amp_ring *r)
{
	uint32_t used = r->pos - AMP_READ(r->ctrl->out);

	if (used > r->size) {
		return AMP_ERR_CORRUPT;
	}
	/* Read "out" before the new data overwrites the free space. */
	AMP_MB();
	return (int32_t)(r->size - used);
}

/*
 * Gives len bytes to the consumer. True: ring the doorbell.
 *
 * The consumer can sleep only after it empties the ring. It writes "out",
 * then reads "in" again. This function writes "in", then reads "out". The two
 * full barriers make sure that one side or the other sees the change.
 */
static inline bool amp_ring_commit(struct amp_ring *r, uint32_t len)
{
	uint32_t old = r->pos;

	if (len == 0) {
		return false;
	}
	if (r->want) {
		r->want = false;
		AMP_WRITE(r->ctrl->want_space, 0);
	}
	r->pos = old + len;
	AMP_WMB();
	AMP_WRITE(r->ctrl->in, r->pos);
	AMP_MB();
	return AMP_READ(r->ctrl->out) == old;
}

/*
 * Tells the consumer that the producer waits for space. Call this function
 * before each wait. It gives the free space after the request. If the space
 * is sufficient, do not wait. The next commit removes the request.
 */
static inline int32_t amp_ring_want_space(struct amp_ring *r)
{
	r->want = true;
	AMP_WRITE(r->ctrl->want_space, 1);
	AMP_MB();
	return amp_ring_space(r);
}

/*
 * Writes a maximum of len bytes. Gives the number of bytes written (0: full)
 * or AMP_ERR_CORRUPT. *kick is true: ring the doorbell.
 */
static inline int32_t amp_ring_write(struct amp_ring *r, const void *src,
				     uint32_t len, bool *kick)
{
	int32_t space = amp_ring_space(r);

	*kick = false;
	if (space < 0) {
		return space;
	}
	if (len > (uint32_t)space) {
		len = (uint32_t)space;
	}
	amp_ring_copy_in(r, 0, src, len);
	*kick = amp_ring_commit(r, len);
	return (int32_t)len;
}

/* ---- Consumer ---- */

/* Number of bytes to read, or AMP_ERR_CORRUPT. */
static inline int32_t amp_ring_used(const struct amp_ring *r)
{
	uint32_t used = AMP_READ(r->ctrl->in) - r->pos;

	if (used > r->size) {
		return AMP_ERR_CORRUPT;
	}
	/* Read "in" before the data. */
	AMP_RMB();
	return (int32_t)used;
}

/*
 * Gives len bytes of space back to the producer. True: ring the doorbell.
 * Before the consumer sleeps, it must call amp_ring_used() again.
 */
static inline bool amp_ring_release(struct amp_ring *r, uint32_t len)
{
	if (len == 0) {
		return false;
	}
	r->pos += len;
	/* Complete the data reads before the producer gets the space. */
	AMP_MB();
	AMP_WRITE(r->ctrl->out, r->pos);
	AMP_MB();
	return AMP_READ(r->ctrl->want_space) != 0;
}

/*
 * Reads a maximum of len bytes. Gives the number of bytes read (0: empty) or
 * AMP_ERR_CORRUPT. *kick is true: ring the doorbell.
 */
static inline int32_t amp_ring_read(struct amp_ring *r, void *dst, uint32_t len,
				    bool *kick)
{
	int32_t used = amp_ring_used(r);

	*kick = false;
	if (used < 0) {
		return used;
	}
	if (len > (uint32_t)used) {
		len = (uint32_t)used;
	}
	amp_ring_copy_out(r, 0, dst, len);
	*kick = amp_ring_release(r, len);
	return (int32_t)len;
}

/*
 * ---- Records (network rings) ----
 *
 * A record is a 32-bit length, the data, and padding to a multiple of 4.
 *
 * Producer: examine amp_ring_space() for AMP_REC_SIZE(len), write the length
 * with amp_rec_start(), copy the data to offset AMP_REC_HDR with
 * amp_ring_copy_in(), then call amp_ring_commit(r, AMP_REC_SIZE(len)).
 *
 * Consumer: get the length with amp_rec_len(), copy the data from offset
 * AMP_REC_HDR with amp_ring_copy_out(), then call
 * amp_ring_release(r, AMP_REC_SIZE(len)).
 */
#define AMP_REC_HDR		4U
#define AMP_REC_SIZE(len)	(AMP_REC_HDR + (((uint32_t)(len) + 3U) & ~3U))

static inline void amp_rec_start(struct amp_ring *r, uint32_t len)
{
	amp_ring_copy_in(r, 0, &len, sizeof(len));
}

/*
 * Data length of the next record, 0 if the ring is empty, or AMP_ERR_CORRUPT.
 * max: the largest length that the caller accepts.
 */
static inline int32_t amp_rec_len(const struct amp_ring *r, uint32_t max)
{
	int32_t used = amp_ring_used(r);
	uint32_t len;

	if (used <= 0) {
		return used;
	}
	if (used < (int32_t)AMP_REC_HDR) {
		return AMP_ERR_CORRUPT;
	}
	amp_ring_copy_out(r, 0, &len, sizeof(len));
	if (len == 0 || len > max || AMP_REC_SIZE(len) > (uint32_t)used) {
		return AMP_ERR_CORRUPT;
	}
	return (int32_t)len;
}

#endif /* AMP_PIPE_SHM_H */
