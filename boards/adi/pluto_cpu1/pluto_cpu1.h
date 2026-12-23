/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Board functions for Zephyr on Zynq CPU1.
 */

#ifndef PLUTO_CPU1_H_
#define PLUTO_CPU1_H_

/**
 * @brief Send a software generated interrupt (SGI) to Linux on CPU0.
 *
 * @param sgi Interrupt number, 8 to 15. Linux uses 0 to 7.
 */
void pluto_cpu1_sgi_to_linux(unsigned int sgi);

#endif /* PLUTO_CPU1_H_ */
