# PBAM00 XNU 8792.81.2 Patch Series (`v369`)

Authoritative unified patch transforming clean Apple XNU `8792.81.2` (`19c3b8c28c31cb8130e034cfb5df6bf9ba342d90`) into the exact `v369` live kernel tree for OPPO A5 (`PBAM00`, Qualcomm `SDM450`, 8× Cortex-A53, 4 GiB RAM, iOS 16.3 `20D47`).

| Field | Value |
| --- | --- |
| Base XNU version | `8792.81.2` (`19c3b8c28c31cb8130e034cfb5df6bf9ba342d90`) |
| Patch file | `0001-pbam00-xnu-8792-v369.patch` |
| Patch SHA256 | `5ad02ff7fdb494505bd36cff1d74b27b073eb61aa240f24bb2436e6fd0652dbb` |
| Modified files | `102` |
| Added files | `32` (mirrored for browsing under [`drivers/pbam00/`](../../drivers/pbam00/)) |
| Reconstructed `v369` kernel SHA256 | `61af2d19deb52ffac24e358caab5e6937900e38e53be96b72fc36b09c5abbce6` |
| Reconstructed `v369` boot image SHA256 | `12e164febb5d3c08a8facbe93708efe22a9d031f785d898dbe757c8253229b9b` |

## Restore

```bash
bash scripts/restore_xnu_v369.sh /path/to/target-xnu /path/to/clean-xnu-8792.81.2
```

Excludes build artifacts (`BUILD/`, `.git/`, `*.o`, `*.cpo`, `*.d`, `kalloc.c.orig`).
