"""Partial, offline ADT for recorded 18031. Do not export Android bootargs or IDs."""
import subprocess, struct
from pathlib import Path

def cells(f,path,key):
    return tuple(int(x,16) for x in subprocess.check_output(['fdtget','-tx',f,path,key]).split())

def node(name, props, *children):
    items={'name':name,**props}
    result=struct.pack('<II',len(items),len(children))
    for key,value in items.items():
        if isinstance(value,str): value=value.encode('ascii')+b'\0'
        if len(key)>31: raise ValueError(key)
        result+=struct.pack('<32sI',key.encode('ascii'),len(value))+value+bytes(-len(value)%4)
    return result+b''.join(children)

def align_wide_properties(data):
    """Keep standard 4-byte ADT framing, align PE's uint64 dereferences.

    Tree base must itself be 8-byte aligned. Harmless named zero-length
    properties provide a 36-byte (4 mod8) parity adjustment where required;
    raw unframed padding would violate the ADT parser and is NEVER inserted.
    This fixes representation only, not hardware completeness or driver support.
    """
    def parse(offset, depth=0):
        if depth>32 or offset+8>len(data): raise ValueError('ADT node bounds')
        count,children=struct.unpack_from('<II',data,offset);offset+=8
        if count>256 or children>256: raise ValueError('ADT count bound')
        props=[]
        for _ in range(count):
            if offset+36>len(data): raise ValueError('ADT property bounds')
            key,length=struct.unpack_from('<32sI',data,offset);offset+=36
            if b'\0' not in key or length>len(data)-offset: raise ValueError('ADT property')
            key=key.split(b'\0',1)[0].decode('ascii')
            props.append((key,data[offset:offset+length]));offset+=(length+3)&~3
        nodes=[]
        for _ in range(children):
            child,offset=parse(offset,depth+1);nodes.append(child)
        return (props,nodes),offset
    tree,end=parse(0)
    if end!=len(data): raise ValueError('ADT trailing bytes')
    def emit(tree,base):
        props,children=tree;result=bytearray(8);count=0;pad=0
        existing={key for key,_ in props}
        def prop(key,value):
            nonlocal count
            result.extend(struct.pack('<32sI',key.encode('ascii'),len(value)))
            result.extend(value);result.extend(bytes(-len(value)%4));count+=1
        for key,value in props:
            if key in ('reg','ranges','dram-base','dram-size') and value and len(value)%8==0:
                if (base+len(result)+36)%8:
                    name='pbam00-pad-'+str(pad);pad+=1
                    if name in existing: raise ValueError('alignment property collision')
                    prop(name,b'')
                assert (base+len(result)+36)%8==0
            prop(key,value)
        struct.pack_into('<II',result,0,count,len(children))
        for child in children:result.extend(emit(child,base+len(result)))
        return bytes(result)
    return emit(tree,0)

def wide(*x): return struct.pack('<'+'Q'*len(x),*x)
def word(x): return struct.pack('<I',x)
def words(*x): return struct.pack('<'+'I'*len(x),*x)

def contiguous_dram(ranges):
    """Validate geometry, never a free/owned-RAM grant. Do not bridge holes."""
    if not ranges:
        raise ValueError('empty DRAM geometry')
    first = end = None
    for base, size in ranges:
        if (type(base) is not int or type(size) is not int or
                base < 0 or size <= 0 or base >= 1 << 64 or
                size >= 1 << 64 or base + size > 1 << 64 or
                base % 4096 or size % 4096):
            raise ValueError('invalid DRAM extent')
        if end is not None and base != end:
            raise ValueError('DRAM extents must be ordered and exactly adjacent')
        if first is None:
            first = base
        end = base + size
    if end - first >= 1 << 64:
        raise ValueError('DRAM span does not fit u64')
    return first, end - first

