# PBAM00 Added XNU Drivers & Board Headers (`v369` Mirror)

This directory mirrors the 32 files added on top of clean Apple XNU `8792.81.2` (`19c3b8c28c31cb8130e034cfb5df6bf9ba342d90`) for convenient reading and code review on GitHub.

> **Authoritative source**: [`patches/xnu/0001-pbam00-xnu-8792-v369.patch`](../../patches/xnu/0001-pbam00-xnu-8792-v369.patch) contains both these 32 added files and all 102 modified XNU files. Always restore from base XNU using `scripts/restore_xnu_v369.sh`.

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
