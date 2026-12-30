# PBAM00 XNU Drivers & Board Headers

This directory contains the current board files layered over the restored XNU `8792.81.2` (`19c3b8c28c31cb8130e034cfb5df6bf9ba342d90`) tree, including fixes made after v369.

The immutable [`v369 patch`](../../patches/xnu/0001-pbam00-xnu-8792-v369.patch) restores the recovery baseline, including the original 32 added and 102 modified XNU files. Restore it with `scripts/restore_xnu_v369.sh`. For a later candidate, review local board edits and apply this tracked overlay before building:

```bash
python3 scripts/pbam00/sync_sources.py --apply /root/pbam00-build/ios16-board-live-v1
python3 scripts/pbam00/sync_sources.py /root/pbam00-build/ios16-board-live-v1
```

`rebuild.py` requires a matching overlay when `PBAM_VERSION_TAG` is set to a value other than `v369`. Its check does not overwrite local edits. The v369 restoration path and patch hash remain unchanged. Overlay verification alone does not prove a kernel build or phone boot.

Key components:
- `iokit/Kernel/PbamMobileFramebuffer.cpp` — Framebuffer presentation, MDSS GOP bridge, `[MFBCALL]` & `[VBL]` diagnostics
- `iokit/Kernel/PbamTouchHidDevice.cpp`, `PbamTouchI2c.cpp`, `PbamTouchHidBindings.s`, `OriginalHidDeviceABI.h` — `i2c@78b7000` (`sec-s6d7at0@48`) touch driver and `IOHIDDevice` bridge
- `iokit/Kernel/PbamUsbSerial.cpp` — DWC3 (`ssusb@7000000`) + QUSB (`qusb@79000`) R/W USB CDC-ACM debug console (`COM29`)
- `iokit/Kernel/PbamEmmcBlockDevice.cpp`, `PbamEmmcBlockDeviceBindings.s`, `OriginalBlockStorageABI.h` — eMMC block device backing iOS root / userdata
- `iokit/Kernel/PbamSoftwareAES.cpp`, `PbamSoftwareAESBindings.s`, `OriginalAESABI.h` — Software AES-CBC acceleration
- `iokit/Kernel/PbamKeyStore.cpp`, `NativeKeyStore*.h/.cpp` — AppleKeyStore state and keybag compatibility
- `iokit/Kernel/PbamAMFI.cpp` — Minimal AMFI compatibility shim
- `pexpert/arm/pbam00_irq/*`, `pexpert/pexpert/arm64/PBAM00.h`, `config/MASTER.arm64.pbam00` — SDM450 GICv2 / timer / 8× Cortex-A53 SMP configuration
- `bsd/kern/pbam_*.h` — Early console, HFS/Data helpers, and SDHCI probe helpers

`PbamAdrenoPageTables.h` builds isolated 39-bit / 4 KiB SMMUv2 stage-1 tables for GPU bootstrap buffers. Firmware mappings are read-only; ring/result mappings may be writable; all leaves are execute-never and use MAIR index 0 = normal noncacheable. Range failures are atomic and table storage cannot be mapped as a device buffer. The supplied table memory must be pinned and physically contiguous. The owner must still verify hardware capabilities, clean caches, configure TCR/TCR2 and the nonsecure context, route streams and synchronize TLBs. The explicit `gpu stage` console command can invoke this builder for CPU-only preparation, but no current boot path enables a GPU; host synthetic walks do not establish hardware translation or rendering.

`PbamAdrenoDma.h` prepares small, pinned, physically contiguous bootstrap buffers with the actual XNU `IOBufferMemoryDescriptor` API, without a system mapper. It strips ordinary PM4/PFP file headers, builds isolated RO firmware / RW ring and result mappings, flushes CPU writes, and publishes addresses only after all steps succeed. Allocation, prepare, layout and cache-sync errors release all acquired descriptors. The owner must stop GPU DMA and retire its SMMU context before destruction. This helper is invoked only by the explicit `gpu stage` console command, not automatically at boot; it does not power the GPU, authenticate ZAP firmware, enable an SMMU, submit commands or provide ongoing CPU/GPU buffer ownership synchronization.

