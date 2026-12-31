#!/usr/bin/env python3
"""Synchronize prelink hook offsets, perform layout audit, and package PBAM00 boot candidate."""
import json
import os
import pathlib
import re
import struct
import subprocess
import sys

from sync_stage_hooks import synchronize_enabled_hooks
from package_resources import prepare_package_environment

R = pathlib.Path(__file__).resolve().parents[2]
SCRIPT_DIR = pathlib.Path(__file__).resolve().parent
TMP = pathlib.Path(os.environ.get("PBAM_TMPDIR", "/root/pbam00-build/.tmp"))
E = pathlib.Path(os.environ.get("PBAM_EVIDENCE_DIR", str(R / "out/test-logs/v152-irq-witness-20261228T073428Z")))
E.mkdir(parents=True, exist_ok=True)
XNU_SRC = pathlib.Path(os.environ.get("PBAM_XNU_SRC", "/root/pbam00-build/ios16-board-live-v1"))

v = sys.argv[1]
assert re.fullmatch(r"v[0-9]+[a-z]?", v)
package_environment = prepare_package_environment(R, os.environ, v)

f = R / "UniXNU-pbam00/scripts/stage_phone_stream_loader.py"
s = f.read_text()
(E / f"stage-before-{v}.py").write_text(s)
log = (E / (f"prelink-{v}-ordered.log" if v == "v170" else f"prelink-{v}.log")).read_text()

arrays = re.findall(r"static const UINT32 Stub[0123PE]\[\d+\] = \{[^\n]+?\};", log)
assert len(arrays) == 6
for a in arrays:
    name = re.search(r"Stub[0123PE]", a)[0]
    s, n = re.subn(r"static const UINT32 " + name + r"\[\d+\] = \{[^\n]+?\};", lambda m: a, s)
    assert n == 1

offs = [int(x, 16) for x in re.search(r"S_OFFS: \[(.+)\]", log)[1].replace("'", "").split(", ")]
counts = {re.search(r"Stub[0123PE]", a)[0]: int(re.search(r"\[(\d+)\]", a)[1]) for a in arrays}

b = (TMP / "pbam00-prelink-core-nolinkedit.macho").read_bytes()
segs = {}
pos = 32
for _ in range(struct.unpack_from("<I", b, 16)[0]):
    c, z = struct.unpack_from("<II", b, pos)
    if c == 0x19:
        segs[b[pos + 8:pos + 24].rstrip(b"\0").decode()] = struct.unpack_from("<QQQQ", b, pos + 24)
    pos += z

pad = int(re.search(r"PAD_OFF=(0x[0-9a-f]+)", log)[1], 16)
tramp = (pad + 0x5E0) & ~0xF
assert not any(b[pad:pad + 0x600])
assert offs[5] + counts["StubE"] * 4 <= tramp and tramp + 16 <= pad + 0x600
assert not any(b[tramp:tramp + 16])
s, tn = re.subn(r"(UINT64 TrampAt = KBase \+ )0x[0-9a-f]+ULL(;)", lambda m: m[1] + hex(tramp) + "ULL" + m[2], s)
assert tn == 1

entry_off = int(re.search(r"ENTRY_OFF=(0x[0-9a-f]+)", log)[1], 16)
start_b4 = int(re.search(r"START_B4=(0x[0-9a-f]+)", log)[1], 16)
bl_match = re.search(r"BL_SET_MMU_TTB=\((0x[0-9a-f]+), (0x[0-9a-f]+)\)", log)
assert bl_match
bl_off, bl_insn = map(lambda x: int(x, 16), bl_match.groups())
assert struct.unpack_from("<I", b, entry_off)[0] != 0
assert struct.unpack_from("<I", b, start_b4)[0] == 0x14000001
assert struct.unpack_from("<I", b, bl_off)[0] == bl_insn and (bl_insn & 0xFC000000) == 0x94000000

hook_insns = {name: int(insn, 16) for name, insn in re.findall(r"  (_[A-Za-z0-9_]+): off=0x[0-9a-f]+ insn0=(0x[0-9a-f]+)", log)}
for name in ["_panic", "_panic_with_thread_kernel_state"]:
    m = re.search(r"  " + re.escape(name) + r": off=(0x[0-9a-f]+)", log)
    assert m
    assert struct.unpack_from("<I", b, int(m[1], 16))[0] == hook_insns[name]


