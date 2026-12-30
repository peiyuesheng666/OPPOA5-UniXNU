import pathlib, struct

def decode_adrp_page(va: int, w: int) -> int:
    assert (w & 0x9f000000) == 0x90000000
    immlo = (w >> 29) & 0x3
    immhi = (w >> 5) & 0x7ffff
    imm = (immhi << 2) | immlo
    if imm & (1 << 20):
        imm -= (1 << 21)
    return (va & ~0xfff) + (imm << 12)

def encode_adrp(va: int, rd: int, target_page: int) -> int:
    assert (target_page & 0xfff) == 0
    delta_pages = (target_page - (va & ~0xfff)) >> 12
    assert -(1 << 20) <= delta_pages < (1 << 20), f"ADRP out of range: {hex(va)} -> {hex(target_page)}"
    imm = delta_pages & 0x1fffff
    immlo = imm & 0x3
    immhi = (imm >> 2) & 0x7ffff
    w = 0x90000000 | (immlo << 29) | (immhi << 5) | (rd & 0x1f)
    assert decode_adrp_page(va, w) == target_page, f"ADRP roundtrip mismatch at {hex(va)}"
    return w

def encode_b(src_va: int, dst_va: int) -> int:
    delta = dst_va - src_va
    assert (delta & 3) == 0 and -(1 << 27) <= delta < (1 << 27), f"B out of range: {hex(src_va)} -> {hex(dst_va)}"
    return 0x14000000 | ((delta >> 2) & 0x03ffffff)

