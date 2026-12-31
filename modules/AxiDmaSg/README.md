# AxiDmaSg

Driver for the AMD AXI DMA IP (PG021, version 7.1) in scatter-gather mode. The
driver receives data on the S2MM channel: the PL sends an AXI stream, and the
DMA writes it to memory. The driver has no support for the MM2S channel.

The driver connects to the DMA registers with an `fpga_reg_t` object.

## Kconfig

| Option                               | Default | Description                                          |
| ------------------------------------ | ------- | ---------------------------------------------------- |
| `CONFIG_AXIDMASG`                    | n       | Enable the module.                                   |
| `CONFIG_AXIDMASG_NUM_DESCR`          | 16      | Number of descriptors and buffers (3 to 31).         |
| `CONFIG_AXIDMASG_NUM_DATABLKS`       | 128     | Size of one buffer in blocks of 64 bytes (1 to 255). |
| `CONFIG_AXIDMASG_USE_CACHED_BUFFERS` | n       | Put the buffers in cached memory. See "Memory".      |
| `CONFIG_AXIDMASG_RX_HANDLER_STACK`   | 2048    | Stack size of the RX thread. The callback uses it.   |
| `CONFIG_AXIDMASG_RX_HANDLER_PRIO`    | 1       | Priority of the RX thread.                           |
| `CONFIG_AXIDMASG_LOG_LEVEL`          | default | Log level.                                           |

The driver does not use the `TX_HANDLER` options.

The module depends on two more options. Set them in `prj.conf`:

```
CONFIG_FPGA_REG=y
CONFIG_NOCACHE_MEMORY=y
CONFIG_AXIDMASG=y
```

## PL requirements

- The DMA has the scatter-gather engine. `AxiDmaSg_init()` gives an error
  without it.
- The width of the buffer length register is 14 bits or more. 14 bits is the IP
  default. It permits 16383 bytes for each descriptor.
- Each packet ends with `TLAST`.
- A packet is not longer than one buffer (`NUM_DATABLKS` * 64 bytes). The driver
  does not check this. A longer packet causes more than one callback.
- `TKEEP` is 1 for each valid byte. The DMA counts the received bytes with it.
- `s2mm_introut` connects to an interrupt controller, for example `WbIrqCtrl`.

If the IP has the status stream (IP default), the PL must send one status packet
for each data packet:

| Word   | Value                             |
| ------ | --------------------------------- |
| 0      | `0x5xxxxxxx`: flag                |
| 1 to 5 | App words 0 to 4. `TLAST` on 5.   |

The DMA does not complete a packet before it has the full status packet. Without
the status stream, the app words are not valid.

## Functions

| Function                     | Description                                                   |
| ---------------------------- | ------------------------------------------------------------- |
| `AxiDmaSg_init()`            | Set the registers, check the IP, and reset the core.          |
| `AxiDmaSg_rx_init()`         | Set the callback and start the reception.                     |
| `AxiDmaSg_rx_deinit()`       | Stop the reception and the RX thread.                         |
| `AxiDmaSg_rx_isr()`          | Interrupt handler of `s2mm_introut`.                          |
| `AxiDmaSg_reset()`           | Reset the core. The driver uses it.                           |
| `AxiDmaSg_rx_resetRecover()` | Start the reception again after a reset. The driver uses it.  |
| `AxiDmaSg_isHalted()`        | Read the halted state of a channel.                           |
| `AxiDmaSg_regRead()`         | Read a DMA register.                                          |
| `AxiDmaSg_regWrite()`        | Write a DMA register.                                         |

Rules:

- Call `AxiDmaSg_rx_init()` one time, after `AxiDmaSg_init()`.
- Call `AxiDmaSg_rx_deinit()` one time, after `AxiDmaSg_rx_init()`. Do not call
  it from the callback. You cannot start the reception again after this call.
- Do not call `AxiDmaSg_reset()` after `AxiDmaSg_rx_init()`. Only the RX thread
  can change the descriptors.

`AxiDmaSg_rx_init()` returns no error. If the start fails, the RX thread writes
an error message.

## Use

