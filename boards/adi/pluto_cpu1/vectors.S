/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Exception vector table for Zephyr on Zynq CPU1.
 *
 * The upstream table (arch/arm/core/cortex_a_r/vector_table.S) is at the
 * start of the image. For an image in RAM, the Zephyr MMU setup maps that
 * page as data (never execute). Only the text region is executable. An
 * exception then causes a prefetch abort at the vector, again and again.
 *
 * This table is in the text region. It has the same entries as the upstream
 * table. early_init.c writes its address to VBAR.
 */

#include <zephyr/toolchain.h>
#include <zephyr/linker/sections.h>

_ASM_FILE_PROLOGUE

GTEXT(pluto_cpu1_vectors)

SECTION_FUNC(TEXT, pluto_cpu1_vectors)
	.balign 32
	ldr pc, =z_arm_reset             /* reset             0x00 */
	ldr pc, =z_arm_undef_instruction /* undef instruction 0x04 */
	ldr pc, =z_arm_svc               /* svc               0x08 */
	ldr pc, =z_arm_prefetch_abort    /* prefetch abort    0x0c */
	ldr pc, =z_arm_data_abort        /* data abort        0x10 */
	nop                              /*                   0x14 */
#ifdef CONFIG_GEN_SW_ISR_TABLE
	ldr pc, =_isr_wrapper            /* IRQ               0x18 */
#else
	ldr pc, =z_irq_spurious
#endif
#ifndef CONFIG_USE_SWITCH
	ldr pc, =z_arm_nmi               /* FIQ               0x1c */
#else
	ldr pc, =z_irq_spurious
#endif
	.ltorg
