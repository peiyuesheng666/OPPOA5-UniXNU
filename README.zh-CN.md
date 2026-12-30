<p align="center">
  <a href="README.md">English</a> | 简体中文
</p>

# OPPOA5-UniXNU（`pbam00`）

> **遵循 BSD-2-Clause-Patent 协议开源。不包含也不分发任何 Apple 或厂商私有二进制、IPSW、固件或内核缓存。**

基于官方 UniXNU Format 2 规范的 **OPPO A5（`PBAM00`，高通 `SDM450`，8× Cortex-A53，4 GiB RAM）** 运行 **iOS 16.3（`20D47`）/ XNU `8792.81.2`** 设备移植仓库。

## 硬件与移植状态（`v369`）

| 模块 | 状态 | 说明 |
| --- | --- | --- |
| CPU / 多核 | ✅ 已验证 | 8/8 Cortex-A53 在线（`cpu0..7`），GICv2，约 10 分钟 APSS 看门狗 |
| 存储与系统 | ✅ 已验证 | eMMC 挂载根卷，进入 iOS 16.3 SpringBoard / 锁屏（时钟正常走动） |
| USB 调试串口 | ✅ 已验证 | DWC3 可读写 USB CDC-ACM 交互控制台（`COM29`，`VID_0525&PID_A4A7`） |
| 触控 IPC | ✅ 已验证 | `i2c@78b7000` `sec-s6d7at0@48` → `IOHID` → `backboardd` → `SpringBoard` |
| 触控画面 / VSync | 🚧 进行中 | 待修 `IOMobileFramebuffer` `sel 28` 与 `sel 78/79/57`（`v370`） |
| 按键 / 启动画面 | 🚧 待完成 | 实体按键接入、清理早期 UEFI 测试画面 |
| GPU / Wi-Fi / 音频 | 🚧 待完成 | Adreno 506 3D/Metal、WCN36xx Wi-Fi、音频与电池管理 |

## 仓库结构

```text
├── board.toml / porting.toml   # UniXNU Format 2 清单与 13 区域移植记录
├── feeds.toml                  # 固定的 XNU 8792.81.2、XnuPrelink 与 UniXNU 来源
├── configs/pbam00_defconfig    # 等效内核 defconfig（4 KiB 页表，8 核 SMP）
├── dts/                        # 板级 DTS 摘要与 iPhone X ADT（pbam_iphonex.adt）
├── patches/xnu/                # v369 权威补丁（102 改 + 32 增，已验零差异还原）
├── drivers/pbam00/             # 32 个新增 PBAM00 驱动/板级文件浏览镜像
├── scripts/                    # restore_xnu_v369.sh、reproduce_v369.sh、package.sh、pbam00/
├── uefi-pbam00/                # Mu-Silicium 风格 UEFI 载体源码
└── UniXNU-pbam00/              # 载体打包闭包脚本与 v369 证据摘要
```

## 快速复现 `v369`（Ubuntu-22.04 WSL）

先按 [`proprietary-files.txt`](proprietary-files.txt) 自备外部受版权保护输入，然后运行：

```bash
# 1. 预检清单、补丁/ADT SHA256 与 Python 脚本
bash scripts/package.sh --dry-run

# 2. 从干净 XNU 8792.81.2 100% 字节一致还原 v369 源码树（diff 零差异）
bash scripts/restore_xnu_v369.sh /root/pbam00-build/ios16-board-live-v1-restored \
  /root/pbam00-build/xnu-19c3b8c28c31cb8130e034cfb5df6bf9ba342d90

# 3. 完整离线编译、12-kext 预链接、vtable 审计、打包与字节身份核验
bash scripts/reproduce_v369.sh
```

| 产物 | SHA256 |
| --- | --- |
| `patches/xnu/0001-pbam00-xnu-8792-v369.patch` | `5ad02ff7fdb494505bd36cff1d74b27b073eb61aa240f24bb2436e6fd0652dbb` |
| `dts/pbam_iphonex.adt` | `f4ce0d99f8e9913bae19158dc795970ca46b18c776a561e9b386552b9127042c` |
| `v369` 内核 | `61af2d19deb52ffac24e358caab5e6937900e38e53be96b72fc36b09c5abbce6` |
| `v369` 启动镜像 | `12e164febb5d3c08a8facbe93708efe22a9d031f785d898dbe757c8253229b9b` |

完整 13 区域记录见 [`porting.toml`](porting.toml)，许可证见 [`LICENSE`](LICENSE)（BSD-2-Clause-Patent）。