def fdt_dram_geometry(f):
    """Read the archived board's two-cell geometry; reserved RAM stays reserved."""
    if cells(f,'/','#address-cells') != (2,) or cells(f,'/','#size-cells') != (2,):
        raise ValueError('unsupported root address/size cells')
    # This experimental board-specific path requires the observed /memory node.
    # Reject extra banks in other root nodes instead of silently ignoring them.
    children = subprocess.check_output(['fdtget','-l',f,'/'],text=True).splitlines()
    memory_nodes = []
    for child in children:
        kind = subprocess.check_output(
            ['fdtget','-ts','-d','',f,'/'+child,'device_type'],text=True).strip()
        if kind == 'memory':
            memory_nodes.append(child)
    if memory_nodes != ['memory']:
        raise ValueError('requires exactly the observed /memory node')
    kind = subprocess.check_output(['fdtget','-ts',f,'/memory','device_type'],text=True).strip()
    props = subprocess.check_output(['fdtget','-p',f,'/memory'],text=True).splitlines()
    if kind != 'memory':
        raise ValueError('not a memory node')
    if 'status' in props:
        state = subprocess.check_output(['fdtget','-ts',f,'/memory','status'],text=True).strip()
        if state not in ('ok','okay'):
            raise ValueError('memory node disabled')
    values = cells(f,'/memory','reg')
    if len(values) % 4:
        raise ValueError('invalid memory/reg tuple')
    ranges = [((values[i] << 32) | values[i+1],
               (values[i+2] << 32) | values[i+3])
              for i in range(0,len(values),4)]
    return contiguous_dram(ranges)

def build(f, *, include_dram_geometry=False):
    if cells(f,'/','qcom,board-id')!=(11,1,18031) or cells(f,'/','qcom,msm-id')!=(338,0): raise ValueError('not 18031')
    gic='/soc/interrupt-controller@b000000'
    timer='/soc/timer@b120000'
    for path,expected in ((gic,'qcom,msm-qgic2'),(timer,'arm,armv7-timer-mem'),('/soc/timer','arm,armv8-timer'),('/psci','arm,psci-1.0')):
        if expected not in subprocess.check_output(['fdtget','-ts',f,path,'compatible'],text=True).split(): raise ValueError(path)
    method=subprocess.check_output(['fdtget','-ts',f,'/psci','method'],text=True).strip()
    base,ds,cpu,cs=cells(f,gic,'reg')
    t,ts=cells(f,timer,'reg')
    hz,=cells(f,'/soc/timer','clock-frequency')
    if (base,ds,cpu,cs,t,ts,hz,method)!=(0xb000000,4096,0xb002000,4096,0xb120000,4096,19200000,'smc') or cells(f,timer,'clock-frequency')!=(hz,): raise ValueError('unexpected peripherals')
    if any(cells(f,'/cpus/cpu@0','reg')): raise ValueError('cpu0')
    ppis=cells(f,'/soc/timer','interrupts')
    if ppis != (1,2,0xff08,1,3,0xff08,1,4,0xff08,1,1,0xff08): raise ValueError('unexpected arch timer PPIs')
    dim={'#address-cells':word(2),'#size-cells':word(2)}
    chosen = {'psci-method':method,'darwin-board':'pbam00'}
    if include_dram_geometry:
        dram_base, dram_size = fdt_dram_geometry(f)
        chosen.update({'dram-base':wide(dram_base),'dram-size':wide(dram_size)})
    raw=node('device-tree',dict(dim,model='PBAM00',compatible='qcom,sdm450'),
        node('chosen',chosen),
        node('cpus',{},node('cpu0',{'device_type':'cpu','reg':word(0),'cpu-id':word(0),'state':'running','timebase-frequency':word(hz)})),
        node('arch-timer-evidence',{'fdt-ppi-cells':words(*ppis)}),
        node('arm-io',dict(dim,device_type='sdm450',ranges=wide(0,base,t+ts-base)),
            node('gic',{'device_type':'interrupt-controller','interrupt-controller':'master','compatible':'qcom,msm-qgic2','reg':wide(0,ds,cpu-base,cs)}),
            node('timer',{'device_type':'timer','compatible':'arm,armv7-timer-mem','reg':wide(t-base,ts)})))
    return align_wide_properties(raw)

if __name__=='__main__':
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('fdt',type=Path)
    parser.add_argument('output',type=Path)
    parser.add_argument('--dram-geometry',action='store_true',
                        help='Experimental metadata only; still a partial, non-bootable ADT')
    args = parser.parse_args()
    args.output.write_bytes(build(args.fdt,include_dram_geometry=args.dram_geometry))
