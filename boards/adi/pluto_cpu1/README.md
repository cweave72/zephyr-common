# pluto_cpu1 Board Manual

Zephyr board for CPU1 of the ADALM-PLUTO Zynq-7000. Zephyr v4.0.0.

## Contents

1. [Introduction](#1-introduction)
2. [System overview](#2-system-overview)
3. [Hardware and clocks](#3-hardware-and-clocks)
4. [Memory](#4-memory)
5. [How CPU1 starts](#5-how-cpu1-starts)
6. [Changes to the upstream Zynq support](#6-changes-to-the-upstream-zynq-support)
7. [Interrupts](#7-interrupts)
8. [Console](#8-console)
9. [Resource table](#9-resource-table)
10. [Procedures](#10-procedures)
11. [Test results](#11-test-results)
12. [Troubleshooting](#12-troubleshooting)
13. [Limitations and future work](#13-limitations-and-future-work)
14. [Maintenance](#14-maintenance)
15. [Reference](#15-reference)

## 1. Introduction

The Zynq-7000 on the ADALM-PLUTO has two Cortex-A9 cores. In this project,
Linux runs on CPU0 and Zephyr runs on CPU1. This configuration is
asymmetric multiprocessing (AMP): each core runs a different operating
system, and the two systems share the memory and the peripherals of the
chip.

The `pluto_cpu1` board lets a Zephyr application run on CPU1 while Linux
continues on CPU0. Linux controls CPU1. Linux loads the Zephyr ELF file,
starts CPU1, and stops it again. No bootloader change is necessary, and you
can replace the Zephyr program while Linux runs.

This manual tells how the board operates, why the board is different from
the upstream Zynq-7000 support, and how to build, start, and examine a
Zephyr application. Read chapters 2 to 6 before you change the board.

The test application is `applications/pluto_hello`.

## 2. System overview

### 2.1 Who controls CPU1

Linux starts with both cores, as on a standard Pluto. The kernel module
`zynq_remoteproc` (layer `meta-pluto-platform`) connects CPU1 to the Linux
remoteproc framework. When you write `start` to
`/sys/class/remoteproc/remoteproc0/state`, Linux does these steps:

1. It reads the ELF file from `/lib/firmware`.
2. It copies the ELF segments into a reserved memory area.
3. It takes CPU1 away from the Linux scheduler.
4. It resets CPU1 and starts it at the ELF entry point.

When you write `stop`, Linux resets CPU1 and uses it again as a Linux CPU.

This design keeps Linux in control of the system. Linux decides when Zephyr
runs, and Linux can load a new Zephyr program without a reboot. That is
necessary for the personality concept of the project, where one package
supplies a bitstream, a Linux overlay, and a Zephyr program.

### 2.2 Who owns the hardware

Both cores can access all of the hardware of the chip. Some hardware is
shared between the cores: the interrupt distributor (GIC), the snoop control
unit (SCU), the L2 cache controller (PL310), the system level control
registers (SLCR), and the global timer. Linux configures this hardware at
boot, before Zephyr starts.

The board obeys one main rule: **Linux owns all shared hardware. Zephyr uses
only the hardware that Linux gives to it, and only in a way that does not
change the Linux configuration.**

The upstream Zephyr support for the Zynq-7000 does not obey this rule. It
assumes that Zephyr is the only software on the chip. It configures the
interrupt distributor, the vector base, and the SLCR for its own use.
Chapter 6 describes each of these behaviors and the board change that
prevents it.

### 2.3 Why the board does not patch Zephyr

The workspace uses an unchanged Zephyr v4.0.0 in `deps/zephyr`. All AMP
changes are in this board directory. The board replaces upstream behavior
only through the interfaces that Zephyr supplies for this purpose: Kconfig
options, device tree status, weak functions, and the custom interrupt
controller interface.

This approach has two advantages. A Zephyr update does not have to carry a
patch set. And all AMP changes are in one place, so a reader can find them.
The disadvantage is a dependency on upstream implementation details.
Chapter 14 lists the upstream files that you must examine after a Zephyr
update.

## 3. Hardware and clocks

The board is for the ADALM-PLUTO Rev.B. The Zynq part is the
`XC7Z010-1CLG225C4334`. Analog Devices sells it as a single-core part.
CPU1 operates on the test board, but the part data does not guarantee CPU1.
Test CPU1 on each board before you use it.

| Clock or item      | Value                  |
| ------------------ | ---------------------- |
| CPU clock          | 666.67 MHz             |
| `CPU_3x2x` clock   | 333.33 MHz             |
| Global timer clock | 166.67 MHz             |
| DDR                | 512 MB at `0x00000000` |
| Console UART       | PS UART1, `0xE0001000` |

### 3.1 System timer

Zephyr uses the Cortex-A9 global timer as its system timer. The global
timer has one counter for both cores, and one comparator and one interrupt
for each core. Zephyr on CPU1 uses only the CPU1 comparator and interrupt
(ID 27). Linux uses the counter as its clock source but does not use the
comparators. Linux uses the private timer (TWD) of each core for its timer
interrupts. Thus Zephyr and Linux can use the global timer at the same time.

The counter clock is `CPU_3x2x` divided by the timer prescaler plus one.
Linux sets the prescaler to 1 at boot (kernel option
`ARM_GT_INITIAL_PRESCALER_VAL`). The global timer control register
`0xF8F00208` then reads `0x00000101`. The counter clock is
333.33 MHz / 2 = 166.67 MHz. The board sets
`CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC=166666665`.

Zephyr must not change the prescaler. The prescaler is common to both
cores. A change would change the Linux clock source rate, and the Linux time
would then be incorrect. The Zephyr timer driver does a read-modify-write of
the control register, so it keeps the prescaler and the timer enable bit.

The upstream Zybo board uses 325 MHz. That value is correct for a Zybo that
runs bare metal from u-boot, but not for the Pluto under Linux.

### 3.2 RFIC wiring

The radio chip (RFIC) of the ADALM-PLUTO is an AD9363. It connects to the PL,
not to the PS. Thus Zephyr accesses it through the `Wb_AD9361` peripheral of
the PL design.

The no-OS driver (`modules/ad9361_noos`) needs to know how the board connects
the RFIC. An incorrect value can stop the sample clock or exchange the data
ports. These values are properties of the board, so all applications need the
same values. The node `rfic` in `pluto_cpu1.dts` contains them:

```
rfic: ad9361 {
	compatible = "cweave72,ad9361-noos";
	reference-clock-frequency = <40000000>;
	adi,xo-disable-use-ext-refclk-enable;
	adi,full-port-enable;
	adi,swap-ports-enable;
	adi,pp-rx-swap-enable;
	adi,pp-tx-swap-enable;
	adi,rx-frame-pulse-mode-enable;
};
```

| Property                               | Value on this board                                    |
| -------------------------------------- | ------------------------------------------------------ |
| `reference-clock-frequency`            | 40 MHz nominal. See "Reference clock" below            |
| `adi,xo-disable-use-ext-refclk-enable` | The clock comes from an oscillator, not from a crystal |
| `adi,full-port-enable`                 | RX and TX each use one complete 12-bit port            |
| `adi,swap-ports-enable`                | The board exchanges port 0 and port 1                  |
| `adi,pp-rx-swap-enable`                | The driver exchanges I and Q of RX                     |
| `adi,pp-tx-swap-enable`                | The driver exchanges I and Q of TX                     |
| `adi,rx-frame-pulse-mode-enable`       | `RX_FRAME` is a pulse                                  |
| `adi,lvds-mode-enable` (not set)       | The data interface is CMOS                             |
| `adi,2rx-2tx-mode-enable` (not set)    | One RX channel and one TX channel                      |
| Interface delays (not set)             | 0. The PL sends `TxClk` with a shift of 90 degrees     |

The binding `common/dts/bindings/misc/cweave72,ad9361-noos.yaml` lists all
properties and their defaults.

**This is not the Linux device tree.** The names with the prefix `adi,` are the
same as in the ADI Linux driver, because the no-OS driver has the same
parameters. The values come only from `pluto_cpu1.dts`. A change of the Linux
device tree has no effect on Zephyr.

**Reference clock.** Each ADALM-PLUTO has a small frequency error. An error of
2.5 ppm moves a 2.4 GHz LO by 6 kHz. The node gives the nominal value because
the board file is the same for all units. The application gives the measured
value of its unit in `ref_clk_hz`. U-Boot contains this value in the variable
`ad936x_ext_refclk`. On Linux, this command shows it as a hexadecimal number:

```
hexdump -e '1/1 "%02x"' /proc/device-tree/clocks/clock@0/clock-frequency
```

### 3.3 How the driver gets the wiring

Zephyr does not read a device tree at runtime. The build changes the device
tree into C macros, and the compiler puts the values into the program. Thus
the Pluto contains no device tree for Zephyr, and an incorrect node causes a
build error, not a runtime error. The values go through these steps:

1. **Node.** `pluto_cpu1.dts` contains the node `rfic`. An application overlay
   can change it.
2. **Binding.** The build finds the binding with the `compatible` string. The
   binding gives the type and the default of each property.
3. **Macros.** The build writes one macro for each property to
   `build/zephyr/include/generated/zephyr/devicetree_generated.h`.
4. **Default parameters.** `modules/ad9361_noos/src/ad9361_noos.c` finds the
   node and puts its properties into the parameter structure of the driver:

   ```c
   #define RFIC_NODE       DT_COMPAT_GET_ANY_STATUS_OKAY(cweave72_ad9361_noos)
   #define RFIC_PROP(prop) DT_PROP(RFIC_NODE, prop)

   static const AD9361_InitParam default_params = {
       .reference_clk_rate = RFIC_PROP(reference_clock_frequency),
       .swap_ports_enable = RFIC_PROP(adi_swap_ports_enable),
       ...
   ```

   In a macro name, `-` and `,` become `_`, and all letters are lowercase. A
   boolean property gives 1 if the node contains it. If not, it gives 0.
5. **Start.** `ad9361_noos_start()` copies the default parameters. It adds the
   radio settings of the application and calls `ad9361_init()` of the driver.
   A `ref_clk_hz` that is not 0 replaces the reference clock of the node.

The ADI driver itself does not use the device tree. It gets only the
parameter structure.

Each type of setting has one location:

| Setting                                       | Location                                | Reason                                     |
| --------------------------------------------- | --------------------------------------- | ------------------------------------------ |
| Board wiring                                  | Node `rfic`                             | The same for all applications on the board |
| RFIC device                                   | Kconfig choice `AD9361_NOOS_DEVICE`     | The driver selects code at compile time    |
| LO, bandwidth, sample rate, gain, attenuation | `ad9361_noos_cfg_t` in the application  | Each application is different              |
| Measured reference clock                      | `ref_clk_hz` in the application         | Each unit is different                     |
| Chip tuning (AGC, calibration, RSSI)          | `modules/ad9361_noos/src/ad9361_noos.c` | The same for all boards                    |

### 3.4 Change the wiring

To change a value for one application, use an overlay in the application
(`boards/pluto_cpu1.overlay`). Do not change the board file:

```
&rfic {
	adi,rx-data-delay = <4>;
	/delete-property/ adi,pp-rx-swap-enable;
};
```

A boolean property has no value, so only `/delete-property/` can remove it.

To examine the result, read the node in `build/zephyr/zephyr.dts`.

These rules apply:

- The build stops if the node does not have `reference-clock-frequency`.
- The build stops if the node has a property that the binding does not have.
- `CONFIG_AD9361_NOOS` depends on an enabled node. Without the node, the build
  gives the warning `AD9361_NOOS was assigned the value 'y' but got the value
  'n'`, and the compiler then does not find `ad9361_noos.h`.
- The module uses one node. It supports one RFIC.

To use the driver on a different board, add a node with the same `compatible`
to the device tree of that board. The module does not change.

## 4. Memory

### 4.1 The carve-out

The Linux AMP device tree (`zynq-pluto-sdr-revb-amp.dts`) reserves the last
16 MB of DDR, `0x1F000000` to `0x1FFFFFFF`, with the `no-map` property.
Linux does not use this memory and does not map it. Zephyr uses only this
memory. The end of DDR was the choice because Linux expects its own memory
to start at address 0. A reserved area at the end does not move any Linux
address.

### 4.2 Layout

| Range                     | Size    | Device tree node | Use                                  |
| ------------------------- | ------- | ---------------- | ------------------------------------ |
| `0x1F000000`–`0x1FDFFFFF` | 14 MB   | `sram0`          | Zephyr image, data, heap, and stacks |
| `0x1FE00000`–`0x1FEFFFFF` | 1 MB    | `amp_pipe`       | AMP pipe between Linux and Zephyr    |
| `0x1FF00000`–`0x1FF03FFF` | 16 KB   | `ram_console`    | RAM console buffer (trace option)    |
| `0x1FF04000`–`0x1FFFFFFF` | 1008 KB | (none)           | Free, reserved for vrings and RPMsg  |

The reasons for this layout:

- **14 MB for Zephyr.** The hello application uses less than 200 KB. 14 MB
  gives space for network buffers and large applications and leaves 2 MB of
  the carve-out for shared memory.
- **The AMP pipe has its own area.** Linux maps the pipe as cacheable memory,
  but remoteproc maps its areas as non-cacheable memory. One area must not
  have two different mappings. Thus the Linux device tree gives this area to
  the `amp-pipe` module and not to remoteproc.
- **The RAM console has a fixed address.** Linux reads the trace buffer at
  the address in the resource table. A fixed device tree node keeps the
  buffer out of the Zephyr RAM, and Zephyr can map it non-cacheable (see
  chapter 8).
- **The last megabyte is free.** RPMsg needs vrings and message buffers.
  The last page (`0x1FFFF000`) is also the status block of the bare-metal
  test program `cpu1-hello`. Zephyr does not use this page.

Do not change these addresses without the same change in the Linux AMP
device tree.

### 4.3 Caches and coherency

The Zephyr MMU setup maps the image as normal memory: write-back cacheable
and Shareable. The board sets ACTLR.SMP on CPU1 (see 6.6). CPU1 then takes
part in the SCU coherency, and the L1 caches of CPU0 and CPU1 are coherent
for Shareable memory. Both cores share the PL310 L2 cache.

Linux writes the ELF into the carve-out through a non-cacheable mapping
before CPU1 starts. In the tests, five program changes in a row ran the new
program each time. Thus the L2 cache did not hold old data of the previous
program. Chapter 12 tells what to do if this changes.

## 5. How CPU1 starts

This chapter follows CPU1 from reset to the Zephyr `main()` function. Each
step tells what occurs and which board file is responsible.

1. **Linux loads the ELF.** The remoteproc core copies each `PT_LOAD`
   segment to its physical address in the carve-out. It sets the remaining
   memory of each segment (`.bss`) to zero.
2. **Linux releases CPU1.** `zynq_remoteproc` calls `remove_cpu(1)`. Linux
   moves its tasks and interrupts to CPU0.
3. **Linux resets CPU1.** `zynq_cpun_start()` writes a small trampoline at
   physical address 0. Then it resets CPU1 through the SLCR. After the
   reset, CPU1 runs the trampoline, and the trampoline jumps to the ELF
   entry point `__start`.
4. **CPU1 is in the reset state.** The MMU and the caches are off. The
   contents of the L1 caches are not defined. VBAR is 0.
5. **Zephyr sets the stacks.** `reset.S` sets the stack of each processor
   mode. The board disables the SoC reset hook, so `soc_reset_hook()` does
   not run (see 6.3).
6. **The board prepares the core.** `reset.S` calls
   `relocate_vector_table()`. The board replaces this function
   (`early_init.c`). The function is the first board code that runs with a
   stack and before the MMU starts. That makes it the correct place for all
   early core settings. The function:
   1. invalidates the L1 I-cache, the branch target cache, and the L1
      D-cache (see 6.4);
   2. sets ACTLR.SMP (see 6.6);
   3. clears SCTLR.V, so that the core uses VBAR and not the high vectors;
   4. sets SCTLR.Z, which enables the branch prediction (see 6.7);
   5. writes the address of the board vector table to VBAR (see 6.2 and
      6.5).
7. **Zephyr starts the interrupt layer and the MMU.** `z_prep_c()` calls
   `z_soc_irq_init()` (`gic_amp.c`, see chapter 7) and then
   `z_arm_mmu_init()`. The MMU and the caches are now on.
8. **The kernel starts.** The UART driver maps the UART registers. The
   kernel writes its boot banner and calls `main()`.

## 6. Changes to the upstream Zynq support

The upstream SoC support (`soc/xlnx/zynq7000`) and the Cortex-A
architecture code have seven behaviors that break Linux or CPU1 in AMP, or make
CPU1 slow. This
chapter describes each behavior, its effect, the board change, and why the
board uses this change.

### 6.1 The GIC driver configures the full distributor

**Upstream behavior.** At boot, `gic_dist_init()`
(`drivers/interrupt_controller/intc_gic.c`) disables the distributor
(`GICD_CTLR = 0`), sends all shared interrupts (SPIs) to the Zephyr CPU,
sets all SPIs to level trigger, and disables all SPIs.

**Effect.** All Linux interrupts stop: USB, SPI, DMA, and the UART. Linux
stops responding a short time after Zephyr starts.

**Board change.** The board sets the `gic` node to `status = "disabled"`.
Thus `CONFIG_GIC_V1` is off and the upstream driver does not compile. The
board selects `CONFIG_ARM_CUSTOM_INTERRUPT_CONTROLLER` and supplies its own
interrupt layer in `gic_amp.c`. Chapter 7 describes this layer.

**Why this change.** Zephyr has an option for a shared distributor,
`CONFIG_GIC_SAFE_CONFIG`. That option is only for GICv3, and the Zynq-7000
has a GICv1. The custom interrupt controller interface is the supported way
to replace the interrupt driver without a Zephyr patch. The upstream TI
AM6x support uses the same interface.

The board must also select `CONFIG_GIC`. The arch timer driver depends on
it. `CONFIG_GIC` alone does not add a source file, so the upstream driver
stays out of the build.

### 6.2 The vector table is copied to address 0

**Upstream behavior.** `relocate_vector_table()`
(`arch/arm/core/cortex_a_r/reboot.c`) copies the vector table to address 0
if the image is not at address 0. The Zybo runs Zephyr at address 0, so the
copy does nothing there.

**Effect.** Zephyr writes the Linux memory at address 0.

**Board change.** The board supplies its own `relocate_vector_table()`. It
does not copy anything. It writes the address of the board vector table to
VBAR, the vector base register of the Cortex-A9.

**Why this change.** The upstream function is weak, so the board can
replace it without a patch. VBAR lets the vectors stay in the Zephyr image,
so Zephyr needs no memory outside the carve-out.

### 6.3 The SoC reset hook writes VBAR and the SLCR

**Upstream behavior.** `soc_reset_hook()` (`soc/xlnx/zynq7000/xc7zxxx/soc.c`)
sets VBAR to 0, clears some SCTLR bits, and writes the SLCR unlock key. The
hook exists to clean up after u-boot on a bare-metal board.

**Effect.** All exceptions go to address 0, which is Linux memory. Zephyr
also writes the SLCR, which Linux owns.

**Board change.** The defconfig sets `CONFIG_SOC_RESET_HOOK=n`.

**Why this change.** CPU1 starts from a hardware reset, not from u-boot. The
SCTLR bits that the hook clears are already clear after reset. The only
useful setting of the hook, the vector base, is now in `early_init.c` with
the correct address.

### 6.4 The L1 caches are not invalidated

**Upstream behavior.** The Cortex-A startup code does not invalidate the
caches before `z_arm_mmu_init()` enables them. `arch_cache_init()` is empty.

**Effect.** The Cortex-A9 does not invalidate its L1 caches at reset. After
the SLCR reset, the caches can contain random lines that look valid. When
the MMU enables the caches, CPU1 can read these lines instead of the memory.
The failure is random and difficult to find.

**Board change.** `early_init.c` invalidates the L1 I-cache, the branch
target cache, and the L1 D-cache with the CMSIS functions
`L1C_InvalidateICacheAll()`, `L1C_InvalidateBTAC()`, and
`L1C_InvalidateDCacheAll()`.

**Why this change.** Linux does the same operation (`v7_invalidate_l1`) when
it starts a secondary Cortex-A9 core. On the Zybo, u-boot invalidates the
caches before Zephyr starts, so the upstream code did not need it.

### 6.5 The vector table page is not executable

**Upstream behavior.** For an image in RAM, the Zephyr MMU setup
(`arch/arm/core/mmu/arm_mmu.c`) maps the full image as read/write data that
cannot execute. Then it maps only the text region (`__text_region_start` to
`__text_region_end`) as executable. The upstream vector table is in the
first page of the image, before the text region. The Zybo does not see this
problem because its vectors are at address 0, and `soc.c` maps a separate
executable page at address 0.

**Effect.** The first exception after the MMU starts (the first context
switch, a `svc` instruction) jumps to the vector table. The instruction
fetch causes a prefetch abort. The prefetch abort vector is in the same
page, so CPU1 takes a prefetch abort again and again. There is no output.

**Board change.** `vectors.S` contains a second vector table in the text
region. It has the same entries as the upstream table. VBAR points to this
table. The upstream table stays in the image but is not used.

**Why this change.** The board cannot add MMU regions: the MMU region table
is in the upstream `soc.c`. A change of the linker script or of the MMU
attributes would be a Zephyr patch. A second table in `.text` needs no
upstream change, and the text region is executable by definition.

### 6.6 Atomic operations do not complete

**Upstream behavior.** The MMU setup maps RAM as Shareable. At reset, CPU1
has ACTLR.SMP = 0.

**Effect.** With ACTLR.SMP = 0, the Cortex-A9 does not take part in the SCU
coherency. It sends exclusive accesses (`LDREX`/`STREX`) to Shareable memory
to the external exclusive monitor. On the Zynq, the `STREX` then always
fails. Each atomic operation is a loop that tries the `STREX` again, so the
loop does not stop. In the test, CPU1 stopped in `atomic_inc()` in the log
code before the first character of output.

**Board change.** `early_init.c` sets ACTLR.SMP before the caches start.
The bit tells the core to use the SCU coherency. The exclusive accesses then
operate in the L1 cache.

**Why this change.** The memory attributes are in the upstream MMU code, so
a non-shareable mapping would need a patch. The Xilinx standalone BSP
(`boot.S`) also sets ACTLR.SMP for a program on CPU1. The SMP bit is a register of CPU1
only. It does not change the SCU, which Linux enabled. The setting also
makes the CPU1 L1 cache coherent with CPU0, which the AMP pipe needs (7.4).

The board does not set ACTLR.FW (bit 0), although the Xilinx BSP sets it.
With FW = 1, CPU1 sends its cache and TLB maintenance operations to CPU0 too. Zephyr would then invalidate
TLB entries and cache lines of Linux.

### 6.7 The branch prediction stays off

**Upstream behavior.** The Cortex-A startup code does not set SCTLR.Z. The
bit is 0 after a reset.

**Effect.** CPU1 runs without branch prediction. The program operates
correctly, but loops are slow. The AMP pipe moved 27.6 MB/s in each direction.
With the branch prediction, it moved 104 MB/s. Both values are from before the
fast `memcpy()` (15.2).

**Board change.** `early_init.c` sets SCTLR.Z after it invalidates the branch
target cache.

**Why this change.** On the Zybo, u-boot can enable the branch prediction
before Zephyr starts. CPU1 starts from a reset, so the board must do it.

### 6.8 Other hardware that the board does not touch

| Hardware                        | What the board does                                     | Why                                      |
| ------------------------------- | ------------------------------------------------------- | ---------------------------------------- |
| SLCR and MIO pin configuration  | Disables the `slcr` and `pinctrl0` nodes                | The FSBL and Linux own the pins          |
| SCU                             | No write                                                | Linux enables the SCU                    |
| PL310 L2 cache controller       | No write (Zephyr v4.0.0 has no PL310 code for this SoC) | Linux enables and maintains the L2 cache |
| PS GPIO controller              | The `psgpio` node stays disabled                        | Linux owns the GPIO controller           |
| Ethernet, UART0, other PS nodes | Stay disabled                                           | The Pluto does not use them for Zephyr   |
| UART1                           | Transmit only, without configuration (chapter 8)        | Linux owns the UART                      |

## 7. Interrupts

### 7.1 Banked and shared registers

The GIC has two parts. Each core has its own CPU interface (`GICC_*`
registers). The distributor (`GICD_*` registers) is common to both cores.
Some distributor registers are banked: each core sees its own copy. The
fields of interrupts 0 to 31 (the software interrupts SGI and the private
peripheral interrupts PPI) are banked. The fields of interrupts 32 to 95
(the shared peripheral interrupts SPI) are common.

`gic_amp.c` uses this structure. At start, it writes only banked registers:
it disables all PPIs of CPU1, enables the SGIs of CPU1, sets their
priorities, and enables the CPU1 interface. It never writes `GICD_CTLR`.
Linux enabled the distributor at boot.

### 7.2 Shared interrupts

An application can connect an SPI, for example an interrupt line from the
programmable logic (PL). `gic_amp.c` then writes only the fields of that
one interrupt:

1. `IRQ_CONNECT()` writes the priority byte and the 2 trigger bits of the
   interrupt.
2. `irq_enable()` writes the target byte of the interrupt (CPU1 only), then
   the enable bit.
3. `irq_disable()` writes the disable bit.

The project plans a PL interrupt controller that drives an `IRQ_F2P` line to
the PS. This is why the board supports SPIs now, although the hello
application uses no SPI.

| Interrupt                | ID    | Owner                               |
| ------------------------ | ----- | ----------------------------------- |
| SGI 0 to 7               | 0–7   | Linux                               |
| SGI 15                   | 15    | AMP pipe doorbell, each direction   |
| Global timer (PPI 11)    | 27    | Zephyr (CPU1 comparator)            |
| Private timer (TWD)      | 29    | Linux (CPU0)                        |
| PL to PS `IRQ_F2P[7:0]`  | 61–68 | Linux or Zephyr, one owner per line |
| PL to PS `IRQ_F2P[15:8]` | 84–91 | Linux or Zephyr, one owner per line |
| All other SPIs           | 32–95 | Linux                               |

**Ownership rule.** Each SPI is in the Linux device tree or in the Zephyr
device tree, never in both. If both systems connect the same SPI, the last
writer gets the interrupt, and the other system stops receiving it.

### 7.3 The trigger register race

One `GICD_ICFGRn` register holds the trigger bits of 16 interrupts. To
change the bits of one interrupt, Zephyr reads the register, changes 2
bits, and writes it back. Linux does the same when a Linux driver requests
an interrupt. If both systems do this at the same time, one change can be
lost.

The board accepts this risk. Linux writes the register only when a driver
requests an interrupt, usually at boot. Zephyr writes it only when an
application connects an interrupt, usually at start. To keep the risk low,
connect all Zephyr SPIs when the application starts.

### 7.4 Interrupts between Linux and Zephyr

A software generated interrupt (SGI) lets one core interrupt the other core.
A core writes the SGI number and the target core to `GICD_SGIR`. This register
is common to both cores, but one write is one complete request. Thus Zephyr
can write it without a risk for Linux.

`pluto_cpu1_sgi_to_linux()` (`pluto_cpu1.h`) sends an SGI to CPU0. Linux uses
SGI 0 to 7 for its own cores, so Zephyr must use only SGI 8 to 15. To receive
an SGI from Linux, use `IRQ_CONNECT()` and `irq_enable()`.

The AMP pipe uses SGI 15 in each direction. One number is sufficient, because
each core has its own copy of the SGI state. An SGI needs no PL design. That
is why the pipe does not use the PL interrupt controller: it must operate with
each bitstream.

## 8. Console

### 8.1 Why the console is shared

The Pluto has one usable serial port: PS UART1, which Linux uses for its
console (`ttyPS0`). A debug console for Zephyr is necessary, and the
console must show both systems in one place. Thus Zephyr writes to the same
UART.

The UART stays under Linux control. If Zephyr reset or configured the UART,
the Linux console would stop. If Zephyr used the UART interrupt, it would
take the interrupt away from Linux. So the board driver
(`uart_tx_shared.c`) does only one operation: it waits until the transmit
FIFO has space, then it writes one character.

The driver is a full Zephyr UART driver with the compatible
`adi,pluto-uart-tx`. Thus `printk`, the Zephyr console, and the UART log
backend use it without a change. The upstream Zynq UART driver was not
usable because its initialization resets and configures the UART.

### 8.2 How the output looks

Each Zephyr line starts with the prefix `[cpu1] ` (device tree property
`line-prefix`). The prefix lets you find the Zephyr lines between the Linux
lines.

The two systems write to the FIFO without a lock between them. A Zephyr
line can appear in the middle of a Linux line. In a test with 2000 Linux
lines during the Zephyr output, one Zephyr line was in the middle of one
Linux line, and no character was lost. If Linux writes a large quantity of
text while Zephyr writes, the FIFO can become full, and the Linux driver can
lose a character. For a debug console, this risk is acceptable.

Console input is not possible. Linux owns the receive path, so
`poll_in()` always returns -1, and the Zephyr shell cannot use this UART.

### 8.3 Trace console

When no serial cable is connected, use the trace console. Build with
`CONFIG_PLUTO_CPU1_TRACE_CONSOLE=y` and `CONFIG_UART_CONSOLE=n`. Zephyr then
writes its output into the RAM console buffer at `0x1FF00000`. The resource
table tells Linux the address of the buffer (chapter 9). Linux shows the
buffer in `/sys/kernel/debug/remoteproc/remoteproc0/trace0`.

The RAM console maps the buffer non-cacheable. Thus the text goes directly
to memory, and Linux reads the current text without a cache operation.

The trace console is not a log backend. The board sets
`CONFIG_LOG_MODE_MINIMAL` with the trace option. In minimal mode, the log
messages go through `printk` to the RAM console. Without this setting, the
log messages would have no output.

The buffer is a ring of 16 KB. When it is full, new text overwrites the
oldest text.

## 9. Resource table

Linux remoteproc looks for an ELF section with the name `.resource_table`.
The table tells Linux which resources the program needs: trace buffers,
memory, and virtio devices. Without a table, the `zynq_remoteproc` module
still starts the program, but an empty table is the standard form and
prepares for later entries.

| Build         | Entries                                                                   |
| ------------- | ------------------------------------------------------------------------- |
| Default       | None (`num = 0`)                                                          |
| Trace console | One `RSC_TRACE` entry: `da = 0x1FF00000`, `len = 16384`, `zephyr_console` |

The table is in `rsc_table.c`. The structures in `rsc_table.h` follow the
Linux definitions in `include/linux/remoteproc.h`, version 1. The table
format is a stable interface between Linux and the remote program.

The board does not use the Zephyr OpenAMP module for the table. OpenAMP and
libmetal are not in the workspace manifest, and the table is small. The
OpenAMP module becomes necessary for RPMsg (chapter 13).

`rsc_table.ld` keeps the section in the link. Without it, the linker would
remove the table, because no code uses it.

## 10. Procedures

### 10.1 Prepare Linux

The Pluto must run Linux with these items from `meta-pluto-platform`:

| Item              | Source                                                       |
| ----------------- | ------------------------------------------------------------ |
| AMP device tree   | `zynq-pluto-sdr-revb-amp.dtb`                                |
| Remoteproc module | `kernel-module-zynq-remoteproc`                              |
| Kernel options    | `CONFIG_REMOTEPROC`, `CONFIG_HOTPLUG_CPU`, `CONFIG_DEBUG_FS` |

Do these steps on the Pluto:

1. Make sure that the carve-out exists:
   `ls /sys/firmware/devicetree/base/reserved-memory/`. The list must
   contain `cpu1@1f000000`.
2. Make sure that the remote processor exists:
   `cat /sys/class/remoteproc/remoteproc0/state`. The state must be
   `offline`.

### 10.2 Build an application

1. Go to the application directory, for example `applications/pluto_hello`.
2. Build: `make BOARD=pluto_cpu1 PRISTINE=y build`.
3. For the trace console, add
   `CMAKE_OPTS="-DCONFIG_PLUTO_CPU1_TRACE_CONSOLE=y -DCONFIG_UART_CONSOLE=n"`.

The `west` command is
`west build -b pluto_cpu1 -p always -- -DBOARD_ROOT=<workspace>/common`.

Before the first start of a new application, examine the ELF:

1. `arm-zephyr-eabi-readelf -lW build/zephyr/zephyr.elf`. All `LOAD`
   segments must be in `0x1F000000`–`0x1FDFFFFF` (or the RAM console area).
2. `arm-zephyr-eabi-nm build/zephyr/zephyr.elf | grep -E "arm_gic|soc_reset_hook"`.
   There must be no output. Output means that the upstream GIC driver or the
   reset hook is in the image.

These checks prevent a program that writes Linux memory or stops the Linux
interrupts.

### 10.3 Start, stop, and replace the program

`board.mk` adds two make targets. Set `PLUTO_HOST` to the ssh host name of
the Pluto. The default is `pluto`.

| Target        | Operation                                                                     |
| ------------- | ----------------------------------------------------------------------------- |
| `make deploy` | Copies `build/zephyr/zephyr.elf` to `/lib/firmware/zephyr.elf`, restarts CPU1 |
| `make reset`  | Restarts CPU1 with the ELF on the Pluto                                       |

The board has no `west` runner, so `make flash` does not operate. A runner
programs a flash memory or uses a debug probe. Here, Linux loads the
program, so ssh is the correct transport.

The manual commands on the Pluto:

1. `echo zephyr.elf > /sys/class/remoteproc/remoteproc0/firmware`
2. `echo start > /sys/class/remoteproc/remoteproc0/state`
3. `cat /sys/class/remoteproc/remoteproc0/state`. The state is `running`.
   `nproc` shows 1, because Linux now uses CPU0 only.
4. To stop: `echo stop > /sys/class/remoteproc/remoteproc0/state`. Linux
   uses CPU1 again, and `nproc` shows 2.

The Pluto root file system is in RAM. A file in `/lib/firmware` is lost at
reboot. For a permanent installation, put the ELF into a package.

### 10.4 Exchange data with Linux

The AMP pipe connects an application to Linux. Linux must have the `amp-pipe`
module from `meta-pluto-platform`.

| Function     | Zephyr                                                        | Linux                           |
| ------------ | ------------------------------------------------------------- | ------------------------------- |
| Data channel | `CONFIG_AMP_PIPE=y`, `amp_pipe_read()`, `amp_pipe_write()`    | `/dev/amp_pipe0`                |
| Network      | `CONFIG_ETH_AMPPIPE=y`, address `192.168.3.2/24` (`prj.conf`) | Interface `amp0`, `192.168.3.1` |

For an example of the two functions, see `applications/pluto_test_eth`. For a
TCP RPC server that other PCs can reach, see `applications/pluto_net`.

The network stack needs random numbers, but the board has no entropy driver.
The applications set `CONFIG_TEST_RANDOM_GENERATOR=y`. Its values are not
random for security.

The Zephyr driver and the Linux module share the header `amp_pipe_shm.h`. The
master is in `drivers/amp_pipe`. The Yocto layer has a copy. After a change of
the master, copy it to the layer and run `scripts/check-amp-pipe-abi.sh` in
`pluto-yocto-wks`.

### 10.5 Expected output

```
remoteproc remoteproc0: powering up remoteproc-cpu1
remoteproc remoteproc0: Booting fw image zephyr.elf, size 756604
zynq_remoteproc remoteproc-cpu1: start CPU1 at 0x1f004fe0
remoteproc remoteproc0: remote processor remoteproc-cpu1 is now up
[cpu1] *** Booting Zephyr OS build v4.0.0 ***
[cpu1] Hello from Zephyr 4.0.0 on pluto_cpu1
[cpu1] MPIDR 0x80000001, timer 166666665 Hz
[cpu1] [00:00:00.000,000] <inf> pluto_hello: count 0, uptime 0 ms
```

The MPIDR value `0x80000001` shows that the program runs on CPU1.

## 11. Test results

Test on 2026-12-22 with a Pluto Rev.B, a JTAG boot with the AMP device
tree, and `pluto_hello`. Each test shows that one board change operates.

| Test                             | Result                                                            | Shows                   |
| -------------------------------- | ----------------------------------------------------------------- | ----------------------- |
| Start                            | `running`, `nproc` 1, MPIDR `0x80000001`                          | Start sequence, 6.2–6.6 |
| Console                          | Banner and log lines with `[cpu1] `                               | Chapter 8               |
| Linux interrupts                 | TWD, USB, and UART counts increase. No new kernel errors          | 6.1, chapter 7          |
| Linux devices                    | ssh operates. AD9361 registers read through SPI                   | 6.1                     |
| Serial login                     | Login and commands operate on the shared console                  | 8.1                     |
| 2000-line Linux burst            | 1999 lines intact. One Zephyr line inside one Linux line. No loss | 8.2                     |
| Timer                            | 120.001 s Zephyr time in 119.5 s host time (method ±1 s)          | 3.1                     |
| Stop                             | `offline`, `nproc` 2. Address 0 has only the trampoline           | 6.2                     |
| Restart with a different program | The new program runs (5 changes)                                  | 4.3                     |
| Trace console                    | `trace0` shows the banner and the log lines                       | 8.3, chapter 9          |
| Data abort (temporary test code) | Zephyr fault dump on the console. Linux continues                 | 6.5                     |

Tests of the AMP pipe on 2026-12-23 with a Pluto Rev.B and a DFU RAM boot:

| Test                                  | Result                     | Shows    |
| ------------------------------------- | -------------------------- | -------- |
| Data channel, 8192-byte writes        | 360 MB/s in each direction | 6.6, 6.7 |
| Round trip of 1 byte                  | 14.5 us mean               | 7.4      |
| CPU1 stop and start during traffic    | 20 of 20 correct           | 7.4      |
| Ping from Linux, 1472 bytes           | 0.16 ms mean               | 10.4     |
| TCP echo                              | 9.7 MB/s in each direction | 10.4     |
| TCP from Linux to Zephyr              | 28.4 MB/s                  | 10.4     |
| RPC from the host PC, 1000-byte reply | 0.37 ms median             | 10.4     |

### 11.1 Benchmarks

Benchmarks on 2026-12-23 with a Pluto Rev.B. The host PC connects through USB
2.0. The network and echo tests ran for 2 s to 8 s. 1 MB is 1,000,000 bytes.

**`memcpy()` on CPU1.** The columns give the values without and with
`CONFIG_FASTMEMCPY`. "Offset 1" is a source address that is not word aligned.

| Block size | C library | Fast, aligned | Fast, offset 1 |
| ---------- | --------- | ------------- | -------------- |
| 16 bytes   | 172 MB/s  | 344 MB/s      | 267 MB/s       |
| 64 bytes   | 217 MB/s  | 1255 MB/s     | 742 MB/s       |
| 1472 bytes | 241 MB/s  | 2199 MB/s     | 1099 MB/s      |
| 8 KB       | 242 MB/s  | 2331 MB/s     | 1143 MB/s      |
| 64 KB      | 193 MB/s  | 1560 MB/s     | 1149 MB/s      |
| 512 KB     | 185 MB/s  | 449 MB/s      | 449 MB/s       |

A 512 KB copy does not fit in the caches. The DDR memory then limits the speed.

**Links on the Pluto.** The first three rows use the data channel.
The tests in one direction moved 315 MB. They ran for only 0.3 s to 2 s.

| Test                                   | C library `memcpy()` | `CONFIG_FASTMEMCPY=y` |
| -------------------------------------- | -------------------- | --------------------- |
| Echo, 8 KB writes, each direction      | 105 MB/s             | 361 to 373 MB/s       |
| Zephyr to Linux, 8 KB and 64 KB writes | 168 and 178 MB/s     | 493 and 451 MB/s      |
| Linux to Zephyr, 64 KB writes          | 197 MB/s             | 1184 MB/s             |
| TCP, Linux to Zephyr                   | 24.8 MB/s            | 28.4 MB/s             |
| TCP echo, each direction               | 10.1 to 10.3 MB/s    | 9.4 to 9.9 MB/s       |

The TCP echo is approximately 5% slower with the fast `memcpy()`. The cause is
not known.

**Paths from the Pluto to the host PC.** The values are with
`CONFIG_FASTMEMCPY=y`. CPU0 is 100% busy in each row, except TCP from Linux,
where the test has no CPU value.

| Path                                        | Speed at the PC | CPU1 busy |
| ------------------------------------------- | --------------- | --------- |
| UDP from Zephyr, Linux routes the packets   | 38.9 MB/s       | 67%       |
| Data channel, then UDP from a Linux program | 25.8 MB/s       | 6%        |
| Data channel, then TCP from a Linux program | 24.1 MB/s       | 6%        |
| UDP from a Linux program, without Zephyr    | 28.9 MB/s       | -         |
| TCP from a Linux program, without Zephyr    | 28.2 MB/s       | -         |

Conclusions for a data stream:

- The path from CPU0 to the PC is the limit, not the AMP pipe. 38.9 MB/s is
  9.7 million samples per second with 4 bytes per sample.
- UDP from Zephyr is the fastest path to the PC. It uses most of CPU1 at the
  maximum speed. The load at lower speeds was not part of the test.
- The data channel uses little CPU1 time. Use it to record on the Pluto, or
  when CPU1 must process data.
- Do not send UDP at the maximum speed to a program on the Pluto. The program
  received only 0.7 MB/s to 1.6 MB/s, because CPU0 was busy with the packets.

The UDP tests compared the send and receive speeds. They did not count lost
packets. For the UDP path from Zephyr, the Pluto used a temporary `MASQUERADE`
rule and `ip_forward=1`. The platform does not set these for outgoing traffic.

## 12. Troubleshooting

When CPU1 runs but gives no output, the cause is almost always an early
exception or a loop before the console starts. JTAG shows where CPU1 is.
You can stop CPU1 with JTAG while Linux continues on CPU0:

```
connect
targets -set -nocase -filter {name =~ "*A9*#1"}
stop
rrd pc
rrd cpsr
con
disconnect
```

Compare `pc` with the symbols in `zephyr.elf` (`arm-zephyr-eabi-addr2line`).
The processor mode is in the low 5 bits of `cpsr`: `0x17` is abort mode,
`0x1f` is system mode (normal thread code).

| Symptom                                               | Cause                                                                     | Action                                                                          |
| ----------------------------------------------------- | ------------------------------------------------------------------------- | ------------------------------------------------------------------------------- |
| `echo start` fails with `Direct firmware load failed` | The ELF is not in `/lib/firmware`, or the name is not correct             | Copy the ELF. Write the correct name to `firmware`                              |
| `remoteproc0` does not exist                          | Linux does not use the AMP device tree, or the module is not loaded       | Boot with the AMP device tree. Load `zynq_remoteproc`                           |
| CPU1 in abort mode at VBAR + `0x0c`                   | The vector table is not executable (6.5)                                  | Make sure that VBAR points to `pluto_cpu1_vectors`                              |
| CPU1 in a `LDREX`/`STREX` loop                        | ACTLR.SMP is 0 (6.6)                                                      | Make sure that the board `relocate_vector_table()` is in the ELF                |
| Linux interrupts stop after `start`                   | The upstream GIC driver ran (6.1)                                         | Make sure that `arm_gic_init` is not in the ELF                                 |
| Zephyr time is not correct                            | The global timer prescaler changed (3.1)                                  | Read `0xF8F00208`. Set `CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC` from it             |
| The old program runs after a deploy                   | Old program data in the L2 cache (4.3). Not seen in the tests             | Add an L2 flush of the carve-out to `zynq_rproc_prepare()` in `zynq_remoteproc` |
| `amp0` has no carrier                                 | The program has no network driver, or the link is down                    | Read `/sys/bus/platform/devices/amp-pipe/link`. Set `CONFIG_ETH_AMPPIPE=y`      |
| The link stays `down` while CPU1 runs                 | The module loaded after the CPU1 start, or the ABI versions are different | Restart CPU1. Read `dmesg`. Compare the two copies of `amp_pipe_shm.h`          |
| Zephyr stopped, but `state` shows `running`           | Zephyr cannot tell Linux about a fatal error (chapter 13)                 | Write `stop`, then `start`                                                      |

## 13. Limitations and future work

### 13.1 Limitations

- **No crash notification.** Zephyr does not tell Linux about a fatal error.
  Linux therefore does not know when Zephyr stops, and `state` stays
  `running`.
- **No entropy driver.** See 10.4.
- **No console input.** Linux owns the UART receive path.
- **Shared console.** The output of the two systems can mix, and Linux can
  lose a character during a large burst (8.2).
- **Trigger register race.** See 7.3.
- **Manual CPU1 online.** Do not write `1` to
  `/sys/devices/system/cpu/cpu1/online` while Zephyr runs. Linux then resets
  CPU1 without the remoteproc module, and Zephyr stops.
- **Single-core part.** The `-4334` Zynq part does not guarantee CPU1.
- **Log colors.** The log lines contain ANSI color codes. Set
  `CONFIG_LOG_BACKEND_SHOW_COLOR=n` in the application to remove them.

### 13.2 Future work

**PL interrupt controller.** The project PL design has an interrupt
controller that drives an `IRQ_F2P` line to the PS. The board already
supports SPIs per interrupt (7.2). The next step is a Zephyr driver for the
PL controller, with its primary interrupt handler, and a device tree node
that connects it to one `IRQ_F2P` line.

**RPMsg.** The AMP pipe does the data transfer, so RPMsg is not necessary now.
RPMsg needs the OpenAMP module, vrings, and buffers in the free area of the
carve-out.

**Crash notification.** The AMP pipe control page has a state word for Zephyr.
The fatal error handler can write it and ring the doorbell (7.4). Linux then
knows that Zephyr stopped.

**Sample stream.** The data rings hold 128 KB. A stream of radio samples at a
high rate needs a larger ring and a counter for lost data.

## 14. Maintenance

### 14.1 Zephyr update

The board depends on implementation details of the upstream code (2.3).
After a Zephyr update, examine each file in this table. If a file changed in
the listed area, examine the related board change.

| Upstream file                                | Dependency                                                               | Section  |
| -------------------------------------------- | ------------------------------------------------------------------------ | -------- |
| `arch/arm/core/cortex_a_r/reboot.c`          | `relocate_vector_table()` is weak                                        | 6.2      |
| `arch/arm/core/cortex_a_r/reset.S`           | Order: stacks, reset hook, `z_arm_relocate_vector_table()`               | 5        |
| `arch/arm/core/cortex_a_r/vector_table.S`    | Handler names that `vectors.S` copies                                    | 6.5      |
| `arch/arm/core/cortex_a_r/prep_c.c`          | No L1 invalidation. Interrupt init before MMU init                       | 6.4, 5   |
| `arch/arm/core/mmu/arm_mmu.c`                | Image page attributes (data never execute, Shareable)                    | 6.5, 6.6 |
| `arch/arm/core/cortex_a_r/isr_wrapper.S`     | Use of `z_soc_irq_get_active()` and `z_soc_irq_eoi()`                    | 7        |
| `include/zephyr/arch/arm/irq.h`              | `z_soc_irq_*` prototypes                                                 | 7        |
| `drivers/interrupt_controller/Kconfig.gic`   | `GIC` adds no source. `GIC_V1` follows the DT node status                | 6.1      |
| `drivers/timer/Kconfig.arm_arch`             | `ARM_ARCH_TIMER` depends on `GIC`                                        | 6.1      |
| `include/zephyr/arch/arm/cortex_a_r/timer.h` | Read-modify-write of the global timer control register                   | 3.1      |
| `soc/xlnx/zynq7000/xc7zxxx/soc.c`            | `soc_reset_hook()`, MMU region table, `zephyr,ocm` chosen node           | 6.3      |
| `dts/arm/xilinx/zynq7000.dtsi`               | Node labels `gic`, `slcr`, `pinctrl0`, `uart1`, `arch_timer`, `ocm_high` | 6, 8     |
| `drivers/console/ram_console.c`              | Fixed buffer section and non-cacheable mapping                           | 8.3      |

A newer Zephyr can remove the need for a board change, for example with a
safe GICv1 distributor option. Remove the board change in that case.

Update procedure:

1. Update `deps/zephyr`.
2. Compare the files in the table with the old version.
3. Build `pluto_hello` and do the checks in 10.2.
4. Do the tests in chapter 11.
5. Update the Zephyr version at the start of this manual.

### 14.2 Linux changes

These Linux changes affect the board:

- A new carve-out address or size: change `sram0`, `amp_pipe`, and
  `ram_console` in `pluto_cpu1.dts`.
- A new version of `amp_pipe_shm.h`: change the two copies (10.4).
- A new global timer prescaler or CPU clock: change
  `CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC` (3.1).
- A new console UART: change the `uart1` override in `pluto_cpu1.dts`.

## 15. Reference

### 15.1 Board files

| File                                                  | Content                                                               |
| ----------------------------------------------------- | --------------------------------------------------------------------- |
| `board.yml`                                           | Board name, vendor, SoC                                               |
| `Kconfig.pluto_cpu1`                                  | Board symbol. Selects `SOC_XILINX_XC7Z010`                            |
| `Kconfig`                                             | Custom interrupt controller, `GIC`, `SERIAL_HAS_DRIVER`, trace option |
| `Kconfig.defconfig`                                   | Minimal log mode with the trace console                               |
| `pluto_cpu1_defconfig`                                | Timer, clock rate, reset hook off, UART console                       |
| `pluto_cpu1.dts`                                      | Memory, chosen nodes, RFIC wiring, TX-only UART, no Linux hardware    |
| `pluto_cpu1.yaml`                                     | Twister data                                                          |
| `CMakeLists.txt`                                      | Board library sources and the resource table section                  |
| `early_init.c`                                        | Cache invalidation, ACTLR.SMP, branch prediction, VBAR                |
| `vectors.S`                                           | Vector table in the text region                                       |
| `gic_amp.c`                                           | Interrupt controller layer, SGI to Linux                              |
| `pluto_cpu1.h`                                        | Prototype of `pluto_cpu1_sgi_to_linux()`                              |
| `uart_tx_shared.c`                                    | Transmit-only UART driver                                             |
| `rsc_table.c`, `rsc_table.h`, `rsc_table.ld`          | Resource table                                                        |
| `board.mk`                                            | `make deploy`, `make reset`                                           |
| `common/dts/bindings/serial/adi,pluto-uart-tx.yaml`   | Binding of the transmit-only UART                                     |
| `common/dts/bindings/misc/cweave72,amp-pipe.yaml`     | Binding of the AMP pipe                                               |
| `common/dts/bindings/misc/cweave72,amp-pipe-eth.yaml` | Binding of the AMP pipe network interface                             |
| `common/dts/bindings/misc/cweave72,ad9361-noos.yaml`  | Binding of the RFIC wiring (3.2)                                      |
| `common/dts/bindings/vendor-prefixes.txt`             | Vendor prefix `cweave72` of the bindings                              |

### 15.2 Kconfig settings

| Setting                                  | Value       | Reason                                                                          |
| ---------------------------------------- | ----------- | ------------------------------------------------------------------------------- |
| `CONFIG_ARM_ARCH_TIMER`                  | `y`         | Global timer as system timer (3.1)                                              |
| `CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC`     | `166666665` | Linux timer prescaler (3.1)                                                     |
| `CONFIG_SOC_RESET_HOOK`                  | `n`         | Hook writes VBAR and the SLCR (6.3)                                             |
| `CONFIG_ARM_CUSTOM_INTERRUPT_CONTROLLER` | selected    | Board interrupt layer (6.1)                                                     |
| `CONFIG_GIC`                             | selected    | Arch timer dependency (6.1)                                                     |
| `CONFIG_FASTMEMCPY`                      | `y`         | `modules/FastMemcpy`. The `memcpy()` of the C library copies one byte at a time |
| `CONFIG_UART_CONSOLE`                    | `y`         | Shared console (8.1)                                                            |
| `CONFIG_PLUTO_CPU1_TRACE_CONSOLE`        | `n`         | Trace console option (8.3)                                                      |

### 15.3 Registers

| Register             | Address      | Use in the board                                 |
| -------------------- | ------------ | ------------------------------------------------ |
| Global timer control | `0xF8F00208` | Read by the timer driver. Prescaler set by Linux |
| GIC CPU interface    | `0xF8F00100` | Banked. Written by `gic_amp.c`                   |
| GIC distributor      | `0xF8F01000` | Banked fields and per-SPI fields only            |
| GIC `GICD_SGIR`      | `0xF8F01F00` | SGI to Linux on CPU0 (7.4)                       |
| UART1 status (`SR`)  | `0xE000102C` | Bit 4 TX FIFO full                               |
| UART1 FIFO           | `0xE0001030` | Transmit character                               |
| ACTLR                | CP15 c1      | Bit 6 SMP set, bit 0 FW clear                    |
| SCTLR                | CP15 c1      | Bit 11 Z set, bit 13 V clear                     |
| VBAR                 | CP15 c12     | Address of `pluto_cpu1_vectors`                  |
