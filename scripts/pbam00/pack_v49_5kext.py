#!/usr/bin/env python3
"""Pack prelinked PBAM00 XNU kernel and iPhone X ADT into sparse UNXNFAT1 carrier."""
import importlib.util
import os
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
TMP = pathlib.Path(os.environ.get("PBAM_TMPDIR", "/root/pbam00-build/.tmp"))
sys.path.insert(0, str(ROOT / "UniXNU-pbam00/scripts"))
from sparse_packed_carrier import plan, write

out_dir = TMP / "live-v1"
if out_dir.exists():
    shutil.rmtree(out_dir)
out_dir.mkdir(parents=True)

kernel = TMP / "pbam00-prelink-core-nolinkedit.macho"
orig_adt = pathlib.Path(os.environ.get("PBAM_ADT", str(ROOT / "dts/pbam_iphonex.adt")))
toml = out_dir / "unixnu.toml"
toml.write_text(
    'version = 1\n[boot]\ntimeout = 0\ndefault = "native8792"\n'
    '[ui]\ntitle = "PBAM00 iOS16 5-Kext Prelink"\n'
    '[[entry]]\nid = "native8792"\ntitle = "PBAM00 XNU8792 + 5 Apple Kexts"\n'
    'type = "xnu"\npath = "/kernel.macho"\nargs = "-v"\n'
)

fat = out_dir / "payload.fat"
with fat.open("wb") as f:
    f.truncate(0x4000000)  # 64 MiB FAT32 (64 chunks == PBAM_PACKED_MAX_CHUNKS)
subprocess.check_call(["mformat", "-i", str(fat), "-F", "-v", "PBAMPLK", "::"])
subprocess.check_call(["mmd", "-i", str(fat), "::/EFI", "::/EFI/UniXNU"])
subprocess.check_call(["mcopy", "-i", str(fat), str(toml), "::/EFI/UniXNU/unixnu.toml"])
subprocess.check_call(["mcopy", "-i", str(fat), str(kernel), "::/kernel.macho"])
subprocess.check_call(["mcopy", "-i", str(fat), str(orig_adt), "::/kernel.macho.adt"])

tiano_env = os.environ.get("PBAM_TIANO_COMPRESS")
tiano = pathlib.Path(tiano_env) if tiano_env else next((ROOT / "out/test-logs").glob("*/tools/TianoCompress"))
ramdisk_py = pathlib.Path(
    os.environ.get("PBAM_UNIXNU_RAMDISK_PY", str(ROOT / "refs/unixnu-src/scripts/unixnu/ramdisk.py"))
)
spec = importlib.util.spec_from_file_location("official_ramdisk", ramdisk_py)
rd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(rd)
rd.compressor = lambda *roots: tiano

dense = out_dir / "dense.packed"
rd.encode(fat, dense)
raw = dense.read_bytes()
print(f"V49_5KEXT_DENSE_BYTES = {len(raw)} ({len(raw)/1048576:.2f} MiB)")

p = plan(raw, 0x10082000, 0x10204000, 0x12000000, 0x13400000)
sparse_bin = out_dir / "sparse-packed.bin"
write(raw, p, sparse_bin)

decoded = out_dir / "decoded.fat"
rd.decode(sparse_bin, decoded)
assert decoded.read_bytes() == fat.read_bytes(), "FAT roundtrip mismatch!"
print("SPARSE_PACKED_V49_5KEXT_OK:", sparse_bin, sparse_bin.stat().st_size, "chunks=", len(p["entries"]))
