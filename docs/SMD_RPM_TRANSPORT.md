# PBAM00 SMD/RPM transport contract

Status: protocol/resource audit, not a running RPM transport. Real touch
acceptance and GPU execution remain unverified. The current `gpu smem` command
captures allocator metadata only; it does not read a channel table or FIFO.

## Sources and resource identity

Protocol source is `peiyuesheng666/android_kernel_OPPO_A5` commit
`1861890f9c72331083302571733c2c8e1e6d4985`, with clean source files:

- `drivers/soc/qcom/smem.c`, `qcom_smem_get()` (line 684).
- `drivers/rpmsg/qcom_smd.c`, the structure definitions, allocation scanner,
  `qcom_smd_create_channel()`, reset/open/send and notification functions.

The archived PBAM00 Recovery runtime FDT SHA256 is
`d85ccdcbd5b713283a70ba66407eb9e6c788fb4b07060510978bb16cc094504b`.
Under `/soc/qcom,smem@86300000/qcom,smd-rpm` it declares edge 15,
IRQ offset 0, mask 1 and interrupt `<0 168 1>` (GIC INTID 200).
The parent's `irq-reg-base` resource is `0x0b011008/4`; the matching pinned
legacy-edge implementation writes mask 1 to that word to notify RPM, without
reading or modifying neighboring bits. These are resource declarations, not
proof that an XNU interrupt handler owns INTID 200 or that any notification
has succeeded. Do not substitute another SoC's APCS mailbox.

`/soc/qcom,rpm-smd` declares `rpm_requests`, edge 15. SMEM item IDs 18/342
are historical observations, never fixed channel identity. Discover both
allocation tables (13/266), select exact NUL-terminated `rpm_requests` on packet
edge 15 and resolve the info/FIFO items from its CID. Reject duplicates,
unsupported formats, overlaps, bounds errors and unavailable allocated tables.

## Publication and diagnostic capture

`qcom_smem_get()` takes S:3 while looking up allocator entries, then releases
it before returning the item pointer. The scanner accesses the channel table
after that release. Thus the allocator lock does not establish a transaction
covering the SMD table or channel-info fields. The remote processor publishes
channel entries and signals the APPS edge; the source describes channels as
persistent allocations whose state changes rather than deallocation.

A bounded diagnostic can take allocator snapshots, map only validated table
and info ranges read-only, and compare separated samples with device ordering
barriers and a second allocator lookup. Differences must invalidate its result.
Identical samples are only repeatable observations: they cannot exclude ABA,
prove a coherent remote transaction or grant ownership. No FIFO data needs to
be mapped/read for this diagnostic. Never log arbitrary shared-memory contents.
The snapshots belong on resident heap storage, not the kernel thread stack;
page-rounded mappings must stay inside verified resources and outside XNU RAM.

The explicit `gpu smd` command now uses the same `PbamSmem11Xnu` object/local
S:3 gate as `gpu smem`. Its heap scratch holds two allocator headers, two
samples of each allocated table and two info-pair samples. It resolves the
actual channel CID, compares metadata and allocator spans, and reports only
validated geometry and state/flag/index metadata. It never maps/reads the FIFO,
changes channel state or sends a notification. All temporary metadata mappings
are RO/uncached and released on every exit. An unexpected mapping failure
blocks further discovery mapping attempts until reboot. Busy/changing/invalid
input clears the output; `repeatable_observation` explicitly leaves ownership
unproven. Both commands revalidate the ADT contract before using the shared
object. No periodic capture or automatic caller was added.

## One APPS owner and explicit handshake

All APPS S:3 use shares the existing USB owner's local gate. All future RPM
clients (GPU, clocks, Wi-Fi, regulators) must share one channel/exchange owner,
message-ID namespace and serialization mechanism, rather than opening private
instances. An inherited APPS lock is never reset. An inherited `OPENED` channel
is not evidence that this owner performed the handshake or drained old replies.