Host-only fault injection (the fixture headers must never enter a kernel build):

```bash
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -fno-omit-frame-pointer -g -Itests/pbam00/fakes/adreno_xnu \
  tests/pbam00/adreno_dma.cpp -o /root/pbam00-build/.tmp/adreno-dma-regression
/root/pbam00-build/.tmp/adreno-dma-regression
```

This checks cleanup and mapping behavior with synthetic allocations, not real XNU memory allocation or GPU execution. A separate object-only check with the restored PBAM00 XNU build flags verifies the actual kernel APIs and ARM64 code generation; it does not prove linkage or phone execution.

Recognized local vendor firmware can be staged without publishing it:

```bash
python3 scripts/pbam00/stage_adreno_firmware.py \
  --source /path/to/local/vendor/proprietary/firmware
```

The default destination is ignored `out/adreno-firmware`. All seven ordinary/ZAP files must match the pinned inventory before output is created; an existing differing output is never overwritten. Inputs remain unmodified, including ZAP metadata, segment and ELF files. Inventory hashes identify these local copies and do not authenticate them. This is a local input-preparation step only: the host directory is not automatically deployed or consumed by a boot image. Original PAS13 authentication, power/clock control, owned nonsecure SMMU context setup and command execution remain required.

The USB debug console `gpu` command reads only the GCC graphics page
`0x01859000..0x01859fff`: the two GDSCs, six clock branch registers, and graphics
root command/configuration registers. It uses a separate mapping because the
USB GCC mapping stops before these offsets. Raw values support power/clock
bring-up; the command neither wakes the GPU nor reads the GPU/SMMU blocks, and
its output does not prove execution or a working renderer. The board's live
clock provider is `qcom,gcc-gfx-sdm450`; its voltage/frequency settings must not
be inferred from the base MSM8953 table. This addition is included in the
offline-audited v376 candidate; an attended XNU phone test is still pending.
The earlier v375 candidate is preserved.

### Explicit CPU-only staging from the XNU console

The current source loads only `/private/var/pbam-adreno-pm4.fw` and
`/private/var/pbam-adreno-pfp.fw` for `gpu stage`, using
`PbamAdrenoFirmwareFile.h`. These are direct children of the mounted Data
filesystem, so installing them needs no directory-creation syscall. The frozen
v376 candidate retains the earlier `/private/var/firmware/adreno/a530_*.fw`
paths and has no upload command. Each must be a regular,
root-owned, single-link, exactly 0600 file, with the inventoried byte length and
SHA256 from the local input staging script. The last path component is opened
with `VNODE_LOOKUP_NOFOLLOW`; XNU 8792 does **not** provide an all-components
NOFOLLOW flag, so this is not a claim of parent-directory confinement. File
contents are checked after reading, and a short read or close error fails the
load. These pins identify ordinary microcode, **not** a ZAP signature verdict.

Only after both files pass does the command call the real bootstrap allocator,
constrained below 4 GiB, and retain successful buffers for the kernel lifetime.
The same USB kernel thread is the sole owner. A repeated command reports the
retained state without rereading files or allocating again. A missing/unusable
input may be corrected and retried; an attempted DMA allocation failure is
terminal until reboot. No release/reset command is provided because a future
hardware owner must first establish GPU/SMMU retirement. Temporary file buffers
are always freed. Disk reads/allocations are sleepable and may temporarily delay
this polled USB console; the command is opt-in, not an IRQ/boot callback.

