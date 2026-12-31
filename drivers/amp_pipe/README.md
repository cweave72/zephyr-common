# AMP Pipe: Theory of Operation

The AMP pipe moves data between Linux on CPU0 and Zephyr on CPU1 of the
Zynq-7000. This manual tells how the pipe operates on the two systems, and why.

## Contents

1. [Introduction](#1-introduction)
2. [The parts](#2-the-parts)
3. [Shared memory](#3-shared-memory)
4. [The ring](#4-the-ring)
5. [Memory order](#5-memory-order)
6. [The doorbell](#6-the-doorbell)
7. [The link](#7-the-link)
8. [The Linux side](#8-the-linux-side)
9. [The Zephyr side](#9-the-zephyr-side)
10. [Walkthroughs](#10-walkthroughs)
11. [Performance](#11-performance)
12. [Use the pipe](#12-use-the-pipe)
13. [Behavior to know](#13-behavior-to-know)
14. [Troubleshooting](#14-troubleshooting)
15. [Change the shared header](#15-change-the-shared-header)

## 1. Introduction

Linux and Zephyr run at the same time on two cores of one chip. They have no
common kernel, no common scheduler, and no common locks. A Linux mutex means
nothing to Zephyr. The two systems have only two things in common: the DDR
memory, and an interrupt controller that lets one core interrupt the other.

The AMP pipe makes a data path from these two things. It uses the memory to
hold the data and the interrupt to say "look at the memory".

The pipe gives two services:

- **Data channel.** A byte stream in each direction between one Linux program
  and the Zephyr application. Linux programs open `/dev/amp_pipe0`. Zephyr
  threads call `amp_pipe_read()` and `amp_pipe_write()`.
- **Network link.** An Ethernet link between the two network stacks. Linux has
  the interface `amp0`. Zephyr has the driver `eth_amppipe`.

The two services use the same mechanism: a ring buffer and a doorbell.
Chapters 3 to 6 describe the mechanism. Chapters 7 to 9 describe the drivers.
Chapter 10 follows the data through the code, one step at a time. Chapter 11
shows each memory copy and its effect on the speed.

If you want to see the pipe operate before you read the theory, start with
[walkthrough B](#102-walkthrough-b-linux-writes-100-bytes).

## 2. The parts

![The parts of the AMP pipe](images/overview.drawio.svg)

Each row of the drawing is one path. The top row controls the link. The next
two rows move data. The bottom row is the doorbell, which all paths use.

| Part           | Location                                           | Function                                           |
| -------------- | -------------------------------------------------- | -------------------------------------------------- |
| Shared header  | `amp_pipe_shm.h` (this directory)                  | Memory layout and ring functions                   |
| Zephyr driver  | `amp_pipe.c`                                       | Data channel, doorbell, link                       |
| Zephyr API     | `amp_pipe.h`                                       | Functions for applications                         |
| Zephyr network | `../net/eth_amppipe/src/eth_amppipe.c`             | Ethernet driver                                    |
| Network hooks  | `amp_pipe_net.h`                                   | Interface between the two Zephyr drivers           |
| Linux module   | `recipes-kernel/amp-pipe` in `meta-pluto-platform` | `amp_main.c`: device and link. `amp_net.c`: `amp0` |
| Tests          | `../../tests/amp_pipe`                             | Ring tests in QEMU                                 |

The most important part is the shared header. The two systems compile the same
file, so they have the same layout and the same ring algorithm. The header
calls no operating system function. It does not sleep, lock, or send
interrupts. When a doorbell is necessary, a ring function returns `true`, and
the driver rings.

This division has two results. First, each driver can use the locks and the
waits of its own system. Second, a test can run the ring algorithm without a
Pluto. `tests/amp_pipe` puts the two ends of a ring in one QEMU program.

## 3. Shared memory

### 3.1 The layout

The pipe owns 1 MB of DDR at `0x1FE00000`. The Linux device tree reserves this
area with `no-map`, so Linux does not use it for its own data. The Zephyr
device tree has the same address in the node `amp_pipe`.

![Shared memory map](images/memory_map.drawio.svg)

The area has a control part and four ring buffers. Each service has two rings,
one for each direction. The names give the direction: `L2Z` is Linux to Zephyr,
and `Z2L` is Zephyr to Linux.

The two services do not share a ring. If no program reads the data channel, its
ring becomes full, but the network link continues to operate.

### 3.2 Offsets, not pointers

A pointer is correct only in the address space of the system that made it.
Linux and Zephyr can map the same memory at different virtual addresses. Thus
the shared memory contains no pointers. The header defines the position of each
ring as an offset from the start of the area. `amp_ring_attach()` adds the
offset to the local address of the area.

### 3.3 One writer for each field

Two cores must not change one variable at the same time. The usual solution is
a lock, but the two systems have no common lock. A lock in shared memory is
possible, but it has a serious problem: if Zephyr stops while it holds the
lock, Linux waits forever.

The pipe uses a rule in place of a lock: **each shared field has one writer.**
The producer writes `in` and `want_space`. The consumer writes `out`. Each
system can read all fields. No field needs an atomic read-modify-write
operation, because no two writers compete for it.

### 3.4 One cache line for each writer

The Cortex-A9 moves memory between its caches in lines of 32 bytes. When a core
writes one byte, it must first own the full line.

If `in` and `out` were in one line, the two cores would take the line from each
other at each update, although they write different variables. Programmers call
this problem false sharing. Thus `struct amp_ring_ctrl` puts the fields of the
producer in one line and the field of the consumer in the next line. The
`reserved` arrays fill the lines. `_Static_assert` checks the offsets at build
time.

### 3.5 Cacheable on the two sides

Each core has its own L1 data cache. A write by CPU0 can stay in the CPU0 cache
and not go to the DDR memory. CPU1 must still see it.

Two solutions are possible:

- **Non-cacheable memory.** Each access goes past the L1 cache. This is simple,
  but the copies are slow, because each word is a separate memory access.
- **Cacheable and Shareable memory.** The snoop control unit (SCU) keeps the L1
  caches of the two cores coherent. When CPU1 reads a line that CPU0 changed,
  the SCU supplies the new data.

The pipe uses the second solution. It needs three conditions:

1. Linux maps the area as normal cacheable memory:
   `devm_memremap(..., MEMREMAP_WB)`.
2. Zephyr maps it with the same attributes:
   `DEVICE_MMIO_MAP(dev, K_MEM_CACHE_WB)`.
3. CPU1 takes part in the coherency. The board sets the bit ACTLR.SMP before
   the caches start. See section 6.6 of the
   [board manual](../../boards/adi/pluto_cpu1/README.md#66-atomic-operations-do-not-complete).

Thus the drivers contain no cache flush and no cache invalidate operations.

The remoteproc driver maps its memory areas as non-cacheable. One area must not
have two different mappings. That is why the pipe has its own `reserved-memory`
node, and why the remoteproc node does not refer to it.

## 4. The ring

### 4.1 Two indexes

A ring is a buffer with two indexes. The producer puts bytes at `in` and
increases `in`. The consumer takes bytes at `out` and increases `out`. The
bytes between `out` and `in` are the data that the consumer did not read yet.

The indexes count bytes from the start of the link. They do not go back to 0 at
the end of the buffer. The size of the buffer is a power of 2, so a mask gives
the position in the buffer:

```c
used   = in - out;
free   = size - used;
offset = index & (size - 1);
```

![Ring states](images/ring_states.drawio.svg)

**Why the indexes do not wrap at the buffer size.** With indexes from 0 to
`size - 1`, an empty ring and a full ring both have `in == out`. The usual
correction is to keep one byte free. With indexes that continue to count, empty
is `in == out` and full is `in == out + size`. The ring can hold `size` bytes,
and the subtraction is always correct.

**What occurs at 2^32.** The 32-bit index overflows after 4 GB. This causes no
error. Unsigned subtraction in C is modulo 2^32, and 2^32 is a multiple of the
buffer size. For example, `in = 0x3C` and `out = 0xFFFFFFD8` give 100 used
bytes. The test `test_wrap` examines the positions near the overflow.

### 4.2 The private index

Each end of a ring has a `struct amp_ring` in the private memory of its system.
The field `pos` is the index that this end writes. For the producer, `pos` is
`in`. For the consumer, `pos` is `out`.

An end writes its own index to the shared memory, but it never reads it back.
Thus an incorrect write by the other system cannot move the position of this
end.

### 4.3 Do not trust the other side

The index of the other end comes from a different system, and that system can
have a bug. An incorrect index would make a driver read or write outside the
ring. In Linux, that would damage kernel memory.

`amp_ring_used()` and `amp_ring_space()` thus examine the index each time. If
the number of used bytes is larger than the ring, they return
`AMP_ERR_CORRUPT`. The ring functions always mask the offset, so a copy starts
in the buffer.

The drivers do not try to repair a bad ring, because they do not know which
data is correct. Each driver stops its use of the link. A CPU1 restart clears
the rings.

### 4.4 Bytes and records

The data rings hold bytes only. A read can give a part of one write, or the
data of many writes.

A network needs frame boundaries. The network rings thus hold records. A record
is a 32-bit length, the frame, and padding to a multiple of 4 bytes.

`AMP_REC_SIZE(len)` gives the size of the record in the ring. Because each
record is a multiple of 4 bytes, the 4-byte length never wraps at the end of
the buffer. The frame data can wrap.

The producer writes the length and the data first, and increases `in` one time
for the full record. Thus the consumer never sees an incomplete record.
`amp_rec_len()` returns `AMP_ERR_CORRUPT` for a length of 0, a length that is
too large, or a record that is longer than the used data.

## 5. Memory order

A Cortex-A9 can complete memory accesses in an order that is different from the
program. One core does not see this in its own data. A different core can see
it. The caches are coherent, but coherency tells nothing about the order of two
different addresses.

An example: the producer writes 100 bytes and then writes `in`. Without a
barrier, CPU1 can see the new `in` before the new bytes. It then reads old
data.

A barrier (the `DMB` instruction) prevents this. All accesses before the
barrier are visible to the other core before the accesses after it.

| Function                | Order                                                | Without the barrier                                        |
| ----------------------- | ---------------------------------------------------- | ---------------------------------------------------------- |
| `amp_ring_commit()`     | Write the data, barrier, write `in`                  | The consumer reads old data                                |
| `amp_ring_used()`       | Read `in`, barrier, read the data                    | The consumer reads the data before it looks at `in`        |
| `amp_ring_release()`    | Read the data, barrier, write `out`                  | The producer overwrites data that the consumer still reads |
| `amp_ring_space()`      | Read `out`, barrier, write the data                  | The producer writes into space that is not free yet        |
| `amp_ring_commit()`     | Write `in`, full barrier, read `out`                 | A lost doorbell (6.3)                                      |
| `amp_ring_release()`    | Write `out`, full barrier, read `want_space` or `in` | A lost doorbell (6.3, 6.4)                                 |
| `amp_ring_want_space()` | Write `want_space`, full barrier, read `out`         | A lost doorbell (6.4)                                      |

The barriers come in pairs. The first and second rows are one pair, and the
third and fourth rows are one pair. A barrier on one side only is not
sufficient.

The doorbell also needs a barrier: the data must be visible before the interrupt
comes. The Linux GIC driver does a `DMB` before it sends the SGI. The Zephyr
board function `pluto_cpu1_sgi_to_linux()` does a `DSB`.

The header uses `virt_mb()` and related macros in Linux, not `smp_mb()`. A
Linux kernel without SMP support removes the `smp_` barriers, because it sees no
second core. The `virt_` macros always stay in the code.

`AMP_READ()` and `AMP_WRITE()` prevent a different problem. They tell the
compiler to access the memory exactly one time, and not to keep the value in a
register.

## 6. The doorbell

### 6.1 The interrupt

The consumer can examine `in` again and again, but this uses all the time of
the core. The pipe uses an interrupt in place of this: the doorbell.

The doorbell is software generated interrupt (SGI) 15 of the GIC. A core writes
the SGI number and the target core to one register, and the target core gets the
interrupt. The two directions use the same number, because each core has its own
copy of the SGI state. Linux uses SGI 0 to 7 for its own work, so 8 to 15 are
available. The property `doorbell-sgi` in the two device trees sets the number.

An SGI needs no programmable logic. The pipe thus operates with each bitstream,
and also while Linux loads a new bitstream.

The doorbell carries no data and no reason. It says only "something changed".
The receiver looks at the rings to find what changed. As a result, an
additional doorbell causes no error, and two doorbells can become one.

### 6.2 When to ring

An interrupt for each write would be correct, but slow. If the consumer is busy
with data, it does not need an interrupt, because it looks at the ring again
before it sleeps.

There are two rules:

- **The producer rings if the ring was empty before the write.** A consumer
  sleeps only when the ring is empty. If the ring had data, the consumer is
  awake, or an earlier doorbell is on its way.
- **The consumer rings if the producer asked for space.** The producer sets
  `want_space` before it sleeps.

During a continuous transfer, the ring is usually not empty and not full. The
two cores then exchange many bytes with few interrupts.

### 6.3 The lost doorbell

The first rule has a dangerous moment: the consumer decides to sleep at the
same time as the producer writes. If the producer sees "the ring has data" and
the consumer sees "the ring is empty", nobody rings. The consumer sleeps, and
the data stays in the ring.

This order of operations prevents the problem:

| Producer, `amp_ring_commit()` | Consumer                             |
| ----------------------------- | ------------------------------------ |
| 1. Write `in`                 | 1. Write `out`                       |
| 2. Full barrier               | 2. Full barrier                      |
| 3. Read `out`                 | 3. Read `in` again, before the sleep |
| 4. If `out` = old `in`: ring  | 4. If `in` = `out`: sleep            |

Each side writes its own index first, and then reads the index of the other
side. With the two full barriers, at least one side sees the write of the other
side:

- The consumer sees the new `in`. It does not sleep.
- Or the producer sees the new `out`. It is equal to the old `in`, so the
  producer rings.
- Or the two occur. The doorbell is then not necessary, but it does no damage.

Without the barriers, each core can read the old value while its own write is
still in its store buffer. Then the two sides make the incorrect decision
together. This error occurs only sometimes, and only on hardware with two
cores. The QEMU test has one core, so it cannot show this error.

### 6.4 The request for space

The other direction has the same problem and the same solution. A producer that
finds no space calls `amp_ring_want_space()`. This function writes
`want_space = 1`, does a full barrier, and reads `out` again. The consumer
writes `out`, does a full barrier, and reads `want_space`.

The producer must use the result of `amp_ring_want_space()`. If the consumer
released space at that moment, the function returns the new space, and the
producer does not sleep.

The request stays active until the next `amp_ring_commit()` clears it. Until
then, each release rings the doorbell. A network driver needs this: one release
can give less space than the next frame needs.

### 6.5 The doorbell comes before the sleep

One more race is in the receiver itself. The doorbell can come after the thread
looked at the ring, but before the thread sleeps.

- **Zephyr** uses a semaphore with a maximum count of 1. The interrupt handler
  gives the semaphore. If no thread waits, the count stays at 1, and the next
  `k_sem_take()` returns immediately. A larger count has no use, because the
  thread examines the ring after each wake.
- **Linux** uses a wait queue. `wait_event_interruptible()` puts the thread in
  the queue first, and examines the ring after that. A doorbell between the two
  steps wakes the thread.

An old count in the semaphore can wake a thread for no reason. The thread then
finds an empty ring and sleeps again.

## 7. The link

The link is **up** when the two systems can use the rings. Linux shows the state
in `/sys/bus/platform/devices/amp-pipe/link`.

### 7.1 Who starts the link

DDR memory keeps its contents while CPU1 restarts. Without preparation, a new
Zephyr program would find the indexes of the old program. One system must thus
clear the rings while the other system does not use them.

Linux does this, because Linux controls CPU1. The Linux module is a subdevice
of the CPU1 remote processor. The remoteproc core calls the module at these
moments:

| Function          | Moment                                           | Action                                  |
| ----------------- | ------------------------------------------------ | --------------------------------------- |
| `amp_prepare()`   | The ELF is in memory. CPU1 does not run yet.     | Clears the control area, attaches rings |
| `amp_stop()`      | Before CPU1 stops                                | Sets the link down                      |
| `amp_unprepare()` | After CPU1 stopped, or after a start that failed | Sets the link down                      |

If the module loads while CPU1 runs, it cannot clear the rings safely. The link
then stays down until the next start of CPU1.

### 7.2 The handshake

The control area has three items for the handshake:

- **`magic`** (`0x50504D41`, "AMPP") tells Zephyr that the Linux module prepared
  the area. Without the module, the memory contains random data or old data.
  `amp_ctrl_reset()` clears `magic` first and writes it last. Thus a valid
  `magic` always means a complete control area.
- **`abi_version`** protects against two different versions of the header. The
  Yocto build and the Zephyr build are separate, so this error is easy to make.
  With different versions, the link does not come up.
- **`state`** is `AMP_STATE_READY` when a system can use the rings. Each system
  writes its version before its state, with a barrier between them.

The field `net` tells Linux that the Zephyr network driver runs. A Zephyr
application can use the data channel without the network. `amp0` then has no
carrier.

### 7.3 The generation

A Linux program can keep `/dev/amp_pipe0` open while CPU1 stops and starts
again. The program must not continue with its old stream, because the new Zephyr
program knows nothing about it.

The module keeps a counter, `generation`. It increases each time the link goes
from up to down. `amp_open()` saves the value in the open file. If the two
values become different, the link of this file ended. The file does not operate
again, even after the new link is up:

| Call      | Result after the link ended |
| --------- | --------------------------- |
| `read()`  | 0 (end of file)             |
| `write()` | `EPIPE`                     |
| `poll()`  | `POLLIN` and `POLLHUP`      |

The program closes the file and opens it again. A program can also open the
device before CPU1 starts. The counter does not change at the start, so
`read()` waits for the link and then operates.

## 8. The Linux side

### 8.1 Locks

The ring algorithm permits one producer and one consumer. The drivers must make
sure that only one context at a time uses each ring end.

| Lock                                | Protects                        | Why this type                                     |
| ----------------------------------- | ------------------------------- | ------------------------------------------------- |
| `rx_lock`, `tx_lock` (mutex)        | The two data ring ends          | `copy_to_user()` and `copy_from_user()` can sleep |
| `lock` (spinlock)                   | `running`, `link`, `generation` | The interrupt handler uses it                     |
| `rx_lock` in `amp_net.c` (spinlock) | The network receive ring        | The NAPI poll cannot sleep                        |
| Transmit lock of the network core   | The network transmit ring       | The core already holds it in `amp_net_xmit()`     |

These locks are private to Linux. They do not protect against Zephyr. The ring
algorithm does that.

`amp_prepare()` takes all of the ring locks before it clears the control area.
Thus no thread is in a ring copy during the reset.

### 8.2 The doorbell handler

The kernel has no driver interface that gives an SGI to a module. `amp_irq_init()`
maps the SGI in the GIC interrupt domain and requests it as a per-CPU interrupt.
It enables the interrupt only on CPU0, because Linux runs there. The Zynq
UltraScale+ mailbox driver in the kernel uses the same method.

`amp_doorbell_irq()` does these steps:

1. If CPU1 runs and the link is down, examine the Zephyr state. If it is ready
   and has the same version, set the link up.
2. Set the carrier of `amp0` from `link` and `net`.
3. Wake all threads in the wait queue.
4. Schedule the network poll.

The handler does not copy data. The threads and the poll do that.

`amp_kick()` sends the doorbell to CPU1. It sends the interrupt only while
`running` is true. Thus CPU1 gets no doorbell from the pipe before
`amp_prepare()` or after `amp_stop()`.

### 8.3 The character device

`amp_read()` gives the bytes that are available and does not wait for more. It
copies directly from the ring to the user buffer. If the data wraps, it makes
two copies.

`amp_write()` waits until all bytes are in the ring. It writes what fits, rings
if necessary, and sleeps if the ring is full. The mutex is free during the
sleep. With `O_NONBLOCK`, it returns the number of bytes that fit, or `EAGAIN`.

`amp_poll()` has one special step. If the ring has no space, it calls
`amp_ring_want_space()`. Without this request, Zephyr would not ring when it
releases space, and `poll()` would not wake for `POLLOUT`.

Only one process at a time can open the device. Two readers would each get a
random part of the stream.

### 8.4 The network interface

`amp_net_xmit()` writes one frame as one record. After each frame, it examines
the space. If a frame of the maximum size does not fit, it stops the transmit
queue and asks for space. The network stack then holds the frames, and the
driver does not drop them. The next doorbell starts the queue again.

The receive path uses NAPI, the poll interface of the Linux network stack. The
doorbell only schedules `amp_net_poll()`. The poll takes frames from the ring up
to a limit, the budget. If more frames remain, the kernel calls the poll again.
High traffic thus cannot stop other work in Linux.

## 9. The Zephyr side

### 9.1 Start

`amp_pipe_init()` runs at `POST_KERNEL` during the boot. It maps the memory and
examines the Linux side with `amp_side_ready()`. If the area is not valid, it
writes `no link` to the log and returns an error. It does not write to the
shared memory. All later calls return `-ENODEV`.

If the area is valid, it attaches the rings and enables the interrupt. After
that, it sets its state to ready and rings. This order is important: Linux can
answer immediately, so the interrupt must already operate.

Zephyr examines the Linux state only one time, at the start. It does not need
to examine it again, because Linux stops CPU1 before it prepares a new link.

### 9.2 The data channel

`doorbell_isr()` gives two semaphores: `rx_bell` for a reader and `tx_bell` for
a writer. It gives both each time, because the doorbell carries no reason. One
semaphore for both is not sufficient: a writer could take the count that a
reader needs.

`amp_pipe_read()` tries the ring first and sleeps only if the ring is empty.
`amp_pipe_write()` continues until all bytes are in the ring. A mutex for each
direction lets many threads call the functions. The mutex stays locked during
the wait. Thus the data of a different thread cannot go into the middle of a large write.

The functions have a timeout. The timeout is the limit for the full call.
`sys_timepoint_calc()` changes it into an end time, so many short waits do not
add to a longer time.

### 9.3 The network driver

`eth_amppipe` is a separate driver, because an application can use the data
channel without a network stack. It connects to the core driver through
`amp_pipe_net.h`:

| Function                | Purpose                                               |
| ----------------------- | ----------------------------------------------------- |
| `amp_pipe_net_attach()` | Gives the two network rings and connects the doorbell |
| `amp_pipe_net_enable()` | Writes `net` and rings. Linux changes the carrier.    |
| `amp_pipe_net_kick()`   | Rings the doorbell                                    |

The core driver must start first. `eth_amppipe` has the init priority 80, and
the core has 45. A `BUILD_ASSERT` checks this.

The driver has a receive thread. An interrupt handler cannot wait for a network
buffer, but a thread can. While `rx_thread()` waits up to 100 ms for a buffer,
the frames stay in the ring. If the ring becomes full, Linux stops its queue.
Thus a short lack of buffers slows Linux but loses no frame. If no buffer comes
in 100 ms, the thread drops one frame and tries the next one.

`eth_amppipe_send()` waits for space for a maximum of
`CONFIG_ETH_AMPPIPE_TX_TIMEOUT_MS` (100 ms). After that, it drops the frame. An
Ethernet driver can drop a frame, and TCP sends the data again.

## 10. Walkthroughs

The index values in walkthroughs B to E come from a test program with the real
ring functions.

### 10.1 Walkthrough A: CPU1 starts

You write `start` to `/sys/class/remoteproc/remoteproc0/state`.

![Sequence: the link starts](images/seq_link_start.drawio.svg)

**Linux prepares (steps 1 to 4).** The remoteproc core loads the ELF. CPU1 does
not run yet. The core calls `amp_prepare()`. This function sets the link down,
takes the ring locks, and clears the control area. All indexes are now 0. The
state of Zephyr is also 0 (`AMP_STATE_DOWN`), because the reset clears the full
control area. The module attaches its ring ends and sets `running`.

**CPU1 boots (steps 5 to 8).** The core resets CPU1. Zephyr sets up its MMU and
its kernel, and then calls `amp_pipe_init()`. The driver finds a valid `magic`,
the ready state, and the correct version. It attaches the other ring ends. The
indexes are 0 on the two sides, so the two ends agree. It enables SGI 15 and
writes its version and its state.

**The link comes up (steps 9 to 11).** Zephyr rings. `amp_doorbell_irq()` sees
that `running` is true and `link` is false. It examines the Zephyr side and
sets the link up. The kernel log shows `link up`. A program that waits in
`read()` wakes, finds an empty ring, and sleeps again.

**The network comes up (steps 12 to 16).** Later in the boot, `eth_amppipe`
attaches to the network rings. The Zephyr network stack enables the interface
and calls `eth_amppipe_start()`. This function sets `net` to 1 and rings. Linux
sets the carrier of `amp0` on.

### 10.2 Walkthrough B: Linux writes 100 bytes

A Zephyr thread waits in `amp_pipe_read()`. The ring is empty, and the two
indexes are `0x1000`.

![Sequence: a write and a read](images/seq_write_read.drawio.svg)

**The reader waits (steps 1 to 3).** `amp_ring_read()` finds `in - pos = 0` and
returns 0. The thread takes `rx_bell`. The count is 0, so the thread sleeps.

**Linux writes (steps 4 to 6).** The program calls `write()` with 100 bytes.
`amp_ring_space()` gives 131072 free bytes. The offset is
`0x1000 & 0x1FFFF = 0x1000`. `copy_from_user()` writes the bytes there. Zephyr
cannot see them yet, because `in` did not change. `amp_ring_commit()` does a
barrier and then writes `in = 0x1064`. This write gives the bytes to Zephyr.

**The decision (steps 7 to 10).** After a full barrier, `amp_ring_commit()`
reads `out`. The value is `0x1000`, equal to the old `in`. The ring was empty,
so the reader can be asleep. The function returns `true`, and `amp_kick()`
sends SGI 15. The `write()` call returns 100. It does not wait for the reader.

**The reader continues (steps 11 to 17).** `doorbell_isr()` gives `rx_bell`. The
thread wakes and calls `amp_ring_read()` again. Now `in - pos` is 100. The
function copies 100 bytes and writes `out = 0x1064`. It reads `want_space`,
which is 0. No producer waits, so Zephyr sends no doorbell.
`amp_pipe_read()` returns 100.

**A variation.** Linux writes 50 more bytes before the thread wakes. At this
second write, `out` is still `0x1000`, but the old `in` is `0x1064`. They are
different, so Linux does not ring. One doorbell is sufficient. The thread finds
150 bytes, and one read gets the data of the two writes.

### 10.3 Walkthrough C: the ring is full

The Zephyr application is busy and does not read. Linux wrote 131072 bytes, so
`in = 0x20000` and `out = 0`.

![Sequence: the ring is full](images/seq_ring_full.drawio.svg)

**The writer waits (steps 1 to 5).** The program writes 100 more bytes.
`amp_ring_space()` gives 0. `amp_write()` calls `amp_ring_want_space()`, which
writes `want_space = 1` and looks at `out` again. The ring is still full. The
writer releases the mutex and sleeps.

**The reader makes space (steps 6 to 11).** The application reads 8192 bytes.
`amp_ring_release()` writes `out = 0x2000` and then reads `want_space`. The
value is 1, so Zephyr rings.

**The writer continues (steps 12 to 18).** The handler wakes the writer.
`amp_ring_space()` gives 8192. The offset of `0x20000` is 0, so the new bytes go
to the start of the buffer, where Zephyr read the old bytes. The commit clears
`want_space` and writes `in = 0x20064`. It then reads `out = 0x2000`. This is
not the old `in`, so Linux does not ring. The reader still has 122980 bytes to
read.

The next read by Zephyr finds `want_space = 0` and sends no doorbell. The
interrupts stop when nobody waits.

### 10.4 Walkthrough D: a write wraps

The ring is empty, and the two indexes are `0x1FFD8`. This is 40 bytes before
the end of the buffer. Linux writes 100 bytes. The last part of the
[ring drawing](#41-two-indexes) shows the result.

1. `amp_ring_ptr()` returns the address of offset `0x1FFD8`. It also returns
   the number of bytes to the end of the buffer: 40.
2. The first copy puts bytes 0 to 39 at the end of the buffer.
3. The second copy puts bytes 40 to 99 at offset 0.
4. `amp_ring_commit()` writes `in = 0x1FFD8 + 100 = 0x2003C`.

The reader does the same two copies in the other direction. It calculates
`0x2003C - 0x1FFD8 = 100` used bytes. The index calculation has no special case
for the wrap. Only the copy has two parts.

### 10.5 Walkthrough E: a ping

You run `ping 192.168.3.2` on the Pluto. The two systems already know the MAC
addresses, so this walkthrough has no ARP frames.

![Path of a network frame](images/network_frame.drawio.svg)

**The request goes to Zephyr:**

1. The Linux IP stack finds the route `192.168.3.0/24` to `amp0`. It makes an
   Ethernet frame of 98 bytes and calls `amp_net_xmit()`.
2. The driver needs `AMP_REC_SIZE(98) = 104` bytes: 4 for the length, 98 for the
   frame, and 2 for the padding.
3. `amp_rec_start()` writes the length. `amp_ring_copy_in()` writes the frame.
   One commit of 104 bytes makes the record visible.
4. The ring was empty, so Linux rings.
5. `doorbell_isr()` calls the function that `eth_amppipe` connected.
   This function gives the semaphore of `rx_thread()`.
6. The thread gets the length from `amp_rec_len()`. It allocates a `net_pkt`,
   copies the frame, and releases the 104 bytes.
7. `net_recv_data()` gives the packet to the Zephyr network stack.

**The reply goes to Linux:**

8. The Zephyr stack makes the ICMP reply and calls `eth_amppipe_send()`.
9. The packet can have many small buffers. The driver copies them one after the
   other into one record. It then commits and rings.
10. `amp_doorbell_irq()` schedules `amp_net_poll()`.
11. The poll allocates an `skb`, copies the frame, and releases the record.
    `napi_gro_receive()` gives the frame to the Linux IP stack.
12. `ping` shows the time.

For a TCP server on Zephyr, the path is the same. For the access from a PC, see
the sections "Network" and "Network access to Zephyr" in
`docs/Yocto_overview.md` of `pluto-yocto-wks`.

### 10.6 Walkthrough F: CPU1 stops while a program reads

A Linux program waits in `read()` on an empty ring. You write `stop` to the
remoteproc `state` file.

1. The remoteproc core calls `amp_stop()` while CPU1 still runs.
2. `amp_link_down()` clears `running` and `link`, increases `generation`, and
   sets the carrier of `amp0` off. The kernel log shows `link down: CPU1 stop`.
3. The function wakes all waiting threads.
4. The program wakes in `amp_read()`. The generation of its file is old, so
   `read()` returns 0: end of file.
5. Zephyr can still ring until CPU1 stops. The handler sees that `running` is
   false and does not set the link up again.
6. The core stops CPU1.
7. The program closes the file. It opens the device again and calls `read()`.
   The new file has the current generation, so the call waits for the next
   link.

`amp_read()` examines the generation before the ring. Thus the program does not
get the bytes that were in the ring at the stop.

At the next start, walkthrough A occurs again.

## 11. Performance

The pipe has no hardware that moves data. Each byte moves because a core copies
it. This chapter shows the copies that the pipe drivers do. It does not include
the copies in the Linux and Zephyr network stacks.

### 11.1 Where the copies occur

![The memory copies of the pipe drivers](images/copies.drawio.svg)

The rule is the same for the two services: **each byte has two copies, one into
the ring and one out of the ring.** The sender does the first copy on its core,
and the receiver does the second copy on its core.

| Path                     | Copy | Core | Function                             | Copy routine                        |
| ------------------------ | ---- | ---- | ------------------------------------ | ----------------------------------- |
| Data, Linux to Zephyr    | 1    | CPU0 | `amp_write()`                        | `copy_from_user()`                  |
| Data, Linux to Zephyr    | 2    | CPU1 | `amp_pipe_read()`                    | `memcpy()` in `amp_ring_copy_out()` |
| Data, Zephyr to Linux    | 1    | CPU1 | `amp_pipe_write()`                   | `memcpy()` in `amp_ring_copy_in()`  |
| Data, Zephyr to Linux    | 2    | CPU0 | `amp_read()`                         | `copy_to_user()`                    |
| Network, Linux to Zephyr | 1    | CPU0 | `amp_net_xmit()`                     | `memcpy()` in `amp_ring_copy_in()`  |
| Network, Linux to Zephyr | 2    | CPU1 | `rx_thread()`, `copy_record()`       | `memcpy()` in `net_pkt_write()`     |
| Network, Zephyr to Linux | 1    | CPU1 | `eth_amppipe_send()`                 | `memcpy()` in `amp_ring_copy_in()`  |
| Network, Zephyr to Linux | 2    | CPU0 | `amp_net_poll()`, `amp_net_rx_one()` | `memcpy()` in `amp_ring_copy_out()` |

**One copy can have more than one part.** A copy that wraps at the end of the
ring has two parts. `eth_amppipe_send()` has one part for each network buffer of
the packet. In all cases, each byte moves one time.

**The record length.** `amp_rec_start()` and `amp_rec_len()` also use `memcpy()`
to move the 4-byte length of a record. This cost is small.

**Why the data channel has no third copy.** The Linux driver has no buffer of its
own. It copies directly between the user memory and the ring.

**Why the network driver copies the frame out of the ring.** The network stack can
keep a packet for a long time. The ring releases space only in order, so one
packet that stays in the ring would stop all packets after it. With the copy,
the ring space is free immediately.

### 11.2 The copy routines

| Core | Routine                              | Source                                                   |
| ---- | ------------------------------------ | -------------------------------------------------------- |
| CPU1 | `memcpy()`, `CONFIG_FASTMEMCPY`      | `modules/FastMemcpy`, 32 bytes in each loop              |
| CPU0 | `memcpy()`                           | Linux, `arch/arm/lib/memcpy.S`                           |
| CPU0 | `copy_from_user()`, `copy_to_user()` | Linux, `arch/arm/lib/copy_from_user.S`, `copy_to_user.S` |

The `memcpy()` of the Zephyr C library copies one byte at a time. The board thus
sets `CONFIG_FASTMEMCPY=y`. This routine does not use NEON, because Zephyr would
have to save the NEON registers at each thread switch.

The alignment has a large effect. For 8 KB blocks, the routine moves 2331 MB/s
if the two addresses are word aligned, and 1143 MB/s if the source is 1 byte
away from a word. In the data channel, a write with an odd length moves the
position of all later data. Use lengths that are multiples of 4.

### 11.3 Measured speeds

These values are from a Pluto Rev.B. 1 MB is 1,000,000 bytes. Section 11.1 of the
[board manual](../../boards/adi/pluto_cpu1/README.md#111-benchmarks) has all
values and the test conditions.

| Path                                        | C library `memcpy()` | `CONFIG_FASTMEMCPY=y` |
| ------------------------------------------- | -------------------- | --------------------- |
| Data channel, Linux to Zephyr, 64 KB writes | 197 MB/s             | 1184 MB/s             |
| Data channel, Zephyr to Linux, 8 KB writes  | 168 MB/s             | 493 MB/s              |
| Data channel, echo, each direction          | 105 MB/s             | 361 to 373 MB/s       |
| TCP, Linux to Zephyr                        | 24.8 MB/s            | 28.4 MB/s             |

The option changes only the copies on CPU1. The Linux routines stay the same.
The two columns thus show how much the CPU1 copies limit each path:

- **Data channel: very much.** The echo became more than three times faster. This
  path has little other work, so the copies set the speed.
- **TCP: only a little.** The speed increased by 15%. The CPU1 copies are thus not
  the main limit.

The two directions of the data channel have different speeds. The tests do not
show the reason.

### 11.4 The cost of a doorbell

A copy has a cost for each byte. A doorbell has a cost for each transfer: an
interrupt, a thread wake, and a thread switch. A round trip of 1 byte takes
14.5 us (mean), and it has one doorbell in each direction.

At 361 MB/s, 8 KB takes 23 us. The doorbell and the copy thus have a similar
size at approximately this length. With small writes, the fixed cost is much
larger than the copy. A test with 64-byte writes moved only 5.6 MB/s. That test
used the C library `memcpy()`.

The ring decreases this cost. While the consumer is busy, the producer sends no
doorbell (6.2), and one read can take the data of many writes.

### 11.5 Get the best speed

- Use the data channel for large quantities of data.
- Write blocks of 8 KB or more. Collect small items before the write.
- Use lengths that are multiples of 4, and buffers that are word aligned.
- Read with a large buffer. One call can then empty the ring.
- Keep `CONFIG_FASTMEMCPY=y`.

### 11.6 Copies that a change could remove

The pipe does not have these functions, and no test measured their effect:

| Change                                                        | Removes                                 | Condition                                                                                                |
| ------------------------------------------------------------- | --------------------------------------- | -------------------------------------------------------------------------------------------------------- |
| Zephyr writes its result directly into the ring, then commits | The `memcpy()` in `amp_pipe_write()`    | A new API with `amp_ring_ptr()` and `amp_ring_commit()`. The application must accept a block that wraps. |
| Zephyr uses the data in the ring, then releases it            | The `memcpy()` in `amp_pipe_read()`     | A new API with `amp_ring_ptr()` and `amp_ring_release()`. The space is not free until the release.       |
| A Linux program maps the ring with `mmap()`                   | `copy_from_user()` and `copy_to_user()` | The program must then obey the ring protocol. An error in the program can damage the indexes.            |

The first change is the most useful for a stream of radio samples. A DMA engine
that writes directly into the ring needs one more step. The DMA is coherent with
the CPU caches only through the ACP port of the Zynq. For the other ports, the
driver must do cache maintenance.

## 12. Use the pipe

### 12.1 Zephyr

Set these options in `prj.conf`. The network needs the second option and the
usual network options.

```
CONFIG_AMP_PIPE=y
CONFIG_ETH_AMPPIPE=y
```

This application sends all bytes back to Linux:

```c
#include <zephyr/kernel.h>
#include "amp_pipe.h"

int main(void)
{
	static uint8_t buf[8192];
	ssize_t len;

	for (;;) {
		len = amp_pipe_read(buf, sizeof(buf), K_FOREVER);
		if (len > 0) {
			len = amp_pipe_write(buf, len, K_FOREVER);
		}
		if (len < 0) {
			return 0;
		}
	}
}
```

For the full set of network options, see `applications/pluto_test_eth`.

| Result    | Meaning                                                               |
| --------- | --------------------------------------------------------------------- |
| `> 0`     | Number of bytes. After a timeout, a write can return less than `len`. |
| `-EAGAIN` | The timeout came before the first byte                                |
| `-ENODEV` | No link. Linux has no module, or the versions are different.          |
| `-EIO`    | The ring has an invalid index. Restart CPU1.                          |

Only threads can call these functions. An interrupt handler cannot.

### 12.2 Linux

This program sends one message and reads the same number of bytes back. The
read is in a loop, because one read can return a part of the message.

```c
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(void)
{
	char msg[] = "hello", buf[sizeof(msg)];
	size_t got = 0;
	ssize_t n;
	int fd = open("/dev/amp_pipe0", O_RDWR);

	if (fd < 0 || write(fd, msg, sizeof(msg)) != sizeof(msg)) {
		perror("amp_pipe0");
		return 1;
	}
	while (got < sizeof(buf)) {
		n = read(fd, buf + got, sizeof(buf) - got);
		if (n <= 0) {
			fprintf(stderr, "the link ended\n");
			return 1;
		}
		got += n;
	}
	printf("%s\n", buf);
	return 0;
}
```

### 12.3 Which service to use

| Need                                            | Service      |
| ----------------------------------------------- | ------------ |
| Highest speed between Linux and Zephyr          | Data channel |
| One Linux program with one stream               | Data channel |
| More than one connection, or message boundaries | Network      |
| Access from a PC                                | Network      |

Chapter 11 gives the speeds and the reason for the difference.

## 13. Behavior to know

- **The data channel keeps no message boundaries.** If your data has messages,
  send a length before each message.
- **Data stays in the ring.** If Zephyr writes and no Linux program reads, the
  ring holds the first 128 KB. The next program that opens the device gets this
  old data first. `open()` does not clear the ring.
- **A write does not wait for the reader.** A successful write means that the
  data is in the ring. It does not mean that the other side read it.
- **A stop deletes data.** Bytes that are in a ring at a CPU1 stop do not arrive.
- **The data channel has no overflow counter.** A writer waits if the ring is
  full. A program that cannot wait must use a timeout and count its own losses.
- **Zephyr sends no crash message.** If Zephyr has a fatal error, the link
  stays up in Linux. A read then waits, and a write waits when the ring is full.
- **Zephyr does not see that the Linux module is gone.** After `rmmod`, Zephyr
  writes until the ring is full and then waits. Restart CPU1 after you load the
  module again.
- **One process has the device.** A second `open()` gives `EBUSY`.

## 14. Troubleshooting

| Symptom                                                           | Cause                                                      | Action                                                          |
| ----------------------------------------------------------------- | ---------------------------------------------------------- | --------------------------------------------------------------- |
| Zephyr log: `no link`, equal ABI versions or a different magic    | The Linux module did not prepare the memory                | Load `amp_pipe`, then restart CPU1                              |
| Zephyr log: `no link`, magic `0x50504d41`, different ABI versions | The two copies of the header are different                 | Do the procedure in chapter 15                                  |
| `link` is `down` while CPU1 runs                                  | The module loaded after CPU1, or no `CONFIG_AMP_PIPE`      | Restart CPU1. Examine `prj.conf`.                               |
| `ring: index not valid. Restart CPU1.`                            | A program wrote into the shared memory                     | Restart CPU1. Look for a bad pointer in the Zephyr application. |
| `amp0` has no carrier, and the link is up                         | The Zephyr network driver does not run                     | Set `CONFIG_ETH_AMPPIPE=y`                                      |
| `open()` gives `EBUSY`                                            | A different process has the device                         | Stop that process                                               |
| `read()` gives 0                                                  | CPU1 stopped after the `open()`                            | Close the device and open it again                              |
| `read()` waits, and the link is up                                | Zephyr sends no data, or Zephyr stopped with a fatal error | Look at the Zephyr console                                      |
| The first bytes are not from this session                         | Old data in the ring (chapter 13)                          | Read and discard it, or restart CPU1                            |

## 15. Change the shared header

Two copies of `amp_pipe_shm.h` exist, because the Yocto build does not read the
Zephyr workspace. The file in this directory is the master. The copy is in
`meta-pluto-platform`, in `recipes-kernel/amp-pipe/files`.

1. Change the master.
2. If the layout or the protocol changes, increment `AMP_ABI_VERSION`.
3. Run the test `tests/amp_pipe`.
4. Copy the master to the Yocto layer.
5. In `pluto-yocto-wks`, run `scripts/check-amp-pipe-abi.sh`.
6. Build and install the Linux module and the Zephyr application.

Keep these rules for each change:

- Put no pointers in the shared memory.
- Give each shared field one writer.
- Put the fields of different writers in different 32-byte lines.
- Do not remove a full barrier because the tests pass. The QEMU test cannot
  show an error in the memory order. Do a stress test on the Pluto.
- To change the size of the area, change the two device trees and `AMP_SHM_SIZE`.
