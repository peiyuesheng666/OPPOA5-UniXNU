#!/usr/bin/env python3
"""End-to-end offline build, prelink, vtable audit, package, and byte-identity check for PBAM00 v369."""
import hashlib
import json
import os
import pathlib
import re
import shutil
import struct
import subprocess

R = pathlib.Path(__file__).resolve().parents[2]
SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
E = pathlib.Path(os.environ.get("PBAM_EVIDENCE_DIR", str(R / "out/test-logs/v152-irq-witness-20261228T073428Z")))
E.mkdir(parents=True, exist_ok=True)
S = pathlib.Path(os.environ.get("PBAM_XNU_SRC", "/root/pbam00-build/ios16-board-live-v1"))
TMP = pathlib.Path(os.environ.get("PBAM_TMPDIR", "/root/pbam00-build/.tmp"))
K = S / "BUILD/obj/DEVELOPMENT_ARM64_PBAM00/mach.development.pbam00"
v = os.environ.get("PBAM_VERSION_TAG", "v369")
PREV_SHA = os.environ.get("PBAM_PREV_BOOT_SHA", "47dcebe44b1184803863cf0125f67cc1148fe07e6f71e7cf59da180880a32000")

with (E / f"build-{v}.log").open("w") as out:
    brc = subprocess.run(["python3", str(SCRIPT_DIR / "rebuild.py")], cwd=R, stdout=out, stderr=subprocess.STDOUT).returncode
subprocess.run([
    "python3", str(R / "UniXNU-pbam00/scripts/report.py"),
    f"[离线 Ubuntu-22.04 WSL] {v} build-{v}.log — rc={brc}；未访问手机"
], cwd=R, check=True)
print(f"BUILD_RC={brc}", flush=True)
if brc:
    print((E / f"build-{v}.log").read_text()[-6000:], flush=True)
    raise SystemExit(brc)

nm = subprocess.run(["/usr/lib/llvm-20/bin/llvm-nm", "-n", str(K)], capture_output=True, text=True, check=True).stdout
(E / f"{v}-symbols.log").write_text(nm)
syms = [
    (int(l.split()[0], 16), l.split()[2])
    for l in nm.splitlines()
    if len(l.split()) == 3 and re.fullmatch(r"[0-9a-fA-F]+", l.split()[0])
]
symmap = {a: n for a, n in syms}
symvals = set(symmap.values())
for req_sym in [
    "_pbam_hid_tune", "_pbam_edge_err", "_pbam_hid_debug_dump",
    "_pbam_hid_inject_swipe", "_pbam_hid_inject_tap",
    "_pbam_mfb_vbl_sent", "_pbam_mfb_reg_mask", "_pbam_mfb_en_mask", "_pbam_mfb_dump_calls",
    "_pbam_sb_task", "_pbam_ipc_bb2sb_cnt", "_pbam_ipc_bb_user_cnt",
    "_pbam_start_usb_serial", "_pbam_usb_putc", "_pbam_usb_puts",
    "_pbam_usb_stage", "_pbam_usb_id", "_pbam_usb_ev", "_pbam_usb_tx", "_pbam_usb_reboot_req",
    "_pbam_start_touch_i2c", "_pbam_touch_hid_start", "_pbam_touch_hid_emit",
    "_pbam_hid_ready", "_pbam_hid_drv", "_pbam_hid_disp", "_pbam_hid_edge",
    "_pbam_hid_flags", "_pbam_hid_rcnt", "_pbam_hid_reports", "_pbam_hid_err",
    "__ZTV18PbamTouchHidDevice", "__ZTV19PbamEmmcBlockDevice",
    "__ZTV19IOMobileFramebuffer", "__ZTV9AppleCLCD", "__ZTV19IONetworkController",
    "__ZN8OSAction9_DispatchEPS_5IORPC",
    "__ZN9IOService20SetProperties_InvokeE5IORPCP15OSMetaClassBasePFiS2_P12OSDictionaryE",
    "_pbam_start_display", "_pbam_touch_mode", "_pbam_touch_id", "_pbam_touch_ev",
]:
    assert req_sym in symvals, f"MISSING SYMBOL: {req_sym}"
