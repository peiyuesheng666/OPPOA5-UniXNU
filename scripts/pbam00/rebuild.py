#!/usr/bin/env python3
"""Rebuild the PBAM00 XNU 8792.81.2 DEVELOPMENT kernel (v369)."""
import os
import pathlib
import subprocess

# v369 stays tied to its immutable patch; later candidates require the current
# tracked board files, including newly added headers, before invoking make.
if os.environ.get("PBAM_VERSION_TAG", "v369") != "v369":
    from sync_sources import sync_sources
    sync_sources(pathlib.Path(os.environ.get("PBAM_XNU_SRC", "/root/pbam00-build/ios16-board-live-v1")))

DST = pathlib.Path(os.environ.get("PBAM_XNU_SRC", "/root/pbam00-build/ios16-board-live-v1"))
DEPS = os.environ.get("PBAM_XNU_DEPS", "/root/oppo-a5-ios/xnu-deps")
TMP = pathlib.Path(os.environ.get("PBAM_TMPDIR", "/root/pbam00-build/.tmp"))
TMP.mkdir(parents=True, exist_ok=True)

env = os.environ.copy()
env["PATH"] = f"{DEPS}/host/bin:/usr/lib/llvm-20/bin:/usr/bin:/bin"
env["XNU_SDK_PATH"] = f"{DEPS}/sdk/iPhoneOS16.5.xnu.sdk"
env["XNU_CLANG_DIR"] = "/usr/lib/llvm-20/bin"
env["XNU_SDK_VERSION"] = "16.5"
env["XCRUN_HOST"] = f"{DEPS}/host/bin/xcrun"
env["LC_ALL"] = "C"
env["TMPDIR"] = str(TMP)
env["TEMP"] = str(TMP)
env["TMP"] = str(TMP)

cmd = [
    "make", "-j6", "--output-sync=target",
    "DEFAULT_TARGET=build", "MAKEJOBS=",
    f"XCRUN={DEPS}/host/bin/xcrun", "SDKROOT=iphoneos",
    "ARCH_CONFIGS=ARM64", "MACHINE_CONFIGS=PBAM00", "KERNEL_CONFIGS=DEVELOPMENT",
    "ARCH_STRING_FOR_CURRENT_MACHINE_CONFIG=arm64",
    "RC_DARWIN_KERNEL_VERSION=8792.81.2", "BUILD_LTO=0",
    "OTHER_CXXFLAGS=-fno-register-global-dtors-with-atexit",
    "DO_CTFMERGE=0", "BUILD_DSYM=0", "PLUTIL=plutil",
    f"HOST_CC=clang -include {DEPS}/hostinc/hostcompat.h -I{DEPS}/hostinc -Wno-unused-command-line-argument -Wno-error=implicit-function-declaration",
    "HOST_FLEX=flex", "HOST_BISON=bison", "HOST_GM4=m4",
    "CC=xnu-clang", "CXX=xnu-clang++", "LOGCOLORS=n",
    "build", "DSYMUTIL=/usr/lib/llvm-20/bin/dsymutil", "STRIP=/usr/lib/llvm-20/bin/llvm-strip",
]
rc = subprocess.run(cmd, cwd=str(DST), env=env).returncode
assert rc == 0, f"build failed rc={rc}"
print("PBAM00 XNU build DONE")
