import os, pathlib, struct, subprocess

TMP = pathlib.Path(os.environ.get("PBAM_TMPDIR", "/root/pbam00-build/.tmp"))
XNU_SRC = pathlib.Path(os.environ.get("PBAM_XNU_SRC", "/root/pbam00-build/ios16-board-live-v1"))
k = str(XNU_SRC / "BUILD/obj/DEVELOPMENT_ARM64_PBAM00/mach.development.pbam00")
data = pathlib.Path(k).read_bytes()
ncmds = struct.unpack_from("<I", data, 16)[0]
pos = 32; segs = {}; symoff = nsyms = stroff = strsize = 0; entry_va = 0
for _ in range(ncmds):
    cmd, cs = struct.unpack_from("<II", data, pos)
    if cmd == 0x19:
        nm = data[pos+8:pos+24].rstrip(b"\0").decode()
        va, vs, fo, fs = struct.unpack_from("<QQQQ", data, pos+24)
        segs[nm] = (va, vs, fo, fs)
    elif cmd == 0x2:
        symoff, nsyms, stroff, strsize = struct.unpack_from("<IIII", data, pos+8)
    elif cmd == 0x5:
        entry_va = struct.unpack_from("<Q", data, pos + 16 + 32*8)[0]
    pos += cs

kbase = segs["__TEXT"][0]
by_name = {}
for i in range(nsyms):
    sx, nt, ns, nd, nv = struct.unpack_from("<IBBHQ", data, symoff + i*16)
    if nv and sx < strsize:
        end = data.find(b"\0", stroff + sx)
        by_name[data[stroff+sx:end].decode("ascii", "replace")] = nv

entry_off = entry_va - kbase
# Find START_B_PLUS4 (second 0x14000001 after entry_off)
b4s = [off for off in range(entry_off + 0x1a00, entry_off + 0x2200, 4) if struct.unpack_from("<I", data, off)[0] == 0x14000001]
start_b4 = b4s[-1]

# Find BL_SET_MMU_TTB inside _arm_vm_init
set_ttb = by_name["_set_mmu_ttb"]
vm_va = by_name["_arm_vm_init"]
bl_ttb = None
for va in range(vm_va, vm_va + 0x1800, 4):
    off = va - kbase
    w = struct.unpack_from("<I", data, off)[0]
    if (w & 0xfc000000) == 0x94000000:
        imm = w & 0x03ffffff
        if imm & 0x02000000: imm -= 0x04000000
        if va + (imm << 2) == set_ttb:
            bl_ttb = (off, w)

# Use the exact stub reservation selected by the A53 veneer allocator.
# This avoids choosing a different, still-large residual zero run after veneers
# have been spread across multiple independently bounded executable sections.
layout_path = TMP / "live-v1/a53-patch-layout.json"
layout = __import__("json").loads(layout_path.read_text())
pad_off = int(layout["pad_off"])
assert layout["stub_bytes"] == 0x600
assert not any(data[pad_off:pad_off+0x600]), "reserved stub region is not zero-filled"
assert pad_off >= segs["__TEXT_EXEC"][2] and pad_off+0x600 <= segs["__TEXT_EXEC"][2]+segs["__TEXT_EXEC"][3]
best_run = (0x600, pad_off)

d_va, d_vs, d_fo, d_fs = segs["__DATA"]
dslot_va = by_name["_pbam_dslot_buf"]
dslot_off = d_fo + (dslot_va - d_va)
assert d_va <= dslot_va and dslot_va + 0x100 <= d_va + d_fs, "pbam_dslot_buf not in file-backed __DATA"
assert struct.unpack_from("<4Q", data, dslot_off) == (0, 0, 0, 0)
assert struct.unpack_from("<Q", data, dslot_off + 32)[0] == 0x5042414d44534c54
bt_off = by_name["_bootstrap_pagetables"] - kbase

print(f"ENTRY_OFF={hex(entry_off)} START_B4={hex(start_b4)} BT_OFF={hex(bt_off)}")
print(f"BL_SET_MMU_TTB=({hex(bl_ttb[0])}, {hex(bl_ttb[1])})")
print(f"PAD_OFF={hex(pad_off)} (free={best_run[0]}B) DSLOT_OFF={hex(dslot_off)} DSLOT_VA={hex(dslot_va)}")