This path does not access GPU/SMMU MMIO, change power/clocks, authenticate ZAP,
route streams or submit commands. `cpu_prepared=1 execution=unverified` means
exactly that. Firmware is **not yet installed on the phone**. XNU mounts a
separate Data filesystem at `/private/var`, preferring its existing persistent
eMMC-backed contents. Copying files to a Recovery directory or changing only
the embedded fallback Data image does not establish that these paths exist in
XNU. The explicit console upload below installs through the mounted filesystem;
it is included in the offline-audited v377 candidate, but has not run on the phone.

The implementation is object-compiled, host-tested and linked into the raw
PBAM00 XNU kernel without undefined symbols; debug-symbol generation warnings
were retained. The latest upload and loader code is also prelinked and packaged in v377.
Local extraction of the final boot candidate verified its kernel identity,
65 resident spans, diagnostic flags, seven fixed GPU strings and five 64-byte
executable function prefixes. These checks do not prove complete function equivalence or runtime
behavior. **v374 through v377 have not been flashed or executed on the phone**; v373 remains
the last phone-tested version. Missing firmware is expected to make `gpu stage`
reject its input. Neither GPU execution nor real-finger touch acceptance is
verified.

Host tests use production loader/command code with vnode and IOKit mocks and
OpenSSL SHA256 (requires host OpenSSL headers/library):

```bash
python3 tests/pbam00/test_gpu_stage.py  # rejection cases; no private inputs
PBAM_ADRENO_LOCAL_FIRMWARE="$PWD/out/adreno-firmware" \
  python3 tests/pbam00/test_gpu_stage.py
```

The local-input run additionally tests successful staging, 4/16 KiB host pages,
retry before allocation, retained ownership, and all five allocation/prepare/
cache-flush failure points. It cannot establish real XNU allocation, USB timing,
GPU power, SMMU translation, command execution or hardware 3D.

### Explicit ordinary-microcode installation (v377 candidate)

The sole USB kernel thread now handles these opt-in commands:

```text
gpu fw status
gpu fw begin pm4
gpu fw data 0 <up-to-32-bytes-as-hex>
gpu fw data 20 <next-up-to-32-bytes-as-hex>
gpu fw commit
gpu fw begin pfp
...
gpu fw commit
```

Offsets are hexadecimal byte offsets; each chunk must start exactly at the
acknowledged `received` value. Each command fits the existing 128-byte line
buffer. Wait for its `[GPU-FW]` response and check errno/state before sending
the next command. There is no automatic retransmission or reconnect replay.
`gpu fw abort` frees the bounded runtime transfer buffer; `begin` rejects an
already active upload. No input bytes appear in status output.

`commit` checks the complete pinned length/SHA256 before any filesystem access,
then creates or writes only the corresponding fixed Data file, with no truncate
on open and final-component NOFOLLOW. The vnode must be regular, root-owned,
single-link, exactly 0600, and no larger than the pinned file. An existing file
meeting these conditions may be replaced with the same pinned microcode; a
shorter partial file can be repaired by an explicit retry. Writes use
`IO_UNIT | IO_SYNC`; short writes and close errors are reported and retain the
input for retry. Failure may leave a partial file. Success reports write/close
completion, without file/partition readback or a claim of power-loss durability.
A later `gpu stage` reads the files as its normal inputs, validates them and
prepares CPU-owned DMA; installation itself does not allocate DMA or touch
GPU/SMMU registers. ZAP/PAS authentication and the original security chain are
unchanged. No whole-Data image replacement is needed.

Host checks exercise the production upload class and console handler against
VFS mocks, including chunk/offset/pin rejection and eleven VFS failure/retry
cases. The optional local-input run transfers both actual pinned files through
the handler; private bytes are never embedded in these tests:

```bash
python3 tests/pbam00/test_gpu_firmware_upload.py
PBAM_ADRENO_LOCAL_FIRMWARE="$PWD/out/adreno-firmware" \
  python3 tests/pbam00/test_gpu_firmware_upload.py
```

