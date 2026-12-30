# PBAM00 EDK2 package

This follows `Platforms/<Vendor>/<device>Pkg` and `Resources/Configs/<device>.toml` in UniXNU/uefi-sheng. `Probe.dsc` is deliberately an application-only package: the generated `BOOTAA64.EFI` is an AArch64 diagnostic EFI application, **not** an EDK2 platform, firmware volume or flashable image. The probe only reports UEFI memory-map buffer metadata and whether an FDT configuration-table GUID is published. It performs no MMIO, storage, reset or watchdog operation.

Build (first run downloads pinned sources) in Ubuntu-22.04 WSL with `bash uefi-pbam00/Tests/mu.sh`. The script pins Microsoft Mu Basecore commit `cfb93724a06ff86ff5ba971413368a7809ee42a5` by SHA-256 checked source archive, uses that commit's pinned MIPI Sys-T submodule, and writes generated files under ignored `out/` and `/root/pbam00-build/`.

A platform FD still needs a verified Qualcomm boot chain, board-specific SEC/PEI/DXE and memory initialization, authenticated loading constraints, storage/recovery semantics, and a measured handoff. This probe does not establish any of them.

Run `bash uefi-pbam00/Tests/mu_run.sh` after building. The test observes the serial marker and terminates the emulator, not the guest via reset. R0035: default AAVMF published no FDT table. An EFI payload requiring a DTB must check its presence or use a separately validated handoff.

## Debug return constraints

