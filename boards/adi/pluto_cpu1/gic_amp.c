/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Interrupt controller layer for Zephyr on Zynq CPU1 (GICv1, PL390).
 *
 * Linux on CPU0 owns the GIC distributor. The upstream driver
 * (drivers/interrupt_controller/intc_gic.c) configures all shared
 * interrupts and disables the distributor during the configuration. This
 * stops the Linux interrupts. This file replaces the upstream driver
 * (CONFIG_ARM_CUSTOM_INTERRUPT_CONTROLLER) and obeys these rules:
 *
 * - Write the CPU interface registers (GICC_*). They are banked per CPU.
 * - Write the SGI and PPI fields of the distributor (IDs 0-31). They are
 *   banked per CPU.
 * - For a shared interrupt (SPI, ID 32 and higher), write only the fields of
 *   that interrupt. Do this only when Zephyr connects or enables it.
 * - Never write GICD_CTLR. Linux enables the distributor.
 * - Write GICD_SGIR only to signal Linux (pluto_cpu1_sgi_to_linux()). One
 *   write is one complete request, so it cannot disturb a Linux request.
 *
 * Linux and Zephyr must not use the same SPI. Each SPI is in the Linux device
 * tree or in the Zephyr device tree, not in both.
 *
 * The register access follows intc_gic.c.
 */

#include <zephyr/kernel.h>
#include <zephyr/devicetree.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/sys/barrier.h>
#include <zephyr/dt-bindings/interrupt-controller/arm-gic.h>
#include <cmsis_core.h>
#include "pluto_cpu1.h"

/* The GIC node is disabled. Only the addresses come from it. */
#define GIC_NODE	DT_NODELABEL(gic)
#define GICD_BASE	DT_REG_ADDR_BY_IDX(GIC_NODE, 0)
#define GICC_BASE	DT_REG_ADDR_BY_IDX(GIC_NODE, 1)

#define GICD_ISENABLER(n)	(GICD_BASE + 0x100 + 4 * (n))
#define GICD_ICENABLER(n)	(GICD_BASE + 0x180 + 4 * (n))
#define GICD_ICPENDR(n)		(GICD_BASE + 0x280 + 4 * (n))
#define GICD_IPRIORITYR(irq)	(GICD_BASE + 0x400 + (irq))
#define GICD_ITARGETSR(irq)	(GICD_BASE + 0x800 + (irq))
#define GICD_ICFGR(n)		(GICD_BASE + 0xc00 + 4 * (n))
#define GICD_SGIR		(GICD_BASE + 0xf00)

#define GICC_CTLR	(GICC_BASE + 0x00)
#define GICC_PMR	(GICC_BASE + 0x04)
#define GICC_IAR	(GICC_BASE + 0x0c)
#define GICC_EOIR	(GICC_BASE + 0x10)

#define GIC_SPI_BASE		32
#define GIC_SGI_PPI_PRIO	0xa0
#define GIC_PMR_ALL		0xf0
#define GICD_ICFGR_EDGE		0x2
#define GICD_SGIR_CPU0		BIT(16)

/* CPU interface number of this CPU (MPIDR Aff0). */
static inline uint8_t cpu_target_mask(void)
{
	return BIT(__get_MPIDR() & 0x3);
}

void z_soc_irq_init(void)
{
	/*
	 * Banked registers only: disable all PPIs, enable all SGIs, set the
	 * SGI and PPI priority.
	 */
	sys_write32(0xffff0000, GICD_ICENABLER(0));
	sys_write32(0x0000ffff, GICD_ISENABLER(0));

	for (unsigned int i = 0; i < GIC_SPI_BASE; i += 4) {
		sys_write32(GIC_SGI_PPI_PRIO * 0x01010101U, GICD_IPRIORITYR(i));
	}

	/* Enable the CPU interface of this CPU. */
	sys_write32(GIC_PMR_ALL, GICC_PMR);
	sys_write32(sys_read32(GICC_CTLR) | BIT(0), GICC_CTLR);
}

void z_soc_irq_enable(unsigned int irq)
{
	__ASSERT(irq < CONFIG_NUM_IRQS, "IRQ %u out of range", irq);

	if (irq >= GIC_SPI_BASE) {
		/* Send this SPI to this CPU only. */
		sys_write8(cpu_target_mask(), GICD_ITARGETSR(irq));
	}

	sys_write32(BIT(irq % 32), GICD_ISENABLER(irq / 32));
}

void z_soc_irq_disable(unsigned int irq)
{
	sys_write32(BIT(irq % 32), GICD_ICENABLER(irq / 32));
}

int z_soc_irq_is_enabled(unsigned int irq)
{
	return (sys_read32(GICD_ISENABLER(irq / 32)) & BIT(irq % 32)) != 0;
}

void z_soc_irq_priority_set(unsigned int irq, unsigned int prio, uint32_t flags)
{
	__ASSERT(irq < CONFIG_NUM_IRQS, "IRQ %u out of range", irq);

	sys_write8(prio & 0xff, GICD_IPRIORITYR(irq));

	/* The SGI configuration is fixed. Set the trigger of PPIs and SPIs. */
	if (irq >= 16) {
		unsigned int shift = (irq % 16) * 2;
		uint32_t val;
		unsigned int key = irq_lock();

		/*
		 * Read-modify-write. The word also holds the fields of 15
		 * other interrupts. Linux writes this word only when a Linux
		 * driver requests an interrupt.
		 */
		val = sys_read32(GICD_ICFGR(irq / 16));
		val &= ~(0x3U << shift);
		if (flags & IRQ_TYPE_EDGE) {
			val |= GICD_ICFGR_EDGE << shift;
		}
		sys_write32(val, GICD_ICFGR(irq / 16));

		irq_unlock(key);
	}
}

unsigned int z_soc_irq_get_active(void)
{
	/*
	 * Keep the full GICC_IAR value. z_soc_irq_eoi() writes it back. A
	 * value of CONFIG_NUM_IRQS or more (spurious ID 1023) skips the ISR.
	 */
	return sys_read32(GICC_IAR);
}

void z_soc_irq_eoi(unsigned int irq)
{
	barrier_dsync_fence_full();
	sys_write32(irq, GICC_EOIR);
}

void pluto_cpu1_sgi_to_linux(unsigned int sgi)
{
	__ASSERT(sgi >= 8 && sgi < 16, "SGI %u is not for Zephyr", sgi);

	/* Linux must see the data in memory before the interrupt. */
	barrier_dsync_fence_full();
	sys_write32(GICD_SGIR_CPU0 | sgi, GICD_SGIR);
}
