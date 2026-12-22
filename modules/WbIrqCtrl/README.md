# WbIrqCtrl

Driver for the `WbIrqCtrl` HDL module (`common-vhdl/WbIrqCtrl`). The module
merges up to 31 PL interrupts into one interrupt line to the PS. The driver
connects to the module registers with an `fpga_reg_t` object.

## Kconfig

| Option                       | Default | Description                                      |
| ---------------------------- | ------- | ------------------------------------------------ |
| `CONFIG_WBIRQCTRL`           | n       | Enable the module. Selects `CONFIG_FPGA_REG`.    |
| `CONFIG_WBIRQCTRL_NUM_IRQS`  | 31      | Set to the `NUM_IRQS` generic of the HDL module. |
| `CONFIG_WBIRQCTRL_LOG_LEVEL` | default | Log level.                                       |

## Registers

| Offset | Name    | Write                                         | Read                         |
| ------ | ------- | --------------------------------------------- | ---------------------------- |
| `0x0`  | IRQMASK | Maskselect: bits N..1 select, bit 0 is state  | Enable bits in bits N..1     |
| `0x4`  | IRQACK  | 1 in bit n: acknowledge IRQ n                 | Pending bits in bits N..1    |
| `0x8`  | IRQNUM  | Bus error                                     | Lowest pending IRQ. 0 = none |

Hardware rules:

- IRQ numbers are 1 to `NUM_IRQS`. Bit n of a register is IRQ n.
- A rising edge of (input and enable) sets pending. An enable while the input
  is high sets pending.
- A disable clears pending.
- An acknowledge clears pending only if the input is low.
- The output line is high while one or more IRQs are pending (level).

## Functions

| Function                         | Description                                              |
| -------------------------------- | -------------------------------------------------------- |
| `WbIrqCtrl_init()`               | Disable and acknowledge all IRQs. Remove all entries.    |
| `WbIrqCtrl_register_handler()`   | Set the entry of an IRQ. Does not enable the IRQ.        |
| `WbIrqCtrl_unregister_handler()` | Disable the IRQ. Remove its entry.                       |
| `WbIrqCtrl_enable_irq()`         | Enable an IRQ (maskselect write).                        |
| `WbIrqCtrl_disable_irq()`        | Disable an IRQ (maskselect write). Clears pending.       |
| `WbIrqCtrl_is_enabled()`         | Read the enable bit of an IRQ.                           |
| `WbIrqCtrl_ISR()`                | Primary ISR. Connect it with `IRQ_CONNECT()`.            |

The functions return `-EINVAL` for an IRQ number out of range, or before
`WbIrqCtrl_init()`.

## Use

```c
#include <zephyr/irq.h>
#include "fpga_reg.h"
#include "WbIrqCtrl.h"

#define IRQCTRL_BASE     0x43c00000U   /* PL address of the module. */
#define IRQCTRL_GIC_IRQ  61            /* IRQ_F2P[0]. */

static fpga_reg_t irqctrl_regs;
static WbIrqCtrl_entry_t fifo_entry = { .handler = fifo_isr, .handler_ctx = &fifo };

fpga_reg_init(&irqctrl_regs, IRQCTRL_BASE, 0x1000);
WbIrqCtrl_init(&irqctrl_regs);

IRQ_CONNECT(IRQCTRL_GIC_IRQ, 0xa0, WbIrqCtrl_ISR, NULL, 0);   /* Level. */
irq_enable(IRQCTRL_GIC_IRQ);

WbIrqCtrl_register_handler(&fifo_entry, 1);
WbIrqCtrl_enable_irq(1);
```

The GIC ID of `IRQ_F2P[7:0]` is 61 to 68. The GIC ID of `IRQ_F2P[15:8]` is
84 to 91. Use flags 0 (level). The Linux device tree must not use the same
line (board manual `boards/adi/pluto_cpu1/README.md`, section 7.2).

## ISR operation

`WbIrqCtrl_ISR()` reads IRQNUM until IRQNUM is 0. For each IRQ:

1. If the IRQ has no entry, the ISR disables the IRQ and writes a warning.
2. Else the ISR calls the handler, then writes the IRQ bit to IRQACK.

Each IRQ gets service one time for each call. If an IRQ is pending again
after its acknowledge, the ISR returns. The GIC then starts the ISR again
while the line stays high.

Rules for handlers:

- The handler runs in interrupt context. Do not use blocking calls.
- For a level source, clear the source in the handler. If the source stays
  high, the acknowledge does not clear pending, and the ISR runs again.
- The entry must stay valid while it is registered (use static storage).

## Limits

- One controller for each program. The driver keeps the `fpga_reg_t`
  pointer and the entry table in static variables.
- A remoteproc restart of CPU1 does not reset the PL. `WbIrqCtrl_init()`
  thus disables all IRQs.

## Test

`common/tests/WbIrqCtrl` (twister, `qemu_cortex_a9`, 9 test cases). RAM
operates as the register space. The test handlers write IRQNUM to simulate
the hardware.

```
cd common/tests/WbIrqCtrl
make BOARD=qemu_cortex_a9 test
```