hooks = {}
for nm in ("_bsd_init", "_IOKitBSDInit", "_vfs_mountroot", "_load_init_program", "_panic", "_panic_with_thread_kernel_state"):
    va = by_name[nm]; off = va - kbase; w = struct.unpack_from("<I", data, off)[0]
    hooks[nm] = (off, w)
    print(f"  {nm}: off={hex(off)} insn0={hex(w)}")

out_dir = TMP / "live-v1"
def asm_stub(name, va, asm_src, syms):
    s = out_dir / f"v28_{name}.S"; o = out_dir / f"v28_{name}.o"
    e = out_dir / f"v28_{name}.elf"; b = out_dir / f"v28_{name}.bin"
    s.write_text(asm_src)
    subprocess.check_call(["aarch64-linux-gnu-as", str(s), "-o", str(o)])
    ld_cmd = ["aarch64-linux-gnu-ld", "-Ttext", hex(va), "--defsym", f"_data_slot={hex(dslot_va)}"]
    for k_, v_ in syms.items(): ld_cmd += ["--defsym", f"{k_}={hex(v_)}"]
    ld_cmd += [str(o), "-o", str(e)]
    subprocess.check_call(ld_cmd)
    subprocess.check_call(["aarch64-linux-gnu-objcopy", "-O", "binary", str(e), str(b)])
    raw_b = b.read_bytes()
    raw_b += b"\0" * ((4 - len(raw_b) % 4) % 4)
    return struct.unpack("<" + "I"*(len(raw_b)//4), raw_b)

def make_entry(name, stub_off, delta, nm):
    off, insn0 = hooks[nm]
    ws = asm_stub(name, kbase + stub_off, f"""
.text
.global _start
_start:
  adrp x9, _data_slot
  add  x9, x9, :lo12:_data_slot
  ldr  x10, [x9, #0]
  cbz  x10, 2f
  add  x10, x10, #{delta}
  adr  x11, .Lline
  mov  x12, #80
1:
  ldrb w13, [x11], #1
  strb w13, [x10], #1
  subs x12, x12, #1
  b.ne 1b
  dsb  sy
2:
  .word {hex(insn0)}
  b    _tgt
.balign 8
.Lline:
  .space 80
""", {"_tgt": kbase + off + 4})[:-20]
    print(f"static const UINT32 {name}[{len(ws)}] = {{ " + ", ".join(f"0x{w:08x}u" for w in ws) + " };")

s_offs = [pad_off + 0x0, pad_off + 0xc0, pad_off + 0x180, pad_off + 0x240, pad_off + 0x300, pad_off + 0x400]
make_entry("Stub0", s_offs[0], 0,   "_bsd_init")
make_entry("Stub1", s_offs[1], 80,  "_IOKitBSDInit")
make_entry("Stub2", s_offs[2], 160, "_vfs_mountroot")
make_entry("Stub3", s_offs[3], 240, "_load_init_program")

poff, pinsn = hooks["_panic"]
wp = asm_stub("StubP", kbase + s_offs[4], f"""
.text
.global _start
_start:
  adrp x9, _data_slot
  add  x9, x9, :lo12:_data_slot
  ldr  x10, [x9, #24]
  cbnz x10, .Lhave_base
  ldr  x10, [x9, #0]
  cbz  x10, .Lret
.Lhave_base:
  add  x10, x10, #320
  adr  x11, .Lline
  mov  x12, #80
1:
  ldrb w13, [x11], #1
  strb w13, [x10], #1
  subs x12, x12, #1
  b.ne 1b
  adr  x11, .Lpfx
  mov  x12, #11
2:
  ldrb w13, [x11], #1
  strb w13, [x10], #1
  subs x12, x12, #1
  b.ne 2b
  cbz  x0, .Ldone
  mov  x11, x0
  mov  x12, #68
3:
  ldrb w13, [x11], #1
  cbz  w13, .Ldone
  cmp  w13, #0x20
  b.lo 4f
  cmp  w13, #0x7e
  b.hi 4f
  b    5f
4:
  mov  w13, #0x20
5:
  strb w13, [x10], #1
  subs x12, x12, #1
  b.ne 3b
.Ldone:
  dsb  sy
.Lret:
  .word {hex(pinsn)}
  b    _panic_ret
.balign 8
.Lpfx:
  .ascii "XNU-PANIC: "
.balign 8
.Lline:
  .space 80
""", {"_panic_ret": kbase + poff + 4})[:-20]
print(f"static const UINT32 StubP[{len(wp)}] = {{ " + ", ".join(f"0x{w:08x}u" for w in wp) + " };")

eoff, einsn = hooks["_panic_with_thread_kernel_state"]
we = asm_stub("StubE", kbase + s_offs[5], f"""
.text
.global _start
_start:
  adrp x9, _data_slot
  add  x9, x9, :lo12:_data_slot
  ldr  x10, [x9, #24]
  cbnz x10, .Lhave_base
  ldr  x10, [x9, #0]
  cbz  x10, .Lret
.Lhave_base:
  add  x10, x10, #480
  mov  x15, x10
  adr  x11, .Lpfx
  mov  x12, #5
1:
  ldrb w13, [x11], #1
  strb w13, [x10], #1
  subs x12, x12, #1
  b.ne 1b
  cbz  x0, .Lline49
  mov  x11, x0
  mov  x12, #74
2:
  ldrb w13, [x11], #1
  cbz  w13, .Lline49
  cmp  w13, #0x20
  b.lo 3f
  cmp  w13, #0x7e
  b.hi 3f
  b    4f
3:
  mov  w13, #0x20
4:
  strb w13, [x10], #1
  subs x12, x12, #1
  b.ne 2b
.Lline49:
  cbz  x1, .Ldone
  add  x10, x15, #80
  adr  x15, .Lhex
  mov  w13, #'P'
  strb w13, [x10], #1
  mov  w13, #'C'
  strb w13, [x10], #1
  mov  w13, #'='
  strb w13, [x10], #1
  ldr  x11, [x1, #264]
  mov  x12, #60
5:
  lsr  x13, x11, x12
  and  x13, x13, #0xf
  ldrb w14, [x15, x13]
  strb w14, [x10], #1
  subs x12, x12, #4
  b.ge 5b
  mov  w13, #' '
  strb w13, [x10], #1
  mov  w13, #'L'
  strb w13, [x10], #1
  mov  w13, #'R'
  strb w13, [x10], #1
  mov  w13, #'='
  strb w13, [x10], #1
  ldr  x11, [x1, #248]
  mov  x12, #60
6:
  lsr  x13, x11, x12
  and  x13, x13, #0xf
  ldrb w14, [x15, x13]
  strb w14, [x10], #1
  subs x12, x12, #4
  b.ge 6b
  mov  w13, #' '
  strb w13, [x10], #1
  mov  w13, #'F'
  strb w13, [x10], #1
  mov  w13, #'A'
  strb w13, [x10], #1
  mov  w13, #'R'
  strb w13, [x10], #1
  mov  w13, #'='
  strb w13, [x10], #1
  ldr  x11, [x1, #280]
  mov  x12, #60
7:
  lsr  x13, x11, x12
  and  x13, x13, #0xf
  ldrb w14, [x15, x13]
  strb w14, [x10], #1
  subs x12, x12, #4
  b.ge 7b
  mov  w13, #' '
  strb w13, [x10], #1
  mov  w13, #'E'
  strb w13, [x10], #1
  mov  w13, #'S'
  strb w13, [x10], #1
  mov  w13, #'R'
  strb w13, [x10], #1
  mov  w13, #'='
  strb w13, [x10], #1
  ldr  w11, [x1, #288]
  mov  x12, #28
8:
  lsr  x13, x11, x12
  and  x13, x13, #0xf
  ldrb w14, [x15, x13]
  strb w14, [x10], #1
  subs x12, x12, #4
  b.ge 8b
.Ldone:
  dsb  sy
.Lret:
  .word {hex(einsn)}
  b    _exc_ret
.balign 8
.Lpfx:
  .ascii "EXC: "
.Lhex:
  .ascii "0123456789abcdef"
""", {"_exc_ret": kbase + eoff + 4})
print(f"static const UINT32 StubE[{len(we)}] = {{ " + ", ".join(f"0x{w:08x}u" for w in we) + " };")
print("S_OFFS:", [hex(x) for x in s_offs])
