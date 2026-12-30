"""Strict offline SEC packaging comparison, accounting for normal GenFv relocation.
Not a signature/security verifier; no devices or firmware mutation.
"""
import struct, uuid
GUID = '0616d581-72e5-4291-a33e-9562ad8281a2'

def u16(b, p): return struct.unpack_from('<H', b, p)[0]
def u32(b, p): return struct.unpack_from('<I', b, p)[0]
def u64(b, p): return struct.unpack_from('<Q', b, p)[0]
def align(n, size): return (n + size - 1) & ~(size - 1)

def pe_info(data):
    assert len(data) >= 64 and data[:2] == b'MZ'
    p = u32(data, 60)
    assert data[p:p+4] == b'PE\0\0' and u16(data, p+4) == 0xaa64
    opt = p + 24
    assert u16(data, opt) == 0x20b and u16(data, p+20) >= 160
    sections = []
    for i in range(u16(data, p+6)):
        s = opt + u16(data, p+20) + 40*i
        name, virtual_size, rva, size, off = struct.unpack_from('<8sIIII', data, s)
        assert off + size <= len(data)
        sections.append(dict(name=name.rstrip(b'\0').decode(), rva=rva,
                             virtual_size=virtual_size, size=size, offset=off))
    return dict(optional=opt, image_base=u64(data, opt+24), entry=u32(data, opt+16),
                reloc_rva=u32(data, opt+112+5*8), reloc_size=u32(data, opt+116+5*8),
                sections=sections)

def rva_offset(info, rva, size=1):
    matches = [s['offset'] + rva - s['rva'] for s in info['sections']
               if s['rva'] <= rva and rva + size <= s['rva'] + s['size']]
    assert len(matches) == 1, ('unmapped RVA', hex(rva), size)
    return matches[0]

def pe_section(ffs):
    assert len(ffs) >= 24 and not ffs[19] & 1
    assert int.from_bytes(ffs[20:23], 'little') == len(ffs)
    pos, found = 24, []
    while pos < len(ffs):
        size = int.from_bytes(ffs[pos:pos+3], 'little')
        assert size >= 4 and size != 0xffffff and pos + size <= len(ffs)
        kind = ffs[pos+3]
        if kind == 0x10:
            found.append((pos+4, pos+size))
        else:
            assert kind == 0x19, ('unexpected section', kind)
            assert not any(ffs[pos+4:pos+size]), 'nonzero padding'
        pos = align(pos+size, 4)
    assert pos == len(ffs) and len(found) == 1
    return found[0]

def verify(fd, ffs_input, stripped, unstripped, base=0x20000000):
    assert fd[40:44] == b'_FVH' and u64(fd, 32) == len(fd) == 0xe0000
    assert not sum(struct.unpack('<' + 'H'*(u16(fd, 48)//2), fd[:u16(fd, 48)])) & 0xffff
    assert u32(fd, 44) & 0x800, 'erase polarity must be one'
    pos = align(u16(fd, 48), 8)
    matches = []
    guid = uuid.UUID(GUID).bytes_le
    while pos + 24 <= len(fd) and fd[pos:pos+24] != b'\xff'*24:
        n = int.from_bytes(fd[pos+20:pos+23], 'little')
        assert n >= 24 and n != 0xffffff and pos+n <= len(fd)
        if fd[pos:pos+16] == guid:
            matches.append((pos, fd[pos:pos+n]))
        pos = align(pos+n, 8)
    assert len(matches) == 1
    off, live = matches[0]
    assert len(live) == len(ffs_input) and live[18] == ffs_input[18] == 3
    assert ffs_input[:16] == guid and live[23] == (ffs_input[23] ^ 0xff)
    assert (sum(live[:24])-live[17]-live[23]) & 255 == 0
    begin, end = pe_section(ffs_input)
    assert pe_section(live) == (begin, end)
    assert ffs_input[begin:end] == stripped
    src, orig, target = pe_info(stripped), pe_info(unstripped), pe_info(live[begin:end])
    expected_base = base + off + begin
    assert target['image_base'] == expected_base
    assert src['image_base'] == orig['image_base'] == 0
    assert src['entry'] == orig['entry'] == target['entry']
    assert src['reloc_size'] == 0 and orig['reloc_size'] > 0
    for s in src['sections']:
        if s['name'] == '.reloc':
            assert s['size'] == 0
            continue
        other = [t for t in orig['sections'] if t['name'] == s['name']]
        assert len(other) == 1 and other[0] == s
        t = other[0]
        assert stripped[s['offset']:s['offset']+s['size']] == unstripped[t['offset']:t['offset']+t['size']]
    expected = bytearray(stripped)
    struct.pack_into('<Q', expected, src['optional']+24, expected_base)
    start = rva_offset(orig, orig['reloc_rva'], orig['reloc_size'])
    stop = start + orig['reloc_size']
    pos, applied, padding = start, [], 0
    while pos < stop:
        page, n = struct.unpack_from('<II', unstripped, pos)
        assert n >= 8 and not n & 1 and pos+n <= stop
        for r in range(pos+8, pos+n, 2):
            entry = u16(unstripped, r)
            kind, rva = entry >> 12, page + (entry & 4095)
            if kind == 0:
                padding += 1
                continue
            assert kind == 10, ('unexpected relocation type', kind)
            where = rva_offset(src, rva, 8)
            assert where not in [t['offset'] for t in applied], 'duplicate relocation'
            old = u64(expected, where)
            assert old + expected_base < 2**64
            struct.pack_into('<Q', expected, where, old+expected_base)
            applied.append(dict(rva=rva, offset=where, before=old, after=old+expected_base))
        pos += n
    assert pos == stop and applied
    expected_ffs = bytearray(ffs_input)
    expected_ffs[23] ^= 0xff
    expected_ffs[begin:end] = expected
    assert bytes(expected_ffs) == live, 'unexplained FFS/PE byte difference'
    branch = u32(fd, 0)
    assert branch >> 26 == 5
    imm = branch & 0x3ffffff
    if imm & 0x2000000: imm -= 0x4000000
    assert base + imm*4 == expected_base + src['entry']
    return dict(ffs_offset=off, pe_offset=off+begin, image_base=expected_base,
                entry_physical=expected_base+src['entry'], entry_rva=src['entry'],
                relocations=applied, relocation_padding=padding,
                scope='all FFS bytes equal after erase-state inversion, declared image-base and DIR64 fixups only')
