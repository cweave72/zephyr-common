# SPDX-License-Identifier: Apache-2.0

# pluto_cpu1.h
zephyr_include_directories(.)

zephyr_library()
zephyr_library_sources(
  early_init.c
  gic_amp.c
  rsc_table.c
  uart_tx_shared.c
  vectors.S
)

# Linux remoteproc finds the resource table by the ELF section name.
zephyr_linker_sources(SECTIONS rsc_table.ld)