The upload code compiles with the real PBAM00 ARM64 kernel flags and is included
in the fully linked, prelinked, packaged and offline-audited v377 candidate.
Its boot SHA256 is
`492555807f6fd1fb635d326fb6cce9649d58aea9655897c7bd174386a49ab00c`.
No firmware has been installed on the phone through this protocol. Host mocks
and offline candidate checks do not prove USB transfer, real filesystem writes,
persistence, DMA allocation or GPU execution on the phone.


### Host uploader for one attended COM session

`scripts/pbam00/gpu_firmware_upload_win.py` uses the existing live PnP instance
check for `b658f72c` and one exclusive Win32 COM handle. It validates both local
ordinary inputs before opening the port, preserves raw RX, and sends one
32-byte chunk at a time. Each ACK must match its operation, errno, active state,
received byte count and expected file size before the next command. A stale ACK,
panic, incomplete/oversized line, timeout, short write or identity change stops
the session. It neither reconnects/retransmits nor aborts an existing transfer.
Another serial owner makes exclusive open fail; it is never killed by this tool.

For a currently attended v377 session after the normal identity/candidate/pstore
gates, run silently with native Windows Python for device I/O:

```text
python scripts/pbam00/gpu_firmware_upload_win.py --attended
```

Inputs default to ignored `out/adreno-firmware`. A new directory under ignored
`out/test-logs/gpu-com-upload-*` receives `rx.raw.log`, payload-free TX/ACK events
and a summary. Every native attempt, including failures, invokes the project
`report.py` through silent Ubuntu-22.04 WSL; its stdout/stderr and return code
are retained. A reporting failure leaves the installation result intact but
makes the tool exit unsuccessfully. If a later step fails, the summary lists any
earlier acknowledged file commits. The tool sends only `gpu fw status/begin/data/commit`; it does not
flash, reboot, issue `gpu stage`, read installed files back, or access GPU/SMMU
registers. A successful summary proves write/close ACKs, not power-loss durability
or GPU execution. It is not compatible with the frozen v376 console protocol.
Do not place the firmware command stream in the monitor's batch `.cmd` mailbox.

```bash
PYTHONPATH=. python3 tests/pbam00/test_gpu_firmware_host_upload.py
PBAM_ADRENO_LOCAL_FIRMWARE="$PWD/out/adreno-firmware" \
  python3 tests/pbam00/test_gpu_firmware_host_upload.py
```

The local-input test connects the Python sender to the actual C++ console
handler and firmware installer with host VFS mocks, under ASan/UBSan. It
transfers both pinned files across 1,123 acknowledged commands and asserts zero
installer file reads. Fault injection covers ACK/state mismatch, active/stale
transfers, fragmented output, short writes, panic, disconnect and deadlines;
Win32 mocks check exclusive open, identity changes and setup cleanup. These
remain host tests; physical USB timing and phone filesystem writes are pending.

### RPM v0 supply protocol preparation

`PbamRpmV0.h` provides the bounded RPM v0 request/ACK codec and a single-owner
transaction state machine needed before the GPU supply transport. Live PBAM00
Recovery metadata reports `rpm_msg_fmt_ver=0`, channel `rpm_requests` on edge 15,
and `pm8953_s2_level` as `smpa:2` using `vlvl`. These observations select the
protocol; the helper does not assume that XNU has inherited an open SMD channel.
The DT `qcom,set=3` selects active and sleep clients; on the wire those are two
separate sets, 0 and 1. Voltage levels and `swen` must follow the board policy.

Requests use explicit little-endian fields and stay below 256 bytes. ACK parsing
bounds every TLV, requires exactly one matching nonzero message ID, preserves
remote errors, and rejects duplicate/unknown tags. Stale IDs do not complete a
request or extend its deadline. One owner must serialize all RPM clients; a send
failure, malformed reply, timeout or clock regression faults the exchange with
no automatic retry. IDs never wrap into reuse. Recreating the helper alone does
not reset a channel or reconcile an uncertain regulator vote.

```sh
python3 tests/pbam00/test_rpm_v0.py
```

