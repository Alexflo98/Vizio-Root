# Ethernet stop requests and access ownership on MG186

Static inspection found a concrete Ethernet stop sequence, but no DMA-drain
acknowledgment. The factory code requests TX/RX stop and then **sets descriptor
CPU-ownership bits itself** before reclaiming packet buffers. Those bits cannot
subsequently serve as independent evidence that hardware finished its work.

This November 30 checkpoint inspected the archived stock kernel and matching
source. It added no implementation and ran no instruction model or TV test.
The [joined USB loader](mg186-usb-loader-integration.md) remains the current
implementation checkpoint; Ethernet is a separate remaining coverage gap.
See the [sanitized evidence](evidence/mg186-ethernet-stop-access-2026-11-30.json),
[tutorial](owner-firmware-tutorial.md) and [current handoff](owner-kernel-handoff.md).

## What the factory stop actually does

The archived `star_stop` calls `star_mac_disable` at `0xc0227f9c`. Its sequence
matches `drivers/net/ethernet/star/star.c`, rather than the separate older
`drivers/net/ethernet/star_mac/` family.

The normal stop first stops the network transmit queue and disables NAPI. It
then masks interrupts, calls TX stop followed by RX stop, acknowledges the
observed interrupt status, frees the IRQ and reclaims packet buffers. The
register portion is:

| Register relative to the bound MAC | Factory action |
| --- | --- |
| `+0x54` interrupt mask | Write `0x1ff` |
| `+0x34` TX DMA control | Read, preserve the sampled bits, OR STOP bit 1, write |
| `+0x38` RX DMA control | Read, preserve the sampled bits, OR STOP bit 1, write |
| `+0x50` interrupt status | Read and write the observed value back |

The actual control accesses contain ARM ordering barriers. Neither DMA-stop
helper polls an acknowledgment after its STOP write. Instead, each immediately
walks its descriptor ring and sets `ctrlLen[31]`, named `COWN` by the header,
wherever it was zero. These are CPU stores, not observed ownership transitions
from the DMA engine. The subsequent software stop returns zero without a
separate drain result.

The exact interrupt-mask literal also needs a narrow description: the same
header names status bits 10 and 11, outside `0x1ff`. This review does not prove
that the factory literal masks every source. It also does not establish whether
STOP self-clears or remains set, or whether a stable pointer or queue-empty
interrupt proves all bus transactions completed.

Actual initialization establishes 32 TX and 96 RX descriptors, each 16 bytes.
The RX ring starts `0x200` bytes after TX; together they occupy a `0x800`-byte
coherent allocation. Packet buffers are separately DMA-mapped. Checked ring
geometry could support a bounded observation, but would not establish packet
ownership or safe reuse of the underlying RAM.

## Why suspend and power-ready are insufficient

Wake-on-LAN suspend takes a different branch: it disables NAPI and interrupt
handling, configures wake logic and changes clock selection without calling
either DMA-stop helper. The non-WOL branch calls normal MAC disable when opened
and then performs power sequencing. A generic “suspended” or “closed” flag is
therefore not a complete stop or safe-register-access predicate.

`StarNICPdSet(true)` separately requests NIC power-down through MAC configuration
bit 31 and polls bit 29, named `NIC_PD_READY`. It writes back the observed ready
bit using the driver's clear convention. This bounded factory poll can perform
10,001 reads, reports timeout only through logging and returns no failure status.
It is not called by `star_mac_disable`. **NIC power-ready is not a DMA-drain
acknowledgment.** The separate MTCMOS power-chain acknowledgments likewise do
not supply that missing contract.

## The asynchronous-resume ownership gap

The actual `star_resume` creates and wakes `star_resume_thread`, then returns
without joining it. That worker changes clocks and power, initializes hardware,
calls PHY hooks and may re-enable the MAC. Its body does not acquire the device
mutex or PM mutex. Acquiring those locks later does not by itself prove that an
already scheduled worker finished.

The global resume-task pointer remains stored after normal worker exit. It is
also overwritten by each new creation attempt, so it may hide an older worker.
It is not a completion token or an approved pointer to dereference after an
arbitrary delay. The software `opened` flag supplies no replacement completion proof.
Normal transmit and NAPI paths can also resume DMA outside the private spinlock,
so that lock alone is not whole-controller exclusion.

A subsequent static follow-up identifies a scoped synchronization design:
retain all matching worker tasks during a bounded RCU scan, inspect their
platform-device argument with the task lock protecting the live kthread state,
then wait without cancelling them. Both PM ownership and the actual Star device
mutex must remain held: stock delayed resume can bypass the PM mutex. Observe
driver-body exit for every match; do not join only the latest pointer or use a
task name as identity. IRQ and raw proc-register writers remain outside this
worker gate. No adapter or hardware access is implemented by that follow-up.

