"""Non-cryptographic DEBUG source fill; never a RAM ownership grant."""
from pathlib import Path
import struct
IMAGE_BASE=0x10080000
IMAGE_BYTES=0x3380000
SOURCE_RVA=0x2000
STARTUP_RVA=0x1780000
SHIM_RVA=0x1d33000
MAX_SHIM=0x188000
PAGE=4096
PIN='out/test-logs/sparse-packed-carrier-20261225T201242409344Z/sparse-packed.bin'

def ranges(root):
    p=Path(root)/PIN
    with p.open('rb') as f:header=f.read(24+8*16)
    magic,size,chunk,count=struct.unpack_from('<8sQII',header)
    if (magic,size,chunk,count)!=(b'UNXNFAT1',0x1000000,0x100000,16):
        raise ValueError('pinned sparse format')
    live=[(0,SOURCE_RVA),(STARTUP_RVA,STARTUP_RVA+4),
          (SHIM_RVA,SHIM_RVA+MAX_SHIM),(SOURCE_RVA,SOURCE_RVA+24+8*count)]
    for i in range(count):
        off,n=struct.unpack_from('<II',header,24+8*i)
        if not n or off<24+8*count or off+n>IMAGE_BYTES-SOURCE_RVA:raise ValueError('resident bounds')
        live.append((SOURCE_RVA+off,SOURCE_RVA+off+n))
    pages=set()
    for a,z in live:
        if not 0<=a<z<=IMAGE_BYTES:raise ValueError('live span')
        pages.update(range(a//PAGE,(z+PAGE-1)//PAGE))
    out=[]
    for page in range(IMAGE_BYTES//PAGE):
        if page in pages:continue
        a=page*PAGE
        if out and out[-1][1]==a:out[-1]=(out[-1][0],a+PAGE)
        else:out.append((a,a+PAGE))
    if not out or len(out)>64:raise ValueError('bounded witness range table')
    return out

def word(nonce,rva):
    if not 0<nonce<2**32 or rva&3 or not 0<=rva<IMAGE_BYTES:raise ValueError('pattern args')
    return ((nonce ^ 0xa53571e9) + ((rva//4)*0x9e3779b1))&0xffffffff

def fill(image,nonce,spans):
    if len(image)!=IMAGE_BYTES:raise ValueError('Image extent')
    # Array batches avoid a Python object per word across the entire source.
    from array import array
    import sys
    for start,end in spans:
        a=array('I',(((nonce ^ 0xa53571e9)+(i*0x9e3779b1))&0xffffffff for i in range(start//4,end//4)))
        if sys.byteorder!='little':a.byteswap()
        image[start:end]=a.tobytes()


def c_header(spans):
    return '#pragma once\n/* Page-bounded DEBUG source fill; excludes every resident, prefix/startup and MAX Shim. */\n#define PBAM_LOAD_WITNESS_RUNS '+str(len(spans))+'u\nstatic const unsigned PbamLoadWitnessRanges[PBAM_LOAD_WITNESS_RUNS][2]={\n'+''.join(' {0x%xu,0x%xu},\n'%(a,z) for a,z in spans)+'};\n'