- [Sheng's timer](https://github.com/UniXNU/UniXNU-sheng/blob/57c106525f340cb869d4f6f98501bc7a1fcbc054/scripts/arm-sheng-recovery-return.py) runs **inside Recovery** and targets the bootloader. It stops with Linux and cannot recover a stalled BootShim.
- [ShengBootGuardDxe](https://github.com/UniXNU/uefi-sheng/blob/f8cd5789f33614fabee0901fbb512b050efbaa58/Platforms/Xiaomi/shengPkg/Drivers/ShengBootGuardDxe/ShengBootGuardDxe.c) requires an existing watchdog service. DXE starts too late to guard SEC. Neither upstream mechanism proves PBAM00 Recovery selection.
- Require independent evidence of a one-shot Recovery target and watchdog coverage before early handoff; no automatic retry. The probe does not implement this protection.

## Historical QEMU SEC fixture (before R0044)

`Sec/PbamSec.inf` and `QemuSec.fdf` generate a 256 KiB SEC-only FV at **QEMU test address** 0x47000000. `Tests/shim.sh --qemu-sec` embeds this FV at the end of a temporary A35 boot-v0 kernel, unpacks it again, and executes the actual ARM64 reset branch and SEC code under QEMU with the archived A35 FDT. The SEC checks the reset-vector entry is inside its FV, stack alignment, cleared x1–x3, FV signature/length/header checksum and x0 FDT. It reports over the QEMU virt PL011. The test rejects a modified checksum and a recomputed-checksum branch outside the FV. This is not a PBAM00 physical address, full EDK2 platform, or bootable UEFI firmware. SEC remains diagnostic and has no production serial MMIO, PEI/DXE, watchdog, or recovery logic.

### Historical R0043: pre-PI handoff (emulation only)

From the workspace root run `bash uefi-pbam00/Tests/mu.sh --qemu-sec` before `bash uefi-pbam00/Tests/shim.sh --qemu-sec`. Build and run together whenever the shared `Sec/QemuLayout.h` changes. The pre-PI library needs MdeModulePkg's pinned Brotli include tree. The FD is not usable on its own: SEC relies on the matching shim for validation before its first stack store.

The shim validates the *combined* FV + 8 MiB workspace against the A35 runtime tree and loader exclusions. Only in QEMU, it writes, reads and clears an address-dependent pattern in that workspace. **This is destructive to the simulated region; never deploy the fixture.** The ARM SEC sets SP to the top, reserves 64 KiB of stack, copies the original FDT into page-rounded storage below it, and uses Mu PrePiHobLib to publish the PHIT, one system RAM descriptor, stack and DT allocations, FV, CPU and FDT GUID HOBs. Free memory ends at the base of the copy. The original DT is not exposed as free RAM. No other simulated or phone RAM is advertised.

The 14-case replay checks different loader/DT addresses and rejects collisions, including initrd at the top of the new stack. This is not complete DXE initialization: the FV still lacks DXE Core, the firmware's own resource mapping and module allocation HOBs, MMU setup and a DXE loader. Neither the physical address nor contents of any real PBAM00 scratch region are established by this test.

## R0050: QEMU DXE handoff (historical)

Run `bash uefi-pbam00/Tests/mu.sh --qemu-sec && bash uefi-pbam00/Tests/shim.sh --qemu-sec` from the repository root. The legacy option now builds a 512 KiB QEMU-only FV containing SEC, Mu DxeCore and HandoffDxe. The test arena now starts at 0x47080000. Never load this FD on hardware: it uses a destructive QEMU RAM test, simulated PL011 and HVC shutdown. No AAVMF is used in this integrated test.

SEC enables EL1 FP/AdvSIMD (first R0048 exception EC=7), describes the FV and invokes Mu PrePiLib's `LoadDxeCoreFromFv`. The driver dispatched by DXE copies the A35 replay DT from its HOB into EfiACPIReclaimMemory, installs `gFdtTableGuid`, verifies its bytes and checks the covering memory descriptor returned by GetMemoryMap. The marker `DXE:FDT+TABLE+MAP` is emitted only after those checks. This is the Android FDT, **not** Apple's ADT. The diagnostic exits before BDS, does not start an EFI application, and has no MMU setup, phone drivers, watchdog or Recovery backend. Only the 8 MiB emulated workspace is declared as RAM. UART output contains no raw DT data.

## R0055: MMU and EFI image launch (historical, QEMU only)

Use the same two `--qemu-sec` commands as R0050. After copying the archived FDT and building HOBs, SEC uses Mu ArmMmuLib to map only the QEMU PL011 page, the 512 KiB read-only FV and the 8 MiB workspace. The FDT copy and stack are requested execute-never. EL1 AT probes check read translations and write permissions across all 2176 FV/workspace pages plus selected negative addresses (including the input FDT); this does not independently verify execute permissions. DXE checks MMU and I/D caches are enabled. The working area used for dynamic DXE code is not a production W^X policy.

HandoffDxe reads the embedded PbamProbe by its FFS GUID via FirmwareVolume2. It calls LoadImage and StartImage, expecting `EFI_SUCCESS` only after the headless application finds an FDT table pointer and queries the memory map. The application is a diagnostic, not UniXNU. Its launch does not demonstrate BDS, filesystems, storage drivers, real device boot, or a device trust policy. There is no AAVMF or external disk in this fixture. The AAVMF standalone regression is separate.

## R0058: upstream UniXNU application (historical, QEMU only)

Run `bash uefi-pbam00/Tests/mu.sh --qemu-sec && bash uefi-pbam00/Tests/shim.sh --qemu-sec` with the local A35 fixtures and prerequisites described above. The 768 KiB FV now includes the [unmodified upstream application](https://github.com/UniXNU/UniXNU/tree/24d4779e28a6536f18d42bdcb1ea5ce8f5a09009/package/UniXNUPkg) built against the pinned Mu FdtLib. The test arena begins at 0x470c0000. DXE reads both apps by file GUID. No UniXNU registrar or BootOrder writes. The isolated fixture provides only the SerialIo Write and SimpleFileSystem operations used by this test, not general device drivers. No external disk or USB passthrough.

`check_unixnu.py` compares the entire ordered UART transcript, including messages emitted from upstream Main.c, Config.c, Menu.c and Boot.c. The single read-only TOML entry is a zero-timeout exit, not a Darwin loader. This checks launch and return, not Recovery. Upstream UniXNURun explicitly cancels the UEFI boot watchdog before config discovery. A debug fallback cannot rely on that timer alone. The next XNU boundary is the external `gUniXNULoaderProtocolGuid` interface, with a real volume, kernel and board-specific DT inputs; none are supplied by this fixture.

## R0063: upstream DarwinBoot → diagnostic Mach-O (current, QEMU only)

Build and replay from workspace root:

```sh
bash uefi-pbam00/Tests/mu.sh --qemu-sec && bash uefi-pbam00/Tests/shim.sh --qemu-sec
```

`mu.sh` pins [DarwinBoot](https://github.com/UniXNU/DarwinBoot/tree/980cb3c640e5e3945384a42aef4b3e5173acbd07) to the revision from UniXNU components.toml. HandoffDxe starts that UEFI driver and checks its child handle for the v2 loader protocol. UniXNU loads an `xnu` entry with no entry DTB: this driver expects a separate `.macho.adt`, not a Linux FDT. The diagnostic volume serves three files from RAM only: TOML, our own Mach-O and a 56-byte root-only ADT. No Apple binaries, OS drivers or user data are included in that volume.

The integrated test uses 1 GiB QEMU virt RAM, 896 KiB FV and a destructive 288 MiB simulated workspace test, enough for DarwinBoot's 256 MiB contiguous window. These are not phone parameters. Mu ArmCpuDxe and RuntimeDxe provide architectural services. The timer fixture only handles disabling the virtual timer, **not** ticking, watchdog or Recovery. No display is emulated. The firmware is not suitable for deployment.

The serial oracle checks `APP:DARWINBOOT_V2`, upstream `xnu: handing off`, an independent UEFI ExitBootServices event, then `MACHO:ARGS+ADT+MMU_OFF` from the executed assembly. It checks revision/version, virtual base, entry offset relative to the physical base, memory size, the ADT alignment/length/name, command line and SCTLR_EL1 M/C/I. The payload exits via QEMU HVC. A real XNU kernel, its full ADT, platform drivers and iOS userspace are not tested.

## R0070: isolated experimental XNU (not iOS 16)

Run `bash uefi-pbam00/Tests/mu.sh --qemu-xnu && bash uefi-pbam00/Tests/shim.sh --qemu-xnu`. Build profiles share a staging tree: run sequentially. The diagnostic `--qemu-sec` build restores the pinned upstream DarwinBoot files and uses the original 1024-byte ABI. `--qemu-xnu` uses `Tests/bootargs608.py` only in the extracted build copy, not the source archive. Its compile-time layout checks target the 608-byte command line used by the experimental kernel and by [Apple XNU 8792.81.2](https://github.com/apple-oss-distributions/xnu/blob/19c3b8c28c31cb8130e034cfb5df6bf9ba342d90/pexpert/pexpert/arm64/boot.h#L26) (bootFlags 0x2d0, memSizeActual 0x2d8). Matching fields do not establish iOS 16 compatibility.

The QEMU loader stages the hash-pinned 17,757,768-byte `xnu-armv8-experimental.macho` from the old project's read-only artifacts with an ephemeral 10,820-byte ADT at 0x61000000, outside the advertised arena. `Tests/xnu_replay.py` constructs a QEMU-only GICv2/PL011 tree and empty CHRP bank, not phone NVRAM. DARWINBOOT placement is constrained to the 256 MiB window starting at 0x47204000 (R0065 observed 0x4775d4a8 minus 0x5594a8 entry offset). These addresses, drivers and single logical CPU do not represent PBAM00 hardware.

R0065: arm_init panic before serial due to missing dram-base. R0066: IONVRAMCHRPHandler panic. R0068 and R0070: Mu → UniXNU → DarwinBoot → XNU 12377.121.6 → IOKit CPU0 → BSD MAC initialization → full Apple_HFS IOMedia request. The runner stops at this request, not a root mount. No filesystem, timer progress, launchd or SpringBoard is demonstrated. Neither a target iOS 16 kernel nor a physical device was tested.

## R0072–73: synthetic root, QEMU only

`bash uefi-pbam00/Tests/shim.sh --qemu-root` stages a fresh 4 MiB APFS image at guest 0x62400000. After the existing XNU markers, require md0, APFS Root (2 files, 5 directories), the /sbin/launchd load attempt and one PID1 output containing the current nonce from /etc/pbam-test. `Tests/init.S` is our own syscall test installed under that name, not Apple's launchd. The two runs had different nonces. Neither the linker target nor this experimental kernel demonstrates iOS 16.

## R0074: debug guard prototype, not connected to firmware

After `Tests/handoff.sh --live-replay`, run `bash uefi-pbam00/Tests/guard.sh`. Only the test harness defines PBAM_DEBUG_GUARD. A35 466f and the recorded FDT agree on the watchdog window, bark/pet intervals and wakeup flag. The k4.19 reference's 32765 Hz gives nominal 20 s bark / 23 s bite, not measured on this phone. The mock checks ordered programming, rejects a running timer and stops at readback mismatch. No periodic feeding or disable operation. Failure after enabling may leave a running timer; never continue to the payload on failure.

A real backend still needs validated early device access, clock and reset behavior, and independent proof of a one-shot Recovery target **before** the first timer access. The mock verification callback is not such proof. The reference msm-poweroff.c requests both PMIC and IMEM reasons for explicit Recovery; panic on this board instead selects normal reboot. A watchdog bite cannot be assumed to execute that code or retain either reason. Do not use unattended. No phone MMIO backend or release integration exists.