def patch_843419(macho_path: str):
    p = pathlib.Path(macho_path)
    buf = bytearray(p.read_bytes())
    ncmds = struct.unpack_from("<I", buf, 16)[0]
    pos = 32
    segs = {}
    exec_sects = []
    for _ in range(ncmds):
        cmd, cs = struct.unpack_from("<II", buf, pos)
        if cmd == 0x19:  # LC_SEGMENT_64
            nm = buf[pos+8:pos+24].rstrip(b"\0").decode()
            va, vs, fo, fs = struct.unpack_from("<QQQQ", buf, pos+24)
            segs[nm] = (va, vs, fo, fs)
            nsects = struct.unpack_from("<I", buf, pos+64)[0]
            so = pos + 72
            for _s in range(nsects):
                snm = buf[so:so+16].rstrip(b"\0").decode(errors="ignore")
                sva, ssz, sfo = struct.unpack_from("<QQI", buf, so+32)
                sflags = struct.unpack_from("<I", buf, so+64)[0]
                if nm in ("__TEXT_EXEC", "__PLK_TEXT_EXEC") and (sflags & 0x80000400):
                    exec_sects.append((nm, snm, sva, ssz, sfo))
                so += 80
        pos += cs

    kbase = segs["__TEXT"][0]
    te_va, te_vs, te_fo, te_fs = segs["__TEXT_EXEC"]
    assert (te_va - kbase) == te_fo, f"unexpected TEXT_EXEC mapping: va={hex(te_va)} kbase={hex(kbase)} fo={hex(te_fo)}"

    # Collect vulnerable ADRP sites first, then allocate veneers across verified
    # zero runs in executable sections. Keep one 0x600-byte reservation for
    # gen_v28_stubs.py and never let the pool cross a section/run boundary.
    sites = []
    zero_runs = []
    for nm, snm, sva, ssz, sfo in exec_sects:
        run_start = None
        for off_in in range(0, ssz, 4):
            fo = sfo + off_in
            if not any(buf[fo:fo+4]):
                if run_start is None: run_start = fo
            elif run_start is not None:
                zero_runs.append((run_start, fo, nm, snm))
                run_start = None
            va = sva + off_in
            if (va & 0xfff) not in (0xff8, 0xffc): continue
            w = struct.unpack_from("<I", buf, fo)[0]
            if (w & 0x9f000000) == 0x90000000:
                sites.append((nm, snm, va, fo, w & 0x1f, decode_adrp_page(va, w)))
        if run_start is not None: zero_runs.append((run_start, sfo + ssz, nm, snm))
    zero_runs = [(lo,hi,nm,snm) for lo,hi,nm,snm in zero_runs if nm=="__TEXT_EXEC" and hi-lo>=0x600]
    assert sites, "no vulnerable ADRP sites found"
    viable = []
    for lo, hi, nm, snm in zero_runs:
        pad = (lo + 15) & ~15
        end = hi & ~3
        if end - pad >= 0x600: viable.append((end-lo, lo, hi, pad, nm, snm))
    assert viable, "no executable zero run can hold the 0x600-byte stub reservation"
    _, pad_lo, pad_hi, pad_off, pad_seg, pad_sect = max(viable)
    # Allocate first from the selected run after the immutable stub reservation,
    # then from other independently verified executable zero runs.
    assert not any(buf[pad_off:pad_off+0x600]), "stub reservation not zero"
    pools = [(pad_off + 0x600, pad_hi & ~3, pad_seg, pad_sect)]
    for lo, hi, nm, snm in zero_runs:
        if lo == pad_lo and hi == pad_hi: continue
        a = (lo + 3) & ~3; z = hi & ~3
        if z - a >= 8: pools.append((a, z, nm, snm))
    # Preserve the loader's existing absolute start trampoline reservation.
    reserved = [(0x3ffa40,0x3ffa50)]
    safe_pools=[]
    for lo,hi,nm,snm in pools:
        spans=[(lo,hi)]
        for a,z in reserved:
            next_spans=[]
            for x,y in spans:
                if x<z and a<y:
                    if x<a: next_spans.append((x,a))
                    if z<y: next_spans.append((z,y))
                else: next_spans.append((x,y))
            spans=next_spans
        safe_pools.extend((x,y,nm,snm) for x,y in spans if y-x>=8)
    pools=safe_pools
    assert pools, "no safe veneer pool"
    pool_index = 0
    veneer_fo = pools[0][0]
    veneer_start_fo = veneer_fo
    veneer_ranges = []
    site_audit = []
    patched_by_seg = {}
    for nm, snm, va, fo, rd, target_page in sites:
        while pool_index < len(pools):
            lo, hi, pool_seg, pool_sect = pools[pool_index]
            veneer_fo = max(veneer_fo, lo)
            if ((kbase + veneer_fo) & 0xfff) in (0xff8, 0xffc): veneer_fo += 8
            if veneer_fo + 8 <= hi: break
            pool_index += 1
            if pool_index < len(pools): veneer_fo = pools[pool_index][0]
        assert pool_index < len(pools), f"veneer capacity exhausted after {sum(patched_by_seg.values())}/{len(sites)} at {hex(veneer_fo)}"
        assert not any(buf[veneer_fo:veneer_fo+8]), "veneer target is not zero"
        assert pool_seg=="__TEXT_EXEC", "pool requires explicit VA/file mapping"
        v_va = kbase + veneer_fo
        new_adrp = encode_adrp(v_va, rd, target_page)
        b_back = encode_b(v_va + 4, va + 4)
        b_to_v = encode_b(va, v_va)
        struct.pack_into("<II", buf, veneer_fo, new_adrp, b_back)
        struct.pack_into("<I", buf, fo, b_to_v)
        key = f"{nm}.{snm}"
        patched_by_seg[key] = patched_by_seg.get(key, 0) + 1
        veneer_ranges.append((veneer_fo, veneer_fo + 8))
        site_audit.append({"source_va":va,"source_file":fo,"register":rd,"target_page":target_page,"veneer_file":veneer_fo,"veneer_va":v_va,"section":key})
        veneer_fo += 8

    assert not any(buf[pad_off:pad_off+0x600]), "stub reservation was overwritten"
    for lo, hi in veneer_ranges:
        assert not (lo < pad_off+0x600 and hi > pad_off), "veneer overlaps stub reservation"
    tmp = pathlib.Path(__import__("os").environ.get("PBAM_TMPDIR", "/root/pbam00-build/.tmp"))
    (tmp / "live-v1").mkdir(parents=True, exist_ok=True)
    (tmp / "live-v1/a53-patch-layout.json").write_text(
        __import__("json").dumps({"pad_off": pad_off, "stub_bytes": 0x600,
          "veneer_count": len(sites), "veneer_ranges": [[a,b] for a,b in veneer_ranges], "pools":pools,"reserved":reserved,"sites":site_audit}, indent=2))

    # Post-check: zero ADRP left at 0xff8/0xffc in any scanned executable section
    leftover = 0
    for nm, snm, sva, ssz, sfo in exec_sects:
        for off_in in range(0, ssz, 4):
            va = sva + off_in
            if (va & 0xfff) in (0xff8, 0xffc):
                w = struct.unpack_from("<I", buf, sfo + off_in)[0]
                if (w & 0x9f000000) == 0x90000000:
                    leftover += 1
    assert leftover == 0, f"leftover ADRP@ff8/ffc: {leftover}"

    total = sum(patched_by_seg.values())
    p.write_bytes(buf)
    print(f"A53_843419_PATCHED: total={total} leftover=0 stub_pad_off={hex(pad_off)} stub_reserved=0x600 veneer_ranges={[(hex(a),hex(b)) for a,b in veneer_ranges]} by_sect={patched_by_seg}")

if __name__ == "__main__":
    import os
    patch_843419(os.path.join(os.environ.get("PBAM_TMPDIR", "/root/pbam00-build/.tmp"), "pbam00-prelink-core-nolinkedit.macho"))
