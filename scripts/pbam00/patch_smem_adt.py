#!/usr/bin/env python3
"""Append opt-in PBAM00 SMEM metadata to a complete ADT, never replace its tree.

Only the root child count and an appended subtree change. All original node and
property bytes/offsets stay intact, including 64-bit PE property alignment.
Resource evidence comes from an explicitly supplied archived Android FDT. This
is a declaration for a later kernel diagnostic, not live mapping/RPM authority.
"""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess


def parse(data):
    """Strict bounded ADT parser; reject duplicate properties/sibling names."""
    if not isinstance(data, bytes) or len(data) > 1048576:
        raise ValueError('ADT input type/size')
    paths = {}

    def node(offset, parent, depth=0):
        if depth > 32 or offset + 8 > len(data):
            raise ValueError('ADT node bounds')
        n, c = struct.unpack_from('<II', data, offset)
        offset += 8
        if not 1 <= n <= 256 or c > 256:
            raise ValueError('ADT count')
        props = {}
        for _ in range(n):
            if offset + 36 > len(data):
                raise ValueError('ADT property bounds')
            raw, length = struct.unpack_from('<32sI', data, offset)
            offset += 36
            if b'\0' not in raw or length > len(data) - offset:
                raise ValueError('ADT property framing')
            key = raw.split(b'\0')[0].decode('ascii')
            if not key or key in props:
                raise ValueError('ADT duplicate/empty property')
            props[key] = data[offset:offset + length]
            offset += (length + 3) & ~3
            if offset > len(data):
                raise ValueError('ADT property padding')
        name = props.get('name', b'')
        if not name.endswith(b'\0') or b'\0' in name[:-1] or not 1 < len(name) <= 64:
            raise ValueError('ADT name')
        name = name[:-1].decode('ascii')
        if '/' in name:
            raise ValueError('ADT name separator')
        path = parent + '/' + name if depth else '/'
        if path in paths:
            raise ValueError('ADT duplicate path')
        paths[path] = props
        for _ in range(c):
            offset = node(offset, path.rstrip('/'), depth + 1)
        return offset

    if node(0, '') != len(data):
        raise ValueError('ADT trailing bytes')
    return paths


def resource_properties(get, rpm=False):
    """get(node,key,kind) reads FDT cells ('x') or exact string lists ('s')."""
    smem = '/soc/qcom,smem@86300000'
    sfpb = '/soc/qcom,ipc-spinlock@1905000'
    expected = [('/', 'qcom,msm-id', 'x', [338, 0]),
                ('/', 'qcom,board-id', 'x', [11, 1, 18031]),
                (smem, 'compatible', 's', ['qcom,smem']),
                (smem, 'reg-names', 's', ['smem', 'irq-reg-base', 'aux-mem1', 'smem_targ_info_reg']),
                (smem, 'reg', 'x', [0x86300000, 0x100000, 0xb011008, 4, 0x60000, 0x8000, 0x193d000, 8]),
                (sfpb, 'compatible', 's', ['qcom,ipc-spinlock-sfpb']),
                (sfpb, 'reg', 'x', [0x1905000, 0x8000]),
                (sfpb, 'qcom,num-locks', 'x', [8])]
    status_paths = ['/', '/soc', smem, sfpb]
    if rpm:
        edge = smem + '/qcom,smd-rpm'
        client = '/soc/qcom,rpm-smd'
        status_paths += [edge, client]
        expected += [(edge, 'compatible', 's', ['qcom,smd']),
                     (edge, 'qcom,smd-edge', 'x', [15]),
                     (edge, 'qcom,smd-irq-offset', 'x', [0]),
                     (edge, 'qcom,smd-irq-bitmask', 'x', [1]),
                     (edge, 'interrupts', 'x', [0, 168, 1]),
                     (client, 'compatible', 's', ['qcom,rpm-smd']),
                     (client, 'rpm-channel-name', 's', ['rpm_requests']),
                     (client, 'rpm-channel-type', 'x', [15])]
    for path in status_paths:
        if get(path, 'status', 's') not in ([], ['ok'], ['okay']):
            raise ValueError(f'disabled or unknown FDT resource status: {path}')
    for path, key, kind, value in expected:
        if get(path, key, kind) != value:
            raise ValueError(f'FDT resource mismatch: {path}:{key}')


def _node(name, props, children=()):
    props = {'name': name.encode('ascii') + b'\0', **props}
    data = struct.pack('<II', len(props), len(children))
    for key, value in props.items():
        data += struct.pack('<32sI', key.encode('ascii'), len(value))
        data += value + bytes(-len(value) % 4)
    return data + b''.join(children)


def patch(base, source_sha256, rpm=False):
    paths = parse(base)
    if paths['/'].get('compatible') != b'qcom,sdm450\0' or paths.get('/chosen', {}).get('darwin-board') != b'pbam00\0':
        raise ValueError('not a PBAM00 baseline')
    if paths['/'].get('model') != b'iPhone10,6\0' or paths['/'].get('target-type') != b'D221\0':
        raise ValueError('not the current iPhone X baseline')
    if '/pbam00-resources' in paths:
        raise ValueError('resources already present; never overwrite')
    if len(source_sha256) != 32:
        raise ValueError('FDT digest length')
    word = lambda x: struct.pack('<I', x)
    pair = lambda x, y: struct.pack('<QQ', x, y)
    children = [
        _node('smem', {'compatible': b'qcom,smem\0',
                      'primary': pair(0x86300000, 0x100000),
                      'auxiliary': pair(0x60000, 0x8000)}),
        _node('sfpb', {'compatible': b'qcom,ipc-spinlock-sfpb\0',
                      'resource': pair(0x1905000, 0x8000),
                      'qcom,num-locks': word(8), 'smem-lock-index': word(3)})]
    if rpm:
        children.append(_node('smd-rpm', {
            'compatible': b'pbam00,smd-rpm-v1\0',
            'channel-name': b'rpm_requests\0', 'edge': word(15),
            'notify-register': pair(0x0b011008, 4),
            'notify-mask': word(1), 'gic-intid': word(200)}))
    subtree = _node('pbam00-resources', {'compatible': b'pbam00,smem-metadata-v1\0',
                    'soc-id': word(338), 'source-fdt-sha256': source_sha256}, children)
    result = bytearray(base)
    n, c = struct.unpack_from('<II', result)
    if c >= 256:
        raise ValueError('root child limit')
    struct.pack_into('<I', result, 4, c + 1)
    result.extend(subtree)
    after = parse(bytes(result))
    assert all(after[path] == props for path, props in paths.items())
    assert result[:4] == base[:4] and result[8:len(base)] == base[8:]
    return bytes(result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline', type=Path)
    parser.add_argument('fdt', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--rpm', action='store_true', help='also validate/append the RPM edge declaration; not channel ownership')
    args = parser.parse_args()
    # Fail closed if either required source property is missing or differs.
    def get(path, key, kind):
        values = subprocess.check_output(['fdtget', '-d', '', '-t' + kind, str(args.fdt), path, key], text=True).split()
        return values if kind == 's' else [int(v, 16) for v in values]
    resource_properties(get, rpm=args.rpm)
    original = args.baseline.read_bytes()
    result = patch(original, hashlib.sha256(args.fdt.read_bytes()).digest(), rpm=args.rpm)
    # Never overwrite a baseline, prior candidate, or existing output.
    with args.output.open('xb') as out:
        out.write(result)
    print(f'PASS append-only ADT: {len(original)} -> {len(result)} bytes; existing bytes/offsets preserved except root child count; no device access')


if __name__ == '__main__':
    main()
