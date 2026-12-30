"""Opt-in v2 unit-stride DEBUG fill, NOT cryptographic or RAM ownership proof."""
from array import array
import sys
from carrier_load_witness import ranges, c_header, IMAGE_BASE, IMAGE_BYTES
PROFILE = 'expanded-carrier-load-witness-compact-v2'
VERSION = 2

def word(nonce, rva):
    if type(nonce) is not int or not 0 < nonce < 2**32 or type(rva) is not int or rva & 3 or not 0 <= rva < IMAGE_BYTES:
        raise ValueError('compact pattern args')
    return ((nonce ^ 0xa53571e9) + rva // 4) & 0xffffffff

def fill(image, nonce, spans):
    if len(image) != IMAGE_BYTES:
        raise ValueError('compact Image extent')
    word(nonce, 0)
    for a, z in spans:
        if not 0 <= a < z <= IMAGE_BYTES or (a | z) & 4095:
            raise ValueError('compact page span')
        data = array('I', (((nonce ^ 0xa53571e9) + i) & 0xffffffff for i in range(a // 4, z // 4)))
        if sys.byteorder != 'little':
            data.byteswap()
        image[a:z] = data.tobytes()

def staged_sources(core, native):
    before = '(nonce^0xa53571e9u)+(rva/4u)*0x9e3779b1u'
    if core.count(before) != 1 or native.count('PBAM_LOAD_WITNESS_RUNS,1u') != 1:
        raise ValueError('exact fresh v1 core/native source required')
    guard = '#if !defined(PBAM_CARRIER_LOAD_WITNESS_COMPACT)\n#error Explicit compact v2 DEBUG profile only\n#endif\n'
    return (guard + core.replace(before, '(nonce^0xa53571e9u)+(rva/4u)'),
            guard + native.replace('PBAM_LOAD_WITNESS_RUNS,1u', 'PBAM_LOAD_WITNESS_RUNS,2u'))