Terminal CPU exclusion and interrupt masking can prevent ordinary CPU rearm,
but cannot make an interrupted power transition safe or prove bus drain. The
original stop routine cannot simply be called from that terminal context: it
contains a sleeping NAPI wait, IRQ management, DMA callbacks and buffer freeing.

## Smallest supported next step

The [portable worker-completion core](mg186-star-worker-gate.md) now implements
the bounded policy with synthetic callbacks and actual-object tests. The
subsequent [Linux binding](mg186-star-linux-binding.md) now acquires the real
metadata lifetimes and implements that worker phase. It fences creation, covers
matching workers with retained task lifetimes and waits without cancelling them.
Its result establishes driver-body completion only and becomes invalid once
either ownership fence is dropped. Controller mapping/access conditions and
DMA completion or buffer-retention protection remain the next contract work;
the metadata binding does not establish them.

A bounded, one-shot **stop-request and raw-observation** core can reproduce the
register sequence while retaining all descriptors and packet buffers. It should
record partial reads, write attempts and the first failure, use an absolute
deadline, and offer a `REQUESTS_ISSUED` result rather than `HALTED` or `DRAINED`.
Any uncertain write leaves ownership retained without retry or rollback.
Omitting the factory descriptor stores and reclamation must remain explicit.

That [portable request core](mg186-star-stop-request.md) is now implemented and
host-tested separately. It refuses sampled START/RESUME command bits before the
associated STOP write, and refuses all-ones samples. These are conservative new
admission rules; the factory supplies no documented action-bit self-clear or
priority semantics. Partial attempts remain recorded even when a later channel
is refused. No native MAC adapter or hardware drain proof follows.

A subsequent 13-function static review also confirms that `opened` records an
earlier successful normal open but stays true through suspend, while the resume
worker discards the enable result. Administrative running state is not a current
hardware initialization token. Factory probe reads the MAC address before full
initialization and thus relies on platform accessibility. Device/netdev lifetime
references do not freeze packet-buffer ownership: TX completion and NAPI can
unmap/free/replenish buffers while those references exist. Any inventory must
follow complete terminal writer exclusion and still needs its own DMA coverage
and old-RAM protection contract. Exact evidence is linked from the new core doc.

Real register access still needs a bound platform/net-device lifetime, exact
runtime mapping/resource checks and a resolved prior-resume/access gate. Safe
RAM reuse additionally needs a hardware-backed completion or isolation contract.
Neither was established by this static checkpoint.

The matching header also identifies MAC `+0x2c` bit 1 as a candidate idle/RX-clock
observation. Its meaning for outstanding DMA is unverified; the identified
stock read tests the separate ASIC/FPGA bit. Candidate external power/reset
predicates likewise cannot prove that the full MAC initialization sequence or
its timing completed. These leads remain separate from a validated access gate.

## Compiled ABI checkpoint

A subsequent compile-only probe checks the matched Star headers and generic
kernel services before implementing that gate. Two GCC 4.8.5 ARM objects emit
111 constants: 47 agree with independently anchored stock instructions, while
64 remain source-family observations. The grounded subset includes the 320-byte
Star private allocation, `netdev_priv` offset `0x480`, task reference count
`0x08`, exit state `0x2f0`, `vfork_done` `0x378` and task lock `0x510`.
Task-list and stack-pointer offsets were observations in that sealed probe;
the subsequent [task-geometry evidence](mg186-star-worker-gate.md#grounding-the-next-linux-adapter)
independently grounds them without modifying the earlier archive.

All 11 imports from the compiled service wrappers match the archived export
target/name pairs. Their instructions expose actual RCU traversal, task-reference
operations, nonblocking task locking, error-preserving reads and RTNL services.
The traversal probe only counts a capped walk: it does not establish scan
completeness and must not be used as the proposed gate. No wrapper executed.
The prepared configuration retains its six documented differences from stock;
15 protected build inputs remained unchanged.

The resume worker's parameter happens to be named `star_pdev`. Matching source
and archived entry instructions confirm that its initial ownership lookup uses
that passed argument, not the similarly named file-scope variable. This supports
the scoped task-data match; it does not prove singleton inventory or cover other
hardware writers. The linked evidence records the sealed compile archive.

The private archive preserves 15 function spans and four source-file identities;
all 11 original extraction files remain unchanged. Its manifest and review
digests are recorded in the linked public evidence. No proprietary instruction
dump, firmware payload, owner path or device identifier is included here.