The pinned Linux `qcom_smd_create_channel()` calls reset: it changes TX state,
flags, TX head and RX tail, then notifies the remote. It is a mutating operation,
not read-only discovery, and must not be invoked by a metadata command. Opening
uses CLOSED -> OPENING -> OPENED with bounded remote-state observation and
notifications. A future owner must establish exclusive APPS use, reconcile
inherited state/old messages, and implement this transition before accepting
power clients. Do not clear all SMEM, reset RPM, or overwrite remote-owned
indices as a shortcut. Treat reset/timeout as loss of the exchange and reconcile
supply state before further requests.

## Packet transport and supply success

Byte-flag info pairs are 40 bytes, word-flag pairs 88 bytes. A direction has
state, eight flags, tail, head; tail/head offsets are 12/16 or 36/40. Each packet
has a 20-byte little-endian header; its first word is payload length. Each FIFO
half has power-of-two geometry. Head/tail ownership, wrap, ring capacity
(including the header and the reserved empty slot), word alignment and local
serialization must all be checked. Publish payload/index/flags with device
ordering before notification; observe remote publication before consuming.
Do not assume a single head read guarantees a full packet.

The existing `PbamRpmV0Exchange` and S2 vote policy are codecs/state only. Connect
them to the actual owned SMD send/receive path; only a validated ACK matching
the pending ID can establish a successful supply vote. Stale replies, malformed
lengths, remote closure, notification errors and timeouts must never be promoted
to successful power-up or silently retried. Supply ACKs still do not prove GDSC,
clock, authenticated PAS13, SMMU, GPU completion or hardware 3D operation.

## Bounded packet owner implementation (not yet a hardware backend)

`PbamSmdPacketChannel.h` implements one noncopyable serialized owner, explicit
CLOSED -> OPENING -> OPENED notification/observation, bounded opening timeout,
and send/receive of RPM payloads up to 252 bytes. After reconciliation it
initializes only APPS-owned signal flags, never indices or remote state, and
acknowledges observed RX state flags. It supplies exact byte/word
info offsets and field widths, a 20-byte little-endian packet header, reserved
empty-slot capacity, wrapped FIFO transfers, and device-ordering callbacks.
The resident owner's expected TX head and RX tail detect another local writer;
remote closure/reset, malformed publication, I/O or notification failure faults
the owner without automatic retry. No caller output is released after a failed
receive notification. Publication alone is never an RPM ACK or supply success.

A backend must provide a persistent reconciled exclusive lease and a shared
local gate. An inherited OPENED channel or nonzero/drain-incomplete indices are
rejected, not reset by this class. Recovery must retain the lease and reconcile
channel/old replies/uncertain power state; constructing another owner is not
recovery. `claimReconciled()` is an integration obligation, not proof obtained
from repeatable metadata. The backend must use verified uncached mappings,
exact-width flag accesses, aligned word FIFO I/O even for an unaligned caller
buffer, device barriers, and the actual owned edge notification/interrupt.
There is no physical-address backend, IRQ handler, automatic caller, periodic
poller, RPM supply client or GPU execution claim in this implementation.

RX peeks a whole bounded packet before advancing tail. Partial headers/bodies
leave RX tail and caller output unchanged; because admitted packets are
strictly smaller than the ring, the remote can publish the entire bounded
packet without relying on early header consumption. This is intentionally not
an implementation of the reference driver's extended/streaming large packets.
The opaque trailing 16 header bytes are not interpreted as RPM payload.
`test_smd_packet_channel.py` runs the production owner under host ASan/UBSan;
its fake backend exercises both layouts, wrap/capacity/partial publication,
handshake/ownership failure, each fallible I/O point, and delivery to the real
`PbamRpmV0Exchange` with stale-ID and matching-ACK boundaries. These tests do
not establish real remote publication, ownership, electrical or GPU behavior.