print("ALL_REQUIRED_SYMBOLS_OK", flush=True)

kb = K.read_bytes()

def parse_segs(buf):
    segs = []
    pos = 32
    ncmds = struct.unpack_from("<I", buf, 16)[0]
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<II", buf, pos)
        if cmd == 0x19:
            name = buf[pos + 8:pos + 24].split(b"\0", 1)[0].decode()
            vmaddr, vmsize, fileoff, filesize = struct.unpack_from("<QQQQ", buf, pos + 24)
            segs.append((name, vmaddr, vmsize, fileoff, filesize))
        pos += cmdsize
    return segs

def va2off(segs, va):
    for _, vmaddr, vmsize, fileoff, filesize in segs:
        if vmaddr <= va < vmaddr + filesize:
            return fileoff + (va - vmaddr)
    return None

ksegs = parse_segs(kb)

with (E / f"prelink-{v}.log").open("w") as out:
    prc = subprocess.run(["python3", str(SCRIPT_DIR / "v360_prelink.py")], cwd=R, stdout=out, stderr=subprocess.STDOUT).returncode
print(f"PRELINK_RC={prc}", flush=True)
plog = (E / f"prelink-{v}.log").read_text()
if prc:
    print(plog[-6000:], flush=True)
    raise SystemExit(prc)
assert "HID_SAFEBOOT_PERSONALITY_OK" in plog, "HID_SAFEBOOT_PERSONALITY_OK missing!"
print("HID_SAFEBOOT_PERSONALITY_OK", flush=True)

dm = re.search(r"DSLOT_OFF=(0x[0-9a-f]+) DSLOT_VA=(0x[0-9a-f]+)", plog)
assert dm, f"DSLOT missing in prelink log:\n{plog[-2000:]}"
dslot_off, dslot_va = int(dm[1], 16), int(dm[2], 16)
cm = re.search(r"chunks=\s*(\d+)", plog)
print(f"PRELINK_CHUNKS={cm[1] if cm else 'MISSING'} DSLOT_OFF={hex(dslot_off)} DSLOT_VA={hex(dslot_va)}", flush=True)
assert cm and int(cm[1]) <= 65, f"chunks exceeded 65: {cm[1] if cm else None}"

p_nl = TMP / "pbam00-prelink-core-nolinkedit.macho"
b = bytearray(p_nl.read_bytes())
nl_segs = parse_segs(b)

def tramp_target(va):
    off = va2off(ksegs, va)
    if off is None:
        return None
    w0, w1 = struct.unpack_from("<II", kb, off)
    if w0 == 0x58000050 and w1 == 0xD61F0200:
        return struct.unpack_from("<Q", kb, off + 8)[0]
    return None

def audit_vtable(cls_sym, base_va, nslots, label):
    cls_vt = int(next(l.split()[0] for l in nm.splitlines() if l.endswith(" " + cls_sym)), 16)
    cls_off = va2off(ksegs, cls_vt)
    base_off = va2off(nl_segs, base_va)
    assert base_off is not None, f"{label}: cannot map base_va {hex(base_va)}"
    mismatches = []
    pure = []
    cls_short = re.sub(r"^\d+", "", cls_sym.replace("__ZTV", ""))
    for i in range(nslots):
        pv = struct.unpack_from("<Q", kb, cls_off + 16 + i * 8)[0]
        iv = struct.unpack_from("<Q", b, base_off + 16 + i * 8)[0]
        sn = symmap.get(pv, "?")
        if "cxa_pure_virtual" in sn:
            pure.append((i, sn))
        if cls_short in sn:
            continue
        pt = tramp_target(pv)
        actual = pt if pt is not None else pv
        if actual != iv:
            mismatches.append((i, sn, hex(pv), hex(pt) if pt else None, hex(iv)))
    assert not pure, f"{label} PURE VIRTUALS: {pure}"
    assert not mismatches, f"{label} VTABLE MISMATCHES: {mismatches}"
    print(f"ALL_{nslots}_{label}_VTABLE_SLOTS_MATCH_20D47_OK", flush=True)