This runs production code under host ASan/UBSan with literal request/ACK vectors,
malformed/truncated packets and transaction failures. The helper is not yet
connected to SMEM/SMD, shared supply voting, GFX LDO, GDSC or clocks; neither host
tests nor an ARM64 object check prove power delivery or GPU execution. No current
candidate was rebuilt or flashed for this addition. The original PAS13/ZAP
security requirements remain unchanged.

The uploader can accept a cancellation callback from an attended boot runner.
Cancellation stops before the next command or read, retains partial state and
never sends an abort/retry. A commit whose ACK was not consumed stays unconfirmed.
The serial watcher also supports starting in passive mode: it opens read-only,
never transmits trace/drop-file commands, and preserves native-edge touch capture
selection for v377 when active monitoring is explicitly used.

### Attended v377 boot and sole COM ownership

`single_boot_v369_win.py` accepts the audited v377 boot/kernel pins and uses the
last phone-tested v373 Recovery state as its pstore/boot-ID baseline. Existing
identity, duplicate-run, protected-slot archive, watchdog and no-readback gates
remain in force. The new opt-in mode validates both local ordinary firmware pins
before device access:

```text
python scripts/pbam00/single_boot_v369_win.py <audited-v377-sec-uefi-boot.img> v377 --attended --upload-gpu-firmware
```

Only use `--attended` for a currently attended, authorized target after the normal
preflight. This does not waive attendance or trigger any run automatically.
Without the upload flag, v377 uses normal touch/status capture. With it, the
uploader is the first exclusive COM owner and retains all early RX itself. It
attempts installation once, saves and registers its result, then permits a
read-only/passive log monitor only after COM closure is explicitly confirmed.
Passive reconnects cannot replay firmware or drop-file commands. Uncertain
closure prohibits a second owner. Boot cancellation reaches the uploader, and
the runner joins that worker before finalizing its evidence. An unconfirmed
upload or failed result registration makes the runner return failure while
preserving the actual write/ACK result. The original security chain and pstore
protection still apply; neither the coordinator nor uploader issues `gpu stage`.

Host tests exercise the production coordinator, uploader, per-command ACKs,
cancellation, pin rejection, close failure and passive handoff:

```sh
PYTHONPATH=. python3 -m unittest tests.pbam00.test_gpu_boot_session
```

This runner/coordinator has not been used for a v377 phone boot. v377 remains the
same previously audited, unflashed candidate; no kernel rebuild was necessary.

### Shared PM8953 S2 / VDD_CX vote policy

The reference PBAM00 device tree connects GPU `vdd-cx` to `pm8953_s2_level` and
maps GFX LDO corners onto that supply. `PbamRpmS2Votes` implements only the
shared max-corner policy for CPU, display, GPU and touch clients. Releasing one
client's vote therefore preserves any higher vote held by another client. It
accepts the discrete RPM S2 levels from the reference regulator binding and
rejects other values without changing state. Before voting, the caller must
configure an independently established boot/other-client floor and a runtime
validated ceiling. The floor survives release of all known clients, protecting
inherited consumers that have not yet been taken over. Configuration is one-shot;
this helper cannot lower the boot hold. Active and sleep sets require separate
instances and separately established policies.

This is a policy reducer, not regulator/SMD integration: it has no lock, channel
discovery, packet send, ACK, clock, GDSC, GFX LDO or PAS13 behavior. Its caller
must serialize access, check `configured()`, and must not send an aggregate until the live SMD/RPM
transport and the PBAM00 runtime corner policy are established. An aggregate
change expresses desired policy only: it is not an ACK or applied voltage, and
must never be used to send an implicit `swen=0`. No driver currently calls this
helper. Host sanitizer
coverage does not demonstrate a phone power transition or GPU execution.