## Serialized production RPM request service (not active on a phone)

`PbamRpmChannel.h` connects the production `PbamSmdPacketChannel` and
`PbamRpmV0Exchange` with one noncopyable service and message-ID namespace.
Its service gate is distinct from the backend's short device-I/O gate and spans
ID allocation plus the sole send. Integrators must retain exactly one service
for all RPM clients and keep the reconciled backend lease alive across faults.

The packet must already be opened by its actual exclusive owner; configuring
the service neither proves ownership nor sends a request. Configuration returns
`Ok`, a sent request returns `Pending`, and only a complete matching reply
returns `Ack`. `RemoteError` carries a valid matching ACK but rejects the vote.
Each explicit poll performs at most one receive. Stale replies cannot complete
a request; timeout/clock regression wins before another packet access.
Malformed packets, remote closure, send/receive/notification failures and ID
exhaustion fault the service without implicit resubmission or recovery.
Snapshot accessors require the same service serialization and lifetime rules.

Host ASan/UBSan tests exercise both real packet layouts with simulated remote
I/O, 1,024 serialized requests, stale/matching/rejected ACKs and all fallible
send/receive I/O points. The actual XNU PBAM00 ARM64 headers/flags also compile
the service as an object. These are not evidence of a phone channel, supply
ACK, GDSC, GPU execution or hardware 3D. There is no concrete notification
broker, owned IRQ200 handler, reconciled physical backend, automatic supply
client or new linked/packaged kernel. The existing audited v381 candidate is
unchanged and remains pending a fresh attended phone test.

## Exact-width mapped-access adapter (not mapped on a phone)

`PbamSmdMappedIo.h` bridges the packet owner to caller-supplied uncached
logical views. It rejects bad alignment, pointer arithmetic, overlapping views,
invalid info/FIFO sizes and aliasing caller buffers before access. Byte flags
use byte loads/stores; state/indices and word-layout flags use single 32-bit
loads/stores. Word FIFO transfers assemble/disassemble unaligned caller buffers
without unaligned device accesses. It refuses writes to remote-owned fields,
invalid signals/indices and access outside an entered local gate with a retained
exclusive owner identity. Notification is exactly one mask-1 word store, not RMW.
Ordering is delegated to the real authority's device barriers.

The abstract authority must implement a persistent, reconciled APPS lease and
the shared local gate. A claim response without retained identity is rejected;
revocation blocks accesses. Claim issuance must be one-shot across backend
lifetimes, including a replacement at the same address (ABA); pointer equality
alone is not enough. Destruction neither clears channel state nor releases
the lease. Host fake authority tests exercise these obligations, not establish
real ownership. Numeric virtual-view validation is not physical-page resource,
RAM-alias, cache-policy or residency validation. No mapping factory, concrete
hardware authority, IRQ registration, remote reconciliation, automatic caller,
power vote or GPU execution was added. This adapter must not be wired to the
existing metadata-only commands or used to bypass their mapping failure gate.

## XNU physical mapping factory (not active on a phone)

`PbamSmdMappedXnu.h` now creates retained physical descriptors and unique,
uncached XNU mappings for the validated dynamic info/FIFO allocations and the
RPM notification word. It re-reads the explicit opt-in ADT contract, checks CID,
item identity, logical geometry, entire CPU-page containment and XNU RAM aliases,
and coalesces shared/adjacent pages within the same SMEM resource. Returned maps
must have exact length, physical/contiguous coverage, aligned non-overlapping
virtual ranges and the requested unique/non-read-only/inhibited-cache options.
Partial failures release maps/descriptors in reverse order; create is one-shot
and diagnostics remain after teardown. No mapped contents are read or written
while creating/destroying the factory.

