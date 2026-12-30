"""Experimental placement of EXISTING UNXNFAT1 chunks around a retained hole.
This is numeric/container work only, NOT a physical memory/firmware publisher.
The official packed consumer permits bounded, non-contiguous chunk offsets.
All callers still owe full copy/ownership, live-reference, MMU and DMA evidence.
"""
import struct
HEADER=struct.Struct('<8sQII')
ENTRY=struct.Struct('<II')
PAGE=4096
LIMIT=1<<32
def align(n,a):return (n+a-1)&-a
def plan(data,source_base,low_end,high_start,source_end):
    if not all(type(x) is int and 0<x<=LIMIT and x%PAGE==0 for x in (source_base,low_end,high_start,source_end)):
        raise ValueError('page-aligned 32-bit source bank bounds required')
    if not source_base<low_end<=high_start<source_end or source_end-source_base>256*1024*1024:
        raise ValueError('ordered bounded source banks required')
    if len(data)<HEADER.size:raise ValueError('short header')
    magic,size,chunk,count=HEADER.unpack_from(data)
    if magic!=b'UNXNFAT1' or not size or size%512 or size>1024**3 or chunk!=1024*1024 or count!=(size+chunk-1)//chunk:
        raise ValueError('packed geometry')
    # Exact bounded search for <=20 chunks; deterministic greedy packing for 21..64 chunks.
    if not 1<=count<=64 or len(data)<HEADER.size+count*ENTRY.size:
        raise ValueError('at most sixty-four chunks')
    metadata=HEADER.size+count*ENTRY.size
    entries=[ENTRY.unpack_from(data,HEADER.size+i*ENTRY.size) for i in range(count)]
    for i,(a,n) in enumerate(entries):
        if a<metadata or n<8 or a+n>len(data):raise ValueError('chunk bounds')
        if any(a<b+z and b<a+n for b,z in entries[:i]):raise ValueError('aliased chunks')
    padded=[align(n,8) for _,n in entries]
    low_capacity=low_end-source_base-align(metadata,8)
    high_capacity=source_end-high_start
    needed=sum(padded)-high_capacity
    if count<=20:
        # Deterministic exhaustive subset selection, retaining all original bytes.
        sums=[0]*(1<<count);best=None
        for mask in range(1<<count):
            if mask:
                bit=mask&-mask;sums[mask]=sums[mask^bit]+padded[bit.bit_length()-1]
            n=sums[mask]
            if needed<=n<=low_capacity and (best is None or (n,mask)<best):best=(n,mask)
        if best is None:raise ValueError('packed chunks do not fit outside head')
        low_mask=best[1]
    else:
        # Deterministic largest-first greedy fill into low bank until high bank fits.
        order=sorted(range(count),key=lambda i:(-padded[i],i))
        low_mask=0;low_sum=0
        for i in order:
            if low_sum<needed and low_sum+padded[i]<=low_capacity:
                low_mask|=1<<i;low_sum+=padded[i]
        if not (needed<=low_sum<=low_capacity):
            raise ValueError('packed chunks do not fit outside head')
    low=align(metadata,8);high=high_start-source_base;relocated=[]
    for i,(_,n) in enumerate(entries):
        if low_mask&(1<<i):offset=low;low+=padded[i]
        else:offset=high;high+=padded[i]
        relocated.append((offset,n))
    residents=[(source_base,source_base+metadata)]+[(source_base+a,source_base+a+n) for a,n in relocated]
    if any(a<high_start and low_end<b for a,b in residents):raise AssertionError('head overlap')
    return dict(source_base=source_base,source_end=source_end,head=(low_end,high_start),
        header=data[:HEADER.size],entries=relocated,original_entries=entries,residents=residents,
        logical_bytes=size,metadata_bytes=metadata,low_used=low,high_used=high-(high_start-source_base),
        unchanged_chunk_payloads=True,ownership_proven=False,phone_eligible=False)
def write(data,p,destination):
    # Caller chooses a NEW ordinary local file. Never accepts a device path.
    from pathlib import Path
    destination=Path(destination)
    if destination.exists() or destination.is_symlink():raise ValueError('new local output required')
    with destination.open('xb') as stream:
        stream.write(p['header'])
        for entry in p['entries']:stream.write(ENTRY.pack(*entry))
        for (old,n),(new,z) in zip(p['original_entries'],p['entries']):
            if n!=z:raise ValueError('chunk length changed')
            stream.seek(new);stream.write(data[old:old+n])
        stream.truncate(p['source_end']-p['source_base'])
