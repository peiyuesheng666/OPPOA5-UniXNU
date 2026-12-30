# PBAM00 ARM64 BootShim — 仅限 QEMU 的交接验证

工作区根目录下，在 `handoff.sh --live-replay` 准备 libfdt 1.7.2 并检查回放输入后，执行 `bash uefi-pbam00/Tests/shim.sh`。需要 AOSP mkbootimg.py / unpack_bootimg.py（默认 `/root/mkbootimg`，可设置 MKBOOTIMG_DIR）。

入口是 Linux ARM64 Image，text_offset=0x80000（来自解压后的 A35 内核，区别于 boot v0 kernel_offset=0x8000）。 此 text_offset 是 ARM64 Image 相对 DDR 对齐基址的偏移，不是绝对物理地址；按 MSM8953 LK2nd 参考公式，在 DDR 起点 0x10000000 时对应 0x10080000。已提取的 OPPO aboot 与 A35 包逐字节一致，但该参考源码与 stock binary 的控制流等价性、watchdog 复位后的 Recovery 路由仍未实机验证。Image 自带 32 KiB 的 NOLOAD 栈预留，接收 x0=FDT；使用独立的 libfdt 子集验证目标区与输入，复制页对齐载荷，清理指令缓存并保留 x0、清零 x1–x3 后跳转。要求入口已关闭 MMU 与数据缓存，FDT 指针可读，栈和 Image 占用空间已由前级预留。检查仅能验证可见保留区，不能证明前级实际提供这些条件。

`bootimg.py` 在临时目录用 AOSP 工具把测试 Image 的 gzip 数据与原厂 DTB/RTIC 链组合，保留 ramdisk 和空 second 地址，逐字节核对头部及对齐，再独立解包。不会移植原厂签名或写入手机。QEMU 只执行二次解包的 Image，输入另行加载的历史运行时 FDT；并未运行 OPPO 引导器或验证它能加载修改后的 boot。

R0031：两个模拟加载地址下均输出 S0 后 P（测试载荷检查 PC、原始 FDT 和参数）；四个拒绝用例分别为 S7/S2/S3/S7。目标 0x47000000 仅适用该 QEMU 配置，不是手机 FD 地址。原始测试记录见 `out/test-logs/r0031.log`。

下一步需选定实际 AArch64 FD 的装载和入口约定，确认所有前级占用、缓存条件和硬件回退；当前代码没有板级看门狗，不得部署到手机。测试文件包含 QEMU 专用串口和 HVC。若分发链接 libfdt 的二进制，需同时保留其许可及版权声明。

Preflight rejects non-EL1/EL2 execution, enabled MMU/data cache, null/misaligned/high FDT pointers and FDT overlap with the Image plus NOLOAD stack before the first stack store. The previous contract still applies: caller supplies readable DTB memory and reserves all runtime ranges. `shim.sh --qemu-sec` exercises stack collision and misalignment. These checks cannot establish physical memory attribution, cache coherency with an earlier stage, or watchdog coverage.


## A35 native-entry container correction (R0376–R0378)

Run from the workspace root in Ubuntu-22.04 WSL:

    bash uefi-pbam00/Tests/board_pack.sh --a35-stock

This compiles the current guarded BoardShim with a null Recovery backend,
links the existing PBAM00.fd, and replays an explicitly unsigned developer
container through pinned AOSP avbtool. It checks the stock native startup
branch, exact aligned Shim bytes, stock PE entry, ramdisk/DTB, declared footprint,
and descriptor integrity. It neither executes firmware nor retains boot.img.

The default layout-only packer still refuses unhandled AVB metadata.
The explicit developer path supports only the pinned stock source whose
embedded metadata was already unsigned; it rejects signed containers and policy
flag changes. Unsigned descriptor integrity is not boot-chain authorization.
The original malformed candidate remains rejected and byte-for-byte unchanged.

No PBAM00 UEFI/XNU execution, Recovery watchdog validation or flash approval
follows from this test. See ../../docs/A35_ENTRY_INTEGRITY.md for raw evidence.


## Early pstore producer/decoder safety (R0379–R0381)

Run bash uefi-pbam00/Tests/early_pstore.sh from the workspace root. It runs
host ASan/UBSan and QEMU userspace data tests plus cross-compilation, not phone
firmware. It does not package or retain boot images. The offline-pstore
profile is now accepted by the decoder; old Android records and ambiguous
marker lines are rejected.

The actual writer remains one-shot and pre-watchdog only. It refuses occupied
slots, nonzero ECC and unsupported geometry. It does not persist later SEC/DXE
stages, prove reset retention, or validate watchdog-to-Recovery.
See [evidence and limits](../../docs/PSTORE_TRACE.md).