The four-byte notification DT declaration does **not** establish authority over
its CPU page. The actual notification/IRQ owner must supply an independently
verified containing aperture and a persistent one-shot permit for all requested
pages, reject existing incompatible aliases, and validate current allocations.
A rounded address or host fake cannot satisfy this integration requirement.
The factory does not release/reissue this permit or a channel lease, even on
fault/destruction. Its adapter bridge checks the live permit on every operation,
including through a cached adapter pointer; creation makes no channel claim.
The owner must quiesce all packet clients before destroying the factory.

Host fake-IOKit tests exercise 4/16 KiB geometry, coalescing, dynamic item formats,
map/descriptor/physical/virtual/contiguous/cache failures, stale-permit revocation
and same-address replacement rejection. These are not physical mappings on a
phone. There is still no concrete hardware authority, verified notification
aperture, owned IRQ handler, reconciled remote channel or GPU supply/execution
proof. Existing metadata-only commands and the audited v380 image remain
unchanged; this factory is not an alternate path around their mapping failure.

## Existing v380 hardware-test runner gate

The single-boot Windows runner now selects the already-audited corrected v380,
uses v379's fresh Recovery baseline, and keeps its existing attendance, exact
PBAM00 identity, pstore archival, duplicate-candidate and exclusive COM gates.
`phone_candidate.py` checks the local boot hash and both pinned final audit files,
including compiled enabled hooks, ADT/IPC evidence and preserved CPU root code.
It does not rebuild, copy an audit into a new pretend result, or read back a
partition. The superseded failed v380 image is not admitted. Firmware upload
remains restricted to the audited v377 protocol. v380 uses the existing real
SEC trace capture and reports IPC receive/copyout and SMEM mapping-stage purpose;
none of those counters establish UI consumption. Host runner-gate tests cannot
establish attendance, actual USB behavior, touch acceptance or device execution.

## Validation boundary

Keep raw host and phone output and register every attempt with `report.py`.
Synthetic and IOKit mock tests can verify bounds/ordering/lifetime logic but
cannot establish remote publication, electrical behavior or hardware ownership.
No candidate is tested until it is run on the identified, attended PBAM00 under
the existing pstore/watchdog/security-chain constraints. No image, partition or
pixel readback verification is permitted.

## Current PE SGI classification fix and shared notification blockers

The current `drivers/pbam00/pexpert/arm/pbam00_irq/xnu_irq_adapter.inc`
previously checked only `event.intid == 0` after `PbamGicDispatchOne()`. The core
zeros this diagnostic event before checking GICC control or acquiring IAR.
Disabled/split-mode or IAR failure therefore has no acquired interrupt token,
but could enter `cpu_signal_handler()` as if it were SGI0; EOIR failure for a
real SGI0 also cannot be promoted to a completed dispatch. Require both
`PBAM_GIC_UNHANDLED` and INTID0. The existing successful-SGI EOI ordering,
timer service, SMP setup and all controller configuration remain unchanged.
This does not implement RPM SPI dispatch or cure its unhandled-source policy.

`tests/pbam00/test_xnu_sgi_dispatch.py` compiles the entire current production
PE adapter/core against array-backed registers. Host-only translation replaces
11 ARM assembly statements and two Mach-O section names; no C dispatch branch
is replaced. The old condition fails a no-EOI SGI assertion. The corrected
condition passes 65,608 cases across eight simulated CPU contexts, all 1024
INTIDs and eight source-bit combinations, disabled/split controls, special
acknowledgements, timer callback failure and absent installation/mapping.
The actual PBAM00 XNU PE translation unit also compiles as an ARM64 object with
its generated configuration and real headers. Neither test proves hardware
interrupt delivery, eight-core stability or a phone touch/GPU fix. No new
kernel link, candidate or phone operation was performed; audited v380 bytes
and the protected v369 baseline remain unchanged.

