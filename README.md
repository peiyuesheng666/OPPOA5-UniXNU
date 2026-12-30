<p align="center">
  English | <a href="README.zh-CN.md">简体中文</a>
</p>

# OPPOA5-UniXNU (`pbam00`)

> **Open-source under BSD-2-Clause-Patent. Contains NO Apple or vendor proprietary binaries, IPSWs, firmware, or kernelcaches.**

UniXNU Format 2 device port for **OPPO A5 (`PBAM00`, Qualcomm `SDM450`, 8× Cortex-A53, 4 GiB RAM)** running **iOS 16.3 (`20D47`) / XNU `8792.81.2`**.

## Hardware & Bring-up Status (`v369`)

| Area | Status | Notes |
| --- | --- | --- |
| CPU / SMP | ✅ Verified | 8/8 Cortex-A53 online (`cpu0..7`), GICv2, ~10 min APSS watchdog |
| Storage & OS | ✅ Verified | eMMC root mounts; iOS 16.3 SpringBoard / Lock Screen renders (clock ticking) |
| USB Console | ✅ Verified | DWC3 R/W USB CDC-ACM interactive shell (`COM29`, `VID_0525&PID_A4A7`) |
| Touch IPC | ✅ Verified | `i2c@78b7000` `sec-s6d7at0@48` → `IOHID` → `backboardd` → `SpringBoard` IPC live |
| Touch UI / VSync | 🚧 In progress | `IOMobileFramebuffer` `sel 28` & `sel 78/79/57` fixes queued for `v370` |
| Buttons / Splash | 🚧 Planned | Physical keys & early UEFI splash cleanup |
| GPU / Wi-Fi / Audio | 🚧 Planned | Adreno 506 3D/Metal, WCN36xx Wi-Fi, Audio, Battery/Power |

## Repository Layout

```text
├── board.toml / porting.toml   # UniXNU Format 2 manifest & 13-area porting record
├── feeds.toml                  # Pinned XNU 8792.81.2, XnuPrelink & UniXNU refs
├── configs/pbam00_defconfig    # Equivalent kernel defconfig (4 KiB, 8-core SMP)
├── dts/                        # Board DTS summary + iPhone X ADT (pbam_iphonex.adt)
├── patches/xnu/                # Authoritative v369 patch (102 mod + 32 add, 0-diff verified)
├── drivers/pbam00/             # Browsable mirror of the 32 added PBAM00 driver/board files
├── scripts/                    # restore_xnu_v369.sh, reproduce_v369.sh, package.sh, pbam00/
├── uefi-pbam00/                # Mu-Silicium-style UEFI carrier sources
└── UniXNU-pbam00/              # Carrier packaging scripts & v369 evidence summary
```

## Quick Start (Reproduce `v369`, Ubuntu-22.04 WSL)

Supply the external inputs listed in [`proprietary-files.txt`](proprietary-files.txt), then:

```bash
# 1. Validate metadata, patch/ADT SHA256, and Python scripts
bash scripts/package.sh --dry-run

# 2. Restore exact v369 XNU 8792.81.2 source tree (verified 0 diff vs live tree)
bash scripts/restore_xnu_v369.sh /root/pbam00-build/ios16-board-live-v1-restored \
  /root/pbam00-build/xnu-19c3b8c28c31cb8130e034cfb5df6bf9ba342d90

# 3. Rebuild kernel, prelink 12 kexts, audit vtables, repack & verify byte identity
bash scripts/reproduce_v369.sh
```

| Artifact | SHA256 |
| --- | --- |
| `patches/xnu/0001-pbam00-xnu-8792-v369.patch` | `5ad02ff7fdb494505bd36cff1d74b27b073eb61aa240f24bb2436e6fd0652dbb` |
| `dts/pbam_iphonex.adt` | `f4ce0d99f8e9913bae19158dc795970ca46b18c776a561e9b386552b9127042c` |
| `v369` kernel | `61af2d19deb52ffac24e358caab5e6937900e38e53be96b72fc36b09c5abbce6` |
| `v369` boot image | `12e164febb5d3c08a8facbe93708efe22a9d031f785d898dbe757c8253229b9b` |

See [`porting.toml`](porting.toml) for the full 13-area record and [`LICENSE`](LICENSE) (BSD-2-Clause-Patent).
