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

`gpu stage` loads only `/private/var/firmware/adreno/a530_pm4.fw` and
`a530_pfp.fw`, using `PbamAdrenoFirmwareFile.h`. Each must be a regular,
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
exactly that. Firmware is **not yet installed**. XNU mounts a separate Data
filesystem at `/private/var`, preferring its existing persistent eMMC-backed
contents. Copying files to a Recovery directory or changing only the embedded
fallback Data image does not establish that these paths exist in XNU. A local
installation workflow into the actual mounted Data filesystem is still required;
replacing the entire persistent Data image is not an installation step.

The implementation is object-compiled, host-tested and linked into the raw
PBAM00 XNU kernel without undefined symbols; debug-symbol generation warnings
were retained. It is also prelinked and packaged in v376. Local extraction of
the final boot candidate verified its kernel identity, 65 resident spans,
diagnostic flags, six fixed GPU strings and two 64-byte executable function
prefixes. These checks do not prove complete function equivalence or runtime
behavior. **v376 has not been flashed or executed on the phone**; v373 remains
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