The existing Recovery FDT declares only the notification word at
`0x0b011008/4`. That same word is referenced by SMD, SMP2P, MPM and WCNSS;
`0x0b011050/8` in its CPU page is a CPU-clock mux resource. The GIC declaration
covers `0x0b000000/0x1000` and `0x0b002000/0x1000`, not the notification page.
Thus neither rounding the word nor borrowing GIC mappings proves an exclusive
notification aperture. A real shared notification/mapping broker must preserve
other users' resources and independently establish page/cache policy, per-edge
mask ownership and IRQ routing before approving the factory. Do not enable
INTID200 with the current timer-only dispatcher.

The fixed OPPO `qcom_smd.c` reference still has SHA256
`ef432fa081cd10a3fc8281846d3eda8a046128c35b4caa864bef3273a2954d37`:
its legacy path maps the validated word and requests a rising-edge handler.
Queries for msm8953/sdm450 DTS and an old binding path at that fixed OPPO commit
returned HTTP404, not board evidence. In particular the previously saved
`sfpb-source-tree-latest` tree is a LineageOS Xiaomi tree, not this OPPO commit;
its DTS filenames must not be substituted as PBAM00 primary-source authority.
The raw local audit is `out/live/rpm-notification-resource-audit.path`.

## Explicit owned-SPI dispatch core (not routed on a phone)

`PbamGicDispatchOwnedOne()` accepts one retained immutable SPI registration.
An invalid registration is rejected before controller/IAR access. Only the
exact registered SPI calls its bounded nonblocking service, once, before EOI.
A service failure stays `PBAM_GIC_SPI_FAILED`; EOI failure is never success
or retried. Special acknowledgements never call the source or write EOI.
The existing `PbamGicDispatchOne()` remains the timer/SGI-only entry point,
preserving old result numbers and the current PE adapter's behavior.

Host ASan/UBSan tests pass 16,408 core cases, including all 1,024 INTIDs and
eight IAR source-bit combinations, service/EOI failures and old-path comparison.
The entire current production PE adapter passes 65,608 synthetic cases with
the new core, and the real XNU PBAM00 PE translation unit compiles as an ARM64
object. None of these checks establishes interrupt ownership or phone delivery.

No adapter registration, IRQ200 enable/routing, notification-page broker or
physical channel reconciliation is implemented by this change. The current
adapter still uses the legacy entry point. Before connecting an owner, it must
also gain explicit all-CPU failure handling for acquired-but-unserviced sources;
its existing secondary-CPU early return is not a safe unknown-SPI policy.
A registration object or a successful EOI is not proof of resource authority,
a remote ACK, supply success or GPU execution. The audited v381 boot image
has not changed or been tested on the phone.


## Reserved SMEM pages in the physical SMD factory

The v380 phone recorded the coarse RAM envelope `0x20204000+0xde000000`,
which includes the board's primary SMEM reservation. Metadata mappings already
use the core `pbam_smem_reserved_pages(start, length)` proof; the physical SMD
factory now uses that same proof for its info/FIFO CPU pages rather than
rejecting them solely because they intersect that envelope. The exception is
restricted to complete pages inside `0x86300000..0x86400000`. Auxiliary SMEM,
notification pages and real RAM do not obtain this exception.

The core proof is checked before approval and again before each mapping,
including a coalesced range. Revocation fails closed and retires all maps made
so far; neither the mapping permit nor the remote channel lease is reissued.
This proves only the core's reservation/absence of VM and linear aliases,
not remote ownership, publication, compatible existing device aliases or a
notification aperture.

The unchanged factory failed the synthetic v380-envelope comparison despite
a positive simulated core proof. The corrected factory passes 162 host
fake-IOKit cases, 11 combined regression tests and compilation as an object
against the real XNU ARM64 headers. Raw evidence is retained in
`out/test-logs/smd-reserved-pages-20261231T0221/`.
Commit `9d5fd7da6d74ef418e66186fe919a252e7f21d1d` is source/object validation
only: it is not linked, packaged or flashed. The audited v381 candidate bytes
remain unchanged, with zero phone attempts; GPU execution remains unverified.


