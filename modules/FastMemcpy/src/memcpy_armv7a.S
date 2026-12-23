/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * void *memcpy(void *dst, const void *src, size_t n), ARMv7-A, no NEON.
 *
 * The linker uses this function instead of the memcpy() of the C library.
 *
 * - All word accesses are aligned. The function thus also operates on device
 *   memory and before the MMU starts.
 * - If src and dst have a different alignment, the function reads aligned
 *   words and shifts the bytes into position.
 * - NEON is not used. Zephyr would have to save the NEON registers at each
 *   thread switch.
 * - The copy goes from low to high addresses. Each block is read before it is
 *   written. An overlap with dst below src is thus correct, as with the byte
 *   loop of the C library.
 */

#include <zephyr/toolchain.h>
#include <zephyr/linker/sections.h>

/* Kconfig has the same condition. This stops a build that goes around it. */
#if !defined(CONFIG_ARMV7_A) || defined(CONFIG_BIG_ENDIAN)
#error "memcpy_armv7a.S is only for little-endian ARMv7-A"
#endif

/* Distance of the preload in bytes: 4 cache lines. */
#define PLD_DIST 128

	.syntax unified
	.arch armv7-a
	.arm

dst	.req r0
src	.req r1
cnt	.req r2

/*
 * Copy with src at (4n + \off). lr contains the last aligned source word.
 * src is at the next aligned word. dst is aligned. On exit, src is at the next
 * byte to copy.
 */
.macro COPY_SHIFTED off
	.set	shr, 8 * \off
	.set	shl, 32 - 8 * \off

	subs	cnt, cnt, #32
	blo	2f
1:	pld	[src, #PLD_DIST]
	mov	r3, lr, lsr #shr
	ldmia	src!, {r4-r10, lr}
	orr	r3, r3, r4, lsl #shl
	mov	r4, r4, lsr #shr
	orr	r4, r4, r5, lsl #shl
	mov	r5, r5, lsr #shr
	orr	r5, r5, r6, lsl #shl
	mov	r6, r6, lsr #shr
	orr	r6, r6, r7, lsl #shl
	mov	r7, r7, lsr #shr
	orr	r7, r7, r8, lsl #shl
	mov	r8, r8, lsr #shr
	orr	r8, r8, r9, lsl #shl
	mov	r9, r9, lsr #shr
	orr	r9, r9, r10, lsl #shl
	mov	r10, r10, lsr #shr
	orr	r10, r10, lr, lsl #shl
	stmia	dst!, {r3-r10}
	subs	cnt, cnt, #32
	bhs	1b
2:	adds	cnt, cnt, #28		/* cnt = remaining - 4 */
	bmi	4f
3:	mov	r3, lr, lsr #shr
	ldr	lr, [src], #4
	orr	r3, r3, lr, lsl #shl
	str	r3, [dst], #4
	subs	cnt, cnt, #4
	bhs	3b
4:	add	cnt, cnt, #4
	sub	src, src, #(4 - \off)
	b	.Lbytes
.endm

GTEXT(memcpy)
SECTION_FUNC(TEXT, memcpy)
	push	{r0, r4-r10, lr}

	cmp	cnt, #16
	blo	.Lbytes

	/* Align dst to a word: copy 0 to 3 bytes. */
	ands	r3, dst, #3
	beq	.Ldst_aligned
	rsb	r3, r3, #4
	sub	cnt, cnt, r3
.Lalign:
	ldrb	r4, [src], #1
	strb	r4, [dst], #1
	subs	r3, r3, #1
	bne	.Lalign

.Ldst_aligned:
	/* cnt is 13 or more. */
	ands	r3, src, #3
	bne	.Lshifted

	subs	cnt, cnt, #32
	blo	.Lwords
.Lblock:
	pld	[src, #PLD_DIST]
	ldmia	src!, {r3-r10}
	stmia	dst!, {r3-r10}
	subs	cnt, cnt, #32
	bhs	.Lblock
.Lwords:
	adds	cnt, cnt, #28		/* cnt = remaining - 4 */
	bmi	.Lwords_done
.Lword:
	ldr	r3, [src], #4
	str	r3, [dst], #4
	subs	cnt, cnt, #4
	bhs	.Lword
.Lwords_done:
	add	cnt, cnt, #4

.Lbytes:
	subs	cnt, cnt, #1
	blo	.Lend
.Lbyte:
	ldrb	r3, [src], #1
	strb	r3, [dst], #1
	subs	cnt, cnt, #1
	bhs	.Lbyte
.Lend:
	pop	{r0, r4-r10, pc}

.Lshifted:
	bic	src, src, #3
	ldr	lr, [src], #4
	cmp	r3, #2
	beq	.Loff2
	bhi	.Loff3
	COPY_SHIFTED 1
.Loff2:
	COPY_SHIFTED 2
.Loff3:
	COPY_SHIFTED 3
