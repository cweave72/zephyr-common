/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Early start code for Zephyr on Zynq CPU1.
 */

#include <zephyr/kernel.h>
#include <cmsis_core.h>

/* vectors.S. The table is in the executable text region. */
extern char pluto_cpu1_vectors[];

/*
 * This function replaces the weak relocate_vector_table() in
 * arch/arm/core/cortex_a_r/reboot.c. reset.S calls it after it sets the
 * stacks and before z_prep_c() enables the MMU and the caches.
 *
 * The upstream function copies the vector table to address 0 when the image
 * is not at address 0. Address 0 is Linux memory. This function sets VBAR to
 * the board vector table in the image instead (vectors.S).
 *
 * Linux starts CPU1 through a reset (zynq_cpun_start()). After a reset, the
 * contents of the Cortex-A9 L1 caches and the branch target cache are not
 * defined. Invalidate them before the MMU enables the caches. Linux does the
 * same operation (v7_invalidate_l1) for its secondary CPUs.
 *
 * The Zephyr MMU setup maps RAM as Shareable. With ACTLR.SMP = 0, the
 * Cortex-A9 sends exclusive accesses (LDREX/STREX) to Shareable memory to
 * the external monitor, and STREX always fails. Atomic operations then do
 * not stop. Set ACTLR.SMP before the caches are enabled. CPU1 then takes part
 * in the SCU coherency with CPU0. Linux enabled the SCU. Do not set ACTLR.FW:
 * it broadcasts the cache and TLB maintenance operations to CPU0.
 */
void relocate_vector_table(void)
{
	L1C_InvalidateICacheAll();
	L1C_InvalidateBTAC();
	L1C_InvalidateDCacheAll();

	__set_ACTLR(__get_ACTLR() | ACTLR_SMP_Msk);
	__ISB();

	/*
	 * Use VBAR, not the high vectors at 0xffff0000. Enable the branch
	 * prediction. It is off after a reset, and Zephyr does not enable it.
	 */
	__set_SCTLR((__get_SCTLR() & ~SCTLR_V_Msk) | SCTLR_Z_Msk);
	__set_VBAR((uint32_t)pluto_cpu1_vectors);

	__DSB();
	__ISB();
}