## All-CPU fail-stop before physical RPM IRQ integration

The current PE adapter now handles dispatch failure before the secondary-CPU
early return. Only a successfully EOI-completed SGI0 (handled by the existing
IPI path), a serviced virtual timer and a special no-token acknowledgement
can return normally. Unknown active sources and dispatch/timer/EOI failures
terminate through XNU panic on every CPU, with CPU/result/INTID/raw-IAR/timer
diagnostics. The core remains responsible for its sole EOI attempt; the
adapter does not retry EOI, reset/mask sources or alter controller policy.

The original adapter fails the new host comparison. The complete production
adapter/core passes 65,608 ASan/UBSan cases across eight simulated CPU contexts;
the owned-SPI core still passes 16,408 cases. The real PBAM00 XNU PE translation
unit also compiles as an ARM64 object. Evidence is retained under the path
recorded in `out/live/gpu-irq-all-cpu-evidence.path`. These are not real IRQ
delivery, panic recovery, eight-core stability or GPU execution evidence.
At the object-test checkpoint, commit
`c04a0daab6cbe05c1c96fcc9a32484070605c8e8` was not linked or packaged.
The production raw-link result below supersedes only that core/PE linkage
boundary; it does not establish any physical IRQ ownership or delivery.
The current adapter still uses the timer/SGI-only entry point: it does not own
or enable IRQ200.

### Existing CPU-clock alias is a concrete broker integration dependency

The staged production `iokit/Kernel/IOCPU.cpp`, in
`pbam_smp_boot_thread()`, already calls
`ml_io_map(0x0b011000, 0x1000)` for the Cluster-1 clock mux and accesses
offsets `0x50/0x54`. This is the very CPU page containing the RPM notification
word `0x0b011008/4`, not merely a hypothetical conflicting resource. The
audited Recovery FDT independently declares the mux at `0x0b011050/8`.
The core `ml_io_map()` path uses `VM_WIMG_IO`; a future unique
IOMemoryDescriptor notification map must not ignore that retained alias.

A real shared broker must integrate/adopt this existing CPU-clock mapping and
preserve the mux operations, rather than treating the four-byte notification
word as an exclusive page or supplying a newly rounded aperture. The USB
console's generic `mmio` command can also create a permanent `ml_io_map()`
alias, so it must share or deny the broker page once that integration exists.
The current v381 monitor sends no such generic MMIO command. This source
audit does not establish the live mapping's VA, cache/alias state, IRQ/edge
ownership or a reconciled channel lease, and it does not authorize a store.


## Shared APCC core map and borrowed SMD notification view

Core patch `0003-apcs-shared-device-map.patch` (commit
`d9a85672aaa5f5cfb4d26634041ab4bbdd376ec9`) routes all PBAM00
`io_map()` requests touching `0x0b011000..0x0b012000` through one permanent
Device mapping. Thus the existing IOCPU Cluster-1 mux and the console's
`ml_io_map()` path can reuse the same VA without a second allocation.
The complete CPU-page footprint is checked: crossing, zero/overflowing,
16 KiB padding, write-combined, non-default-protection and unmappable requests
are rejected. Other boards and unrelated MMIO retain the original mapping path.

The first caller executes the original core allocation/pmap path, then publishes
its VA with release/acquire ordering. A concurrent/reentrant caller returns
unavailable rather than waiting or creating an alias. A failed allocation/VA
geometry permanently faults the attempt. Ready mappings survive the early-VM
transition and are not released. `pbam_apcs_shared_mapping()` only inspects
this core mapper's retained VA/length; it never allocates, accesses registers,
grants an edge lease or proves absence of firmware, direct-pmap or
IOMemoryDescriptor aliases.