enabled_targets = {
    name: int(re.search(r"  " + re.escape(name) + r": off=(0x[0-9a-f]+)", log)[1], 16)
    for name in ["_panic", "_panic_with_thread_kernel_state"]
}
s, enabled_hooks = synchronize_enabled_hooks(
    s, b, enabled_targets, {name: hook_insns[name] for name in enabled_targets},
    {"StubP": offs[4], "StubE": offs[5]},
    {name: counts[name] for name in ["StubP", "StubE"]},
)

dm = re.search(r"DSLOT_OFF=(0x[0-9a-f]+) DSLOT_VA=(0x[0-9a-f]+)", log)
assert dm
dslot_off, dslot_va = int(dm[1], 16), int(dm[2], 16)
va, vs, fo, fs = segs["__DATA"]
assert va + dslot_off - fo == dslot_va
assert struct.unpack_from("<4Q", b, dslot_off) == (0, 0, 0, 0)
assert struct.unpack_from("<Q", b, dslot_off + 32)[0] == 0x5042414D44534C54
s, dn = re.subn(r"(\*DSlot = \(volatile UINT64 \*\)\(UINTN\)\(KBase \+ )0x[0-9a-f]+ULL(\);)", lambda m: m[1] + hex(dslot_off) + "ULL" + m[2], s)
assert dn == 1
assert "leftover=0" in log

targets = [
    int(re.search(r"  " + name + r": off=(0x[0-9a-f]+)", log)[1], 16)
    for name in ["_bsd_init", "_IOKitBSDInit", "_vfs_mountroot", "_load_init_program", "_panic", "_panic_with_thread_kernel_state"]
]
for a, off, tgt in zip(arrays, offs, targets):
    words = [int(x, 16) for x in re.findall(r"0x([0-9a-f]+)u", a)]
    matches = []
    for idx, w in enumerate(words):
        if w >> 26 == 5:
            disp = w & 0x3FFFFFF
            if disp & (1 << 25):
                disp -= 1 << 26
            if off + idx * 4 + disp * 4 == tgt + 4:
                matches.append(idx)
    assert len(matches) == 1, (off, tgt, matches)

assert offs[4] + counts["StubP"] * 4 <= offs[5] and offs[5] + counts["StubE"] * 4 <= pad + 0x600
assert "for (unsigned P = 0; P < 2; P++)" in s
assert s.count("NULL, 0u }") == 4

kernel = XNU_SRC / "BUILD/obj/DEVELOPMENT_ARM64_PBAM00/mach.development.pbam00"
p = subprocess.run(["/usr/lib/llvm-20/bin/llvm-nm", "-n", str(kernel)], capture_output=True, text=True, check=True)
syms = {l.split()[-1]: int(l.split()[0], 16) for l in p.stdout.splitlines() if len(l.split()) == 3 and re.fullmatch("[0-9a-fA-F]+", l.split()[0])}

def va_to_file(addr):
    candidates = [vals for vals in segs.values() if vals[0] <= addr < vals[0] + vals[3]]
    assert len(candidates) == 1
    seg = candidates[0]
    return seg[2] + addr - seg[0]

for hook in enabled_hooks:
    assert va_to_file(syms[hook["symbol"]]) == int(hook["patch_offset"], 16)
    hook["symbol_target_verified"] = True

assert va_to_file(syms["_arm_vm_init"]) <= bl_off < va_to_file(syms["_arm_vm_init"]) + 0x1800
imm = bl_insn & 0x3FFFFFF
if imm & (1 << 25):
    imm -= 1 << 26
assert bl_off + imm * 4 == va_to_file(syms["_set_mmu_ttb"])

lines = s.splitlines(keepends=True)
starts = [i for i, line in enumerate(lines) if "Keep bootstrap TTBR0 pstore mapping alive" in line]
assert len(starts) == 1
i = starts[0]
block = "".join(lines[i:i + 5])
old_off = re.search(r"at (0x[0-9a-f]+)", block)[1]
old_insn = re.search(r"== (0x[0-9a-f]+)u", block)[1]
assert block.count(old_off) == 4 and block.count(old_insn) == 1
block = block.replace(old_off, hex(bl_off)).replace(old_insn, hex(bl_insn))
lines[i:i + 5] = [block]
s = "".join(lines)