`PbamSmem11.h` decodes caller-owned, stable SMEM 11 header/allocation-table
snapshots and resolves the APPS/RPM `rpm_requests` packet channel dynamically.
It checks primary/auxiliary resource bounds, both allocation tables, exact
channel name/edge, CID ranges, byte/word control layouts, FIFO geometry and
allocation overlap; absent snapshots and duplicate matches fail closed.
The channel ID, FIFO offsets and auxiliary addresses are not hardcoded.
Other processor edges are not followed. It has no device I/O or driver caller.
Snapshot capture still requires independently established remote-lock/barrier
and ownership rules; a resolved address does not authorize mapping or writing,
and Recovery channel state cannot establish XNU transport ownership.
`tests/pbam00/test_smem11.py` runs synthetic metadata cases under ASan/UBSan;
these are not live SMEM captures, channel handshakes, RPM votes or GPU execution.


### Bounded SFPB allocation-lock primitive

`PbamSfpbLock.h` implements one bounded attempt and explicit release for the
reference SFPB SMEM allocation lock (`S:3`, APPS token 1). It derives the slot
from an independently supplied resource and lock count. It refuses inherited
APPS ownership, preserves remote ownership, rejects reentrant acquisition and
checks ownership before releasing. Loss of ownership poisons the handle and
requires discarding metadata captured in that critical section. Copying,
moving and rebinding a configured handle are disabled. Retrying requires a
caller-controlled deadline; there is no unbounded polling or forced unlock.

The ABI reference is `LineageOS/android_kernel_xiaomi_msm8953` commit
`0ac2c6831eabb90d18f49081bc2221a715763e50`, files
`drivers/hwspinlock/msm_remote_spinlock.c` and `drivers/soc/qcom/msm_smem.c`.
Recovery DT observations corroborate an SFPB resource with eight locks; they do
not prove XNU mapping or ownership. The caller must validate SFPB compatibility,
resource ownership and mappings, serialize every local user of the shared lock,
and supply ordered MMIO plus full barriers. The primitive has no concrete MMIO
adapter, driver caller, snapshot capture, channel handshake or RPM transaction.
`tests/pbam00/test_sfpb_lock.py` exercises the production template with fake I/O
under ASan/UBSan; this is not a phone lock acquisition or GPU execution.

Recovery's allocation text prints offsets and sizes but omits `aux_base`.
A low offset can belong to auxiliary RPM message RAM; adding every offset to
the primary SMEM base is invalid. Do not reconstruct a supposedly captured
SMEM header from this text. Header/TOC capture must preserve the real auxiliary
base fields under the remote lock and establish mapping and ownership first.


`PbamSmem11Capture.h` composes that lock primitive with exactly 2100 protected
32-bit reads of the 8400-byte primary allocator header. Resources are validated
and copied at one-shot bind time. The snapshot must be allocated on resident
heap storage before capture; it must not occupy a kernel thread stack. Every
successful acquisition reaches an explicit release before local header
validation. Busy, malformed-header and lost-owner results invalidate the output
view, and loss of ownership prevents further I/O through that capture object.
The captured header includes real `aux_base` fields; it does not reconstruct
those fields from Recovery text. It reads no channel table or FIFO and makes no
claim about their publication consistency or SMD/RPM channel ownership.

The supplied I/O must be mapped, resident, non-sleeping and non-throwing, with
full device/memory barriers and all local clients serialized. The concrete XNU
adapter and explicit console caller are described below.
`tests/pbam00/test_smem11_capture.py`
checks the production capture with fake I/O under ASan/UBSan; this does not prove
a live lock acquisition, shared-memory capture, RPM vote or GPU execution.


`PbamSmem11Xnu.h` now supplies concrete IOMemoryDescriptor/IOMemoryMap access
for that capture. It maps only the primary header pages (uncached/read-only)
and the S:3 register page (uncached/read/write), not the auxiliary region or
SMD tables/FIFOs. It checks page-rounded containment inside the supplied
resources and rejects overlap with XNU's current `gPhysBase/real_phys_size`
range, including overflow or unavailable bounds. Failed mappings are released;
a mapping attempt cannot be retried by rebinding that object.