The SMD factory (commit `36e7a1a0913cef73796285b9c4e3893d383ad1cf`)
now requires that existing core mapping and **does not create a notification
descriptor/map**. It retains the real authority's aperture/mapping-permit
requirements, verifies the borrowed 4 KiB view before approval and through
mapping/access, and rejects an absent, malformed, changed or revoked broker
view without falling back to a second alias. Temporary info/FIFO mappings
remain uniquely uncached and are retired on failure. The borrowed core VA is
never released/unmapped by the factory. A 16 KiB notification footprint is
rejected rather than borrowing unproved neighboring pages; the actual PBAM00
ARM64 configuration uses `ARM_PGSHIFT=12`.

The old core fails the shared-VA comparison; the new complete production
helper/io_map C passes 10,571 host cases plus non-PBAM behavior checks.
The old factory fails the absent-broker comparison; the corrected factory
passes 87 host fake-IOKit cases, with the previous 16 KiB-success cases now
explicitly inapplicable. Existing mapped-I/O regression passes independently.
Both the complete core io_map translation unit and the factory compile against
real XNU ARM64 headers. Fourteen sync-gate tests and the actual staged-core
patch-plan check pass. Original setup/compile failures and corrected reruns are
retained under the path in `out/live/gpu-apcs-shared-map-evidence.path`.

These changes are not a running RPM transport or GPU execution proof.
A real per-edge/IRQ owner, persistent reconciled SMD lease, bounded source
acknowledgement and physical matching RPM S2 ACK are still required.
No reset, notify, supply vote, IRQ200 enable, firmware authentication or GPU
submission is performed by mapping creation. The existing audited v381 image
is unchanged and has zero phone attempts; a new attended physical test remains
required. No image/partition/pixel readback is permitted.


## Production raw linkage and packet-head acknowledgement (2026-12-31)

The staged production tree was actually rebuilt at source HEAD
`1ca7552d2edcfaf183e23c4a82b5931140a6f3f3`. The full raw XNU link completed
at 02:50:14 UTC with return code zero, after recompiling the PE adapter and
`io_map.c`. Its retained symbol table contains `PbamGicDispatchOwnedOne`,
`pbam_apcs_shared_mapping` and `pbam_smem_reserved_pages`.
Evidence: `out/test-logs/gpu-core-production-link-20261231T0252/`,
including `build.stdout`, `build.stderr` and `raw-nm.stdout`.
Existing dsymutil warnings remain in the original output. Directory labels
are not execution timestamps.

Only these linked core/PE paths have this stronger production evidence.
The mapped factory and RPM service still lack a real caller; no reconciled
physical channel lease or bounded whole-edge acknowledgement exists.
No IRQ200 route/enable, RPM S2 ACK, PAS13 authentication, SMMU setup or GPU
submission/completion has been demonstrated. The raw file was not prelinked
or packaged, and the admitted v381 image remains byte-identical and unflashed.

Packet-owner commit `445ee2632edd2d69180a8ae9e965507860839b7d` moves
the RX `fHEAD` acknowledgement before the remote-head snapshot and removes
the late clear after copying. The old order could erase a new remote packet's
indication arriving during the copy; partial packets also left an already
observed indication uncleared. This ordering follows
`qcom_smd_channel_intr()` in the fixed OPPO source
`1861890f9c72331083302571733c2c8e1e6d4985`.
It keeps the persistent reconciled-owner gate, exact flag widths, bounded
single-packet receive, untouched partial RX tail/output and no automatic retries.

The original owner fails the new fake-remote race comparison. The correction
passes 157,634 packet assertions and 57 injected I/O-failure points; mapped
I/O, physical-mapping factory and RPM service regressions also pass.
The actual packet methods compile against the real XNU ARM64 headers.
Evidence is recorded in `out/live/gpu-smd-head-ack-evidence.path`.
This packet correction is not included in the earlier raw-link result or v381.
These tests are host/synthetic-remote and ARM64-object tests, not phone tests,
not proof of acknowledging every source on RPM edge15, and not permission
to enable IRQ200 or claim GPU/hardware-3D success.
