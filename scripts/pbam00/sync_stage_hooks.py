#!/usr/bin/env python3
"""Synchronize only enabled panic rows from byte-verified prelink metadata."""
import re
import struct

HOOKS = ((41, 'StubP', '_panic'),
         (0, 'StubE', '_panic_with_thread_kernel_state'))


def synchronize_enabled_hooks(source, kernel, targets, instructions, offsets, counts):
    """Return updated source and evidence; never write files or enable other rows."""
    names = {symbol for _, _, symbol in HOOKS}
    stubs = {stub for _, stub, _ in HOOKS}
    if not isinstance(source, str) or not isinstance(kernel, bytes):
        raise ValueError('hook source/kernel type')
    if set(targets) != names or set(instructions) != names:
        raise ValueError('exact panic/exception targets required')
    if set(offsets) != stubs or set(counts) != stubs:
        raise ValueError('exact enabled stub metadata required')
    records = []
    for phase, stub, symbol in HOOKS:
        target, instruction, offset, count = (
            targets[symbol], instructions[symbol], offsets[stub], counts[stub])
        if any(type(value) is not int for value in (target, instruction, offset, count)):
            raise ValueError('integer hook metadata required')
        if not (0 <= target <= 0xffffffff and target % 4 == 0 and target + 4 <= len(kernel)):
            raise ValueError('hook target bounds/alignment')
        if not (0 < instruction <= 0xffffffff and
                struct.unpack_from('<I', kernel, target)[0] == instruction):
            raise ValueError('hook instruction differs from actual kernel')
        if not (0 <= offset <= 0xffffffff and offset % 4 == 0 and
                1 <= count <= 1024 and offset + count * 4 <= len(kernel)):
            raise ValueError('hook stub bounds/alignment/count')
        if any(kernel[offset:offset + count * 4]):
            raise ValueError('hook stub region must be empty')
        pattern = re.compile(
            r'(\{\s*' + str(phase) + r'u, )'
            r'(0x[0-9a-f]+)u, (0x[0-9a-f]+)u, (0x[0-9a-f]+)u'
            r'(, 0u, ' + stub + r', )(\d+)u(\s*\})')
        matches = list(pattern.finditer(source))
        if len(matches) != 1:
            raise ValueError('exactly one enabled ' + stub + ' row required')
        match = matches[0]
        replacement = (match[1] + hex(target) + 'u, ' + hex(instruction) + 'u, '
                       + hex(offset) + 'u' + match[5] + str(count) + 'u' + match[7])
        records.append({'symbol': symbol, 'phase': phase, 'stub': stub,
                        'patch_offset': hex(target), 'expected_instruction': hex(instruction),
                        'stub_offset': hex(offset), 'stub_words': count,
                        'kernel_instruction_verified': True,
                        'previous_patch_offset': match[2],
                        'previous_expected_instruction': match[3]})
        source = source[:match.start()] + replacement + source[match.end():]
    spans = [(targets[symbol], targets[symbol] + 4) for _, _, symbol in HOOKS]
    spans += [(offsets[stub], offsets[stub] + counts[stub] * 4) for _, stub, _ in HOOKS]
    if any(a < d and c < b for index, (a, b) in enumerate(spans)
           for c, d in spans[index + 1:]):
        raise ValueError('enabled hook/stub spans overlap')
    return source, records