The owner must first establish the current board resource tree, SFPB
compatibility, and one shared IOSimpleLock for **all** local S:3 users. Setup
and teardown require a quiescent owner thread. Each capture disables interrupts,
tries that shared lock once, captures/releases the remote lock, and restores
the original interrupt state. Each caller supplies its own resident heap
Snapshot; local contention invalidates that output without waiting or touching
hardware. Destroying mappings never resets an inherited lock.

`tests/pbam00/test_smem11_xnu.py` checks 4/16KiB pages, current-RAM alias
rejection, partial setup failures, local contention, inherited APPS ownership,
and interrupt restoration under host ASan/UBSan. Its ordinary host memory does
not emulate SFPB arbitration; the generic capture/lock tests cover injected
ownership failures separately. ARM64 object compilation proves API compatibility
only. The explicit console caller below has compiled with real PBAM00 ARM64
flags; live mapping/lock evidence is still absent. This source has not changed
or replaced the pinned v377 boot candidate.

### SMEM allocation-header resource declaration

`patch_smem_adt.py` can append a board-specific `/pbam00-resources` subtree to
an explicitly supplied complete iPhone X ADT, after checking the supplied
archived Android FDT's SoC/board IDs and exact SMEM/SFPB resources. It refuses
an existing output or subtree. Only the root child count and appended bytes
change; existing properties, nodes, offsets, identity and gesture configuration
are preserved. It never replaces the complete tree with the old partial ADT.

```bash
python3 scripts/pbam00/patch_smem_adt.py dts/pbam_iphonex.adt \
  /path/to/verified-pbam00-runtime.dtb /path/to/new-smem.adt
# A later reviewed packaging run may explicitly set PBAM_ADT=/path/to/new-smem.adt
```

The source FDT digest is provenance metadata, not hardware authentication or
runtime resource discovery. The runtime `PbamSmemResources` decoder checks the
current ADT declaration before returning any addresses, rejects unknown or
malformed resource values, and clears output on rejection. It consumes
little-endian ADT byte values without unaligned wide loads. A match alone does
not grant memory mappings, allocation-lock or RPM channel ownership. The
existing `PbamSmem11Xnu` adapter separately checks page bounds/RAM aliases and
serializes its bounded capture under a shared local lock. No automatic SMEM,
FIFO or RPM operation is added. The pinned v377 candidate is unchanged.


### Explicit allocator-header console diagnostic

`gpu smem` is handled only by the sole sleepable USB console thread. Each call
checks the current resource declaration before allocating or mapping anything.
Its Snapshot lives on resident heap storage and is destroyed/freed on every
result path; the >8 KiB header never occupies a kernel thread stack. One shared
IOSimpleLock serializes all local allocation-lock users. The capture object
and mappings remain resident until reboot. Heap and lock allocation failures
can be retried; a failed mapping attempt is reported as requiring reboot and
is not silently recreated. An inherited/faulted remote lock is never reset.

The command reports bounded header capture status and looks up allocation
metadata for items 13, 266, 18 and 342 only after successful capture. Missing or
rejected items retain zeroed spans. IDs 18/342 are diagnostic candidates, not a
claim that a current channel assigns them to RPM. No channel table, FIFO,
channel reset, notification, RPM request, power vote or GPU execution is added.
There is no automatic boot-time invocation. The existing pinned v377 image
does not include this command.

```bash
python3 tests/pbam00/test_smem_console.py
```

The test extracts the actual production command and uses the real resource
and header decoders with host SecureDT/heap/capture mocks. ASan/UBSan covers
18 scenarios: resource rejection, null/error DT APIs, failed heap/lock
allocation and retry, persistent map failure, repeated success, missing items,
resource removal after initialization, and each capture error after success.
It checks balanced snapshot lifetime, one mapping setup, and no stale item
output. Capture and SFPB arbitration are not emulated here; their separate
tests and real-device evidence must not be conflated with this host coverage.