```c
#include "fpga_reg.h"
#include "WbIrqCtrl.h"
#include "AxiDmaSg.h"
#include "AxiDmaSg_rx.h"

#define DMA_BASE      0x40400000U   /* PL address of the DMA. */
#define DMA_RX_IRQ    3             /* WbIrqCtrl input of s2mm_introut. */

static fpga_reg_t dma_regs;
static WbIrqCtrl_entry_t dma_entry = { .handler = AxiDmaSg_rx_isr };

static void
rx_packet(void *ctx, uint8_t *data, uint32_t len, uint32_t *user)
{
    /* Use or copy the data here. */
}

int
start_rx(void)
{
    int ret;

    /* WbIrqCtrl_init() and IRQ_CONNECT() are complete at this point. */
    ret = fpga_reg_init(&dma_regs, DMA_BASE, 0x10000);
    if (ret == 0)
    {
        ret = AxiDmaSg_init(&dma_regs);
    }
    if (ret == 0)
    {
        ret = WbIrqCtrl_register_handler(&dma_entry, DMA_RX_IRQ);
    }
    if (ret == 0)
    {
        ret = WbIrqCtrl_enable_irq(DMA_RX_IRQ);
    }
    if (ret == 0)
    {
        AxiDmaSg_rx_init(rx_packet, NULL);
    }
    return ret;
}
```

## Callback

The callback runs in the RX thread, one time for each received buffer.

| Argument | Value                                        |
| -------- | -------------------------------------------- |
| `ctx`    | Pointer from `AxiDmaSg_rx_init()`.           |
| `data`   | Received data, aligned to 64 bytes.          |
| `len`    | Number of received bytes.                    |
| `user`   | App words 0 to 4 of the descriptor.          |

- `data` and `user` are valid only until the callback returns. The driver then
  gives the buffer back to the DMA.
- Use aligned accesses to `data`. The non-cached memory does not permit unaligned
  accesses.
- The PL stream stops while all buffers are full. A slow callback thus decreases
  the data rate.

## Operation

The descriptors make a ring. Each descriptor has one buffer.

1. `rx_start()` prepares the ring. It writes `CURDESC`, sets `RS`, and writes the
   address of the last descriptor to `TAILDESC`.
2. The DMA writes a packet to the next buffer. It sets `CMPLT` in the descriptor
   and sets `s2mm_introut` to high.
3. `AxiDmaSg_rx_isr()` reads `DMASR`, clears the interrupt bits that it read, and
   wakes the RX thread.
4. The RX thread calls the callback for each descriptor with `CMPLT`. It then
   clears the descriptor and writes its address to `TAILDESC`.

The interrupt threshold is 1: the DMA sets the interrupt for each packet. If a
second packet completes before the ISR clears the bit, one interrupt includes the
two packets. The RX thread finds all complete descriptors.

## Errors

The RX thread resets the core and starts the reception again after:

- an error bit in a descriptor
- an error interrupt (`ERRIRQ`)

A reset discards the data in the buffers. It resets the two channels of the DMA.
There is no limit on the number of resets: a permanent fault causes a reset each
time.

## Memory

The descriptors are always in non-cached memory (`__nocache`). The size of the
buffers is `NUM_DESCR` * `NUM_DATABLKS` * 64 bytes: 128 KB with the defaults.

| DMA data port | `CONFIG_AXIDMASG_USE_CACHED_BUFFERS` | Result                               |
| ------------- | ------------------------------------ | ------------------------------------ |
| HP            | n                                    | Correct.                             |
| HP            | y                                    | Not safe: the CPU can read old data. |
| ACP           | y                                    | For coherent transfers. Not tested.  |

An HP port does not use the CPU caches, and the driver cannot invalidate the L2
cache.

## Measured performance

The `pluto_dma` application gave these results on the ADALM-PLUTO, with the PL
clock at 100 MHz, the HP0 port, and non-cached buffers:

| Item                                         | Value              |
| -------------------------------------------- | ------------------ |
| `s2mm_introut` high until the ISR clears it  | 1.7 µs             |
| Fixed time for each packet                   | 4.0 µs             |
| Time for the callback to read and check data | 0.119 µs per word  |
| Data rate with 64-word packets               | 22 MB/s            |
| Data rate with 4080-word packets             | 33 MB/s            |

The callback reads one word at a time. This read time sets the data rate. The
values do not show the maximum rate of the DMA.

## Limits

- One DMA for each program. The driver keeps its state in static variables.
- S2MM only.
- The driver does not check the `SOF` and `EOF` bits of a descriptor.
- The driver does not use the delay interrupt (`DLYIRQ`). Do not increase the
  interrupt threshold.

## Test

The application `pluto_dma` tests the driver on hardware. It needs the
`pluto_demo` bitstream. The module has no QEMU test.