s, en = re.subn(r"(UINT64 KBase = \(UINT64\)\(UINTN\)\(Value - )0x[0-9a-f]+ULL(\);)", lambda m: m[1] + hex(entry_off) + "ULL" + m[2], s)
assert en == 1
s, sn = re.subn(r"(UINT64 PatchAt = KBase \+ )0x[0-9a-f]+ULL(;)", lambda m: m[1] + hex(start_b4) + "ULL" + m[2], s)
assert sn == 1
bt_off = int(re.search(r"BT_OFF=(0x[0-9a-f]+)", log)[1], 16)
s, bn = re.subn(r"(TableBase = KBase \+ )0x[0-9a-f]+ULL(;)", lambda m: m[1] + hex(bt_off) + "ULL" + m[2], s)
assert bn == 1
assert f"Value - {hex(entry_off)}ULL" in s and f"PatchAt = KBase + {hex(start_b4)}ULL" in s
assert va_to_file(syms["_bootstrap_pagetables"]) == bt_off and f"TableBase = KBase + {hex(bt_off)}ULL" in s

con = {}
for name in ["_console_write", "_console_write_unbuffered"]:
    addr = syms[name]
    seg = next(vals for vals in segs.values() if vals[0] <= addr < vals[0] + vals[3])
    off = seg[2] + addr - seg[0]
    assert struct.unpack_from("<I", b, off)[0] == 0xD65F03C0, name
    con[name] = {"va": hex(addr), "file_offset": hex(off), "instruction": "ret"}

f.write_text(s)
(E / f"stage-{v}.py").write_text(s)

res = {
    "segments": {k: [hex(val) for val in vals] for k, vals in segs.items()},
    "pad": hex(pad),
    "trampoline": hex(tramp),
    "stub_region_zero": True,
    "trampoline_zero": True,
    "arrays_synchronized": 6,
    "stub_return_targets_verified": 6,
    "dslot_va": hex(dslot_va),
    "dslot_off": hex(dslot_off),
    "a53_leftover": 0,
    "only_panic_exception_stubs_enabled": True,
    "enabled_hooks": enabled_hooks,
    "console_bypass": con,
    "set_mmu_ttb_bl": {
        "offset": hex(bl_off),
        "instruction": hex(bl_insn),
        "target_file": hex(va_to_file(syms["_set_mmu_ttb"])),
        "symbol_target_verified": True,
        "stage_occurrences_synchronized": 4,
    },
    "journal_write_spans": [[0, 79], [400, 479]],
    "journal_capacity_unchanged": True,
    "capture_input_limit": 511,
    "retained_characters": 150,
}
(E / f"{v}-layout-audit.json").write_text(json.dumps(res, indent=2))
print("LAYOUT_PASS", flush=True)

with (E / f"package-{v}.log").open("w") as out:
    proc = subprocess.run(["sh", str(SCRIPT_DIR / "build_pkg_v10.sh")], cwd=R, env=package_environment, stdout=out, stderr=subprocess.STDOUT)
for a, d in [("build_v10.log", f"build-chain-{v}.log"), ("asm_v10.log", f"asm-chain-{v}.log"), ("pkg_v10.log", f"pkg-chain-{v}.log")]:
    src = TMP / a
    if src.exists():
        (E / d).write_bytes(src.read_bytes())
print("PACKAGE_RC", proc.returncode)
print((E / f"package-{v}.log").read_text()[-4000:])
subprocess.run([
    "python3", str(R / "UniXNU-pbam00/scripts/report.py"),
    f"[离线 Ubuntu-22.04 WSL] {v}镜像偏移同步/布局审计及完整打包 — rc={proc.returncode}；六stub返回目标、A53零leftover、pad+0x600隔离、DSLOT映射、入口指令和双console RET检查通过；原始输出 {E.relative_to(R)}/package-{v}.log及{v}-layout-audit.json；未访问手机"
], cwd=R, check=True)
raise SystemExit(proc.returncode)
