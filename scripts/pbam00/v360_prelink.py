#!/usr/bin/env python3
"""Prelink PBAM00 XNU 8792.81.2 with 12 iOS 16.3 (20D47) Apple kexts (incl. IOHIDFamily)."""
import os
import pathlib
import struct
import subprocess

ROOT = pathlib.Path(__file__).resolve().parents[2]
SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
DST = pathlib.Path(os.environ.get("PBAM_XNU_SRC", "/root/pbam00-build/ios16-board-live-v1"))
TMP = pathlib.Path(os.environ.get("PBAM_TMPDIR", "/root/pbam00-build/.tmp"))
TMP.mkdir(parents=True, exist_ok=True)

# Byte-preservingly remove unused AMFI dependency from IOHIDFamily in a temp copy.
# NEVER modify stock.arm64.
stock_path = pathlib.Path(os.environ.get("PBAM_STOCK_KC", str(ROOT / "out/8792/20D47/stock.arm64")))
patched_stock = TMP / "stock-20D47-nohidamfi.arm64"
sbuf = bytearray(stock_path.read_bytes())

pos = 32
pi_off = pi_size = None
for _ in range(struct.unpack_from("<I", sbuf, 16)[0]):
    c, cs = struct.unpack_from("<II", sbuf, pos)
    if c == 0x19:
        nm = sbuf[pos + 8:pos + 24].split(b"\0", 1)[0].decode()
        if nm == "__PRELINK_INFO":
            spos = pos + 72
            for _ in range(struct.unpack_from("<I", sbuf, pos + 64)[0]):
                sn = sbuf[spos:spos + 16].split(b"\0", 1)[0].decode()
                sa, ss, so = struct.unpack_from("<QQI", sbuf, spos + 32)
                if sn == "__info":
                    pi_off, pi_size = so, ss
                spos += 80
    pos += cs
assert pi_off is not None, "__PRELINK_INFO.__info not found"

hid_key = b"<key>CFBundleIdentifier</key><string>com.apple.iokit.IOHIDFamily</string>"
hidx = sbuf.find(hid_key, pi_off, pi_off + pi_size)
assert hidx >= 0, "IOHIDFamily not found in __PRELINK_INFO"
libs_idx = sbuf.find(b"<key>OSBundleLibraries</key>", hidx, hidx + 8000)
libs_end = sbuf.find(b"</dict>", libs_idx)
assert 0 <= libs_idx < libs_end
needle = b"<key>com.apple.driver.AppleMobileFileIntegrity</key><string>1.0.2</string>"
nidx = sbuf.find(needle, libs_idx, libs_end)
assert nidx >= 0, f"AMFI dep not found in IOHIDFamily libs: {sbuf[libs_idx:libs_end]!r}"
# Replace with spaces so total file size and every offset stay byte-identical.
sbuf[nidx:nidx + len(needle)] = b" " * len(needle)
assert len(sbuf) == stock_path.stat().st_size
patched_stock.write_bytes(sbuf)
print(f"PATCHED_STOCK_OK off={hex(nidx)} len={len(needle)} total={len(sbuf)}", flush=True)

plk = TMP / "pbam00-prelink-core.macho"
for p in (plk, plk.with_suffix(".json")):
    if p.exists():
        p.unlink()

emit_prelink = pathlib.Path(
    os.environ.get(
        "PBAM_EMIT_PRELINK",
        str(ROOT / "refs/XnuPrelink-c9082c97af3e5445dbce5e1739d24dfa225c0042/emit_prelink.py"),
    )
)
subprocess.check_call([
    "python3", str(emit_prelink),
    "--kernel", str(DST / "BUILD/obj/DEVELOPMENT_ARM64_PBAM00/mach.development.pbam00"),
    "--prelinked", str(patched_stock),
    "--root", "com.apple.kec.pthread", "--root", "com.apple.kec.corecrypto",
    "--root", "com.apple.kext.CoreTrust", "--root", "com.apple.iokit.IOStorageFamily",
    "--root", "com.apple.filesystems.hfs.kext", "--root", "com.apple.iokit.IOSurface",
    "--root", "com.apple.filesystems.apfs",
    "--root", "com.apple.AppleFSCompression.AppleFSCompressionTypeZlib",
    "--root", "com.apple.kec.Compression",
    "--root", "com.apple.iokit.IOHIDFamily",
    "--root", "com.apple.iokit.IOHIDEventDriver",
    "--root", "com.apple.iokit.IOHIDEventDriverSafeBoot",
    "--slide", "0x4000000", "--output", str(plk),
])

# Verify HID Pointing/Consumer/System Control Driver personality survived prelink
_vb = plk.read_bytes()
_pos = 32
_pi = b""
for _ in range(struct.unpack_from("<I", _vb, 16)[0]):
    _c, _cs = struct.unpack_from("<II", _vb, _pos)
    if _c == 0x19 and _vb[_pos + 8:_pos + 24].split(b"\0", 1)[0] == b"__PRELINK_INFO":
        _sp = _pos + 72
        for _ in range(struct.unpack_from("<I", _vb, _pos + 64)[0]):
            _sn = _vb[_sp:_sp + 16].split(b"\0", 1)[0]
            _sa, _ss, _so = struct.unpack_from("<QQI", _vb, _sp + 32)
            if _sn == b"__info":
                _pi = _vb[_so:_so + _ss]
            _sp += 80
    _pos += _cs
_cnt = _pi.count(b"HID Pointing/Consumer/System Control Driver")
assert _cnt >= 1, f"HID Pointing/Consumer/System Control Driver missing from __PRELINK_INFO! count={_cnt}"
print(f"HID_SAFEBOOT_PERSONALITY_OK count={_cnt}", flush=True)

buf = bytearray(plk.read_bytes())
ncmds = struct.unpack_from("<I", buf, 16)[0]
pos = 32
for _ in range(ncmds):
    c, cs = struct.unpack_from("<II", buf, pos)
    if c == 0x19:
        nm = buf[pos + 8:pos + 24].rstrip(b"\0").decode()
        va, vs, fo, fs = struct.unpack_from("<QQQQ", buf, pos + 24)
        if nm == "__LINKEDIT":
            buf[fo:fo + fs] = b"\0" * fs
    pos += cs
(TMP / "pbam00-prelink-core-nolinkedit.macho").write_bytes(buf)

subprocess.check_call(["python3", str(SCRIPT_DIR / "patch_a53_843419.py")])
subprocess.check_call(["python3", str(SCRIPT_DIR / "gen_v28_stubs.py")])
subprocess.check_call(["python3", str(SCRIPT_DIR / "pack_v49_5kext.py")])
