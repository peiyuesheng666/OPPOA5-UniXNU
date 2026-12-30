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

`PbamAdrenoPageTables.h` builds isolated 39-bit / 4 KiB SMMUv2 stage-1 tables for GPU bootstrap buffers. Firmware mappings are read-only; ring/result mappings may be writable; all leaves are execute-never and use MAIR index 0 = normal noncacheable. Range failures are atomic and table storage cannot be mapped as a device buffer. The supplied table memory must be pinned and physically contiguous. The owner must still verify hardware capabilities, clean caches, configure TCR/TCR2 and the nonsecure context, route streams and synchronize TLBs. No current boot path invokes this builder or enables a GPU; host synthetic walks do not establish hardware translation or rendering.