audit_vtable("__ZTV19PbamEmmcBlockDevice", 0xFFFFFFF00AC7FF08, 190, "EMMC")
audit_vtable("__ZTV18PbamTouchHidDevice", 0xFFFFFFF00ACC7AC8, 207, "HID")

gmc_off = va2off(nl_segs, 0xFFFFFFF00BA5D7A0)
assert gmc_off is not None, "IOHIDDevice::gMetaClass 0xfffffff00ba5d7a0 unmapped!"
print("IOHID_GMETACLASS_ADDR_OK", flush=True)

res = {}
for name in ["_pbam_irq_diag_enabled", "_pbam_exec_diag_enabled", "_pbam_compact_diag_enabled"]:
    va = int(next(l.split()[0] for l in nm.splitlines() if l.endswith(" " + name)), 16)
    off = va2off(nl_segs, va)
    assert off is not None, f"cannot map {name}"
    val = 1 if name == "_pbam_compact_diag_enabled" else 0
    struct.pack_into("<I", b, off, val)
    res[name] = {"va": hex(va), "off": hex(off), "val": val}
p_nl.write_bytes(b)
res["sha256"] = hashlib.sha256(b).hexdigest()
(E / f"{v}-switches.json").write_text(json.dumps(res, indent=2) + "\n")

with (E / f"{v}-repack-switches.log").open("w") as out:
    rrc = subprocess.run(["python3", str(SCRIPT_DIR / "pack_v49_5kext.py")], cwd=R, stdout=out, stderr=subprocess.STDOUT).returncode
subprocess.run([
    "python3", str(R / "UniXNU-pbam00/scripts/report.py"),
    f"[离线 Ubuntu-22.04 WSL] {v}预链接+190槽EMMC+207槽HID审计+重打包 — rc={rrc} chunks={cm[1]}；证据{v}-switches.json；非真机"
], cwd=R, check=True)
assert rrc == 0

pkg_rc = subprocess.run(["python3", str(SCRIPT_DIR / "sync_audit_package.py"), v], cwd=R).returncode
assert pkg_rc == 0
pkg_log = (E / f"package-{v}.log").read_text()
m_cand = re.search(r'"candidate_path":\s*"([^"]+)"', pkg_log)
m_sha = re.search(r'"boot_sha256":\s*"([0-9a-f]{64})"', pkg_log)
assert m_cand and m_sha
cand_path, boot_sha = m_cand.group(1), m_sha.group(1)
if PREV_SHA:
    assert boot_sha != PREV_SHA, f"candidate SHA equals previous {PREV_SHA}!"

new_audit = (SCRIPT_DIR / "audit_candidate.py").read_text().replace("v330", v)
new_audit, n_dir = re.subn(r"phone-stream-probe-candidate-[0-9TZ]+", pathlib.Path(cand_path).parent.name, new_audit)
assert n_dir == 1
audit_py = E / f"audit_{v}_candidate.py"
audit_py.write_text(new_audit)
W = TMP / f"{v}-candidate-audit"
if W.exists():
    shutil.rmtree(W, ignore_errors=True)
ap = subprocess.run(["python3", "-u", str(audit_py)], cwd=R, capture_output=True, text=True,
                    env={**os.environ, "PBAM_REPO_ROOT": str(R)}, timeout=60)
print(f"FINAL_AUDIT_RC={ap.returncode}", flush=True)
if ap.stdout:
    print(ap.stdout, flush=True)
if ap.stderr:
    print(ap.stderr, flush=True)
assert ap.returncode == 0
audit_res = json.loads((E / f"{v}-final-candidate-audit.json").read_text())
assert audit_res["passed"] and audit_res["boot_sha256"] == boot_sha
subprocess.run([
    "python3", str(R / "UniXNU-pbam00/scripts/report.py"),
    f"[离线 Ubuntu-22.04 WSL] {v}最终候选字节身份审计PASS — sha256={boot_sha[:16]}... {cand_path}；证据{v}-final-candidate-audit.json；未访问手机"
], cwd=R, check=True)
print(f"FINAL_CANDIDATE_PATH={cand_path}", flush=True)
print(f"BOOT_SHA256={boot_sha}", flush=True)
print(f"{v.upper()}_STEP1_ALL_DONE_OK", flush=True)
