from pathlib import Path
import sys,json,hashlib,struct,importlib.util,subprocess,os
R=Path(os.environ.get('PBAM_REPO_ROOT', Path(__file__).resolve().parents[2])).resolve()
E=Path(os.environ.get('PBAM_EVIDENCE_DIR', str(R/'out/test-logs/v152-irq-witness-20261228T073428Z')))
os.chdir(R)
W=Path(os.environ.get('PBAM_TMPDIR', '/root/pbam00-build/.tmp'))/'v330-candidate-audit';W.mkdir(parents=True,exist_ok=True)
fstype=subprocess.check_output(['findmnt','-n','-T',str(W),'-o','FSTYPE'],text=True).strip()
assert fstype not in ('tmpfs','ramfs'),fstype
print('WORK_DISK',fstype,flush=True)
os.environ['TMPDIR']=str(W)
sys.path.insert(0,str(R/'UniXNU-pbam00/scripts'))
from a35_image import unpack
sha=lambda b:hashlib.sha256(b).hexdigest()
P=R/'out/test-logs/phone-stream-probe-candidate-20261230T052230914329Z'
m=json.loads((P/'manifest.json').read_text())
b=(P/'sec-uefi-boot.img').read_bytes()
assert sha(b)==m['boot_sha256']
print('BOOT_SHA256',sha(b),flush=True)
u=unpack(b)
D=R/m['data'];d=json.loads((D/'manifest.json').read_text())
assert sha(u.image)==d['source_image_sha256']
assert u.image==(D/'expanded-carrier.Image').read_bytes()
assert sha(u.tail)==m['appended_dtb_sha256']
assert sha(u.ramdisk)==m['ramdisk_sha256']
for span in d['resident_spans']:
    a=int(span['start'],16)-0x10080000;z=int(span['end'],16)-0x10080000
    assert sha(u.image[a:z])==span['sha256'],span['name']
print('BOOT_GZIP_AND_RESIDENT_SPANS_MATCH',len(d['resident_spans']),flush=True)
raw=u.image[0x2000:]
assert raw[:8]==b'UNXNFAT1'
packed=W/'candidate-resident-packed.bin';packed.write_bytes(raw)
spec=importlib.util.spec_from_file_location('official_ramdisk',R/'refs/unixnu-src/scripts/unixnu/ramdisk.py')
rd=importlib.util.module_from_spec(spec);spec.loader.exec_module(rd)
rd.compressor=lambda *roots:R/'out/test-logs/packed-carrier-fit-20261225T201011932366Z/tools/TianoCompress'
fat=W/'candidate-decoded.fat';rd.decode(packed,fat)
k=W/'candidate-kernel.macho'
subprocess.run(['mcopy','-o','-i',str(fat),'::/kernel.macho',str(k)],check=True)
kb=k.read_bytes();switches=json.loads((E/'v330-switches.json').read_text())
assert sha(kb)==switches['sha256']
segs=[];pos=32
for _ in range(struct.unpack_from('<I',kb,16)[0]):
    cmd,size=struct.unpack_from('<II',kb,pos)
    assert size>=8 and pos+size<=len(kb)
    if cmd==0x19:segs.append(struct.unpack_from('<QQQQ',kb,pos+24))
    pos+=size
syms={l.split()[-1]:int(l.split()[0],16) for l in (E/'v330-symbols.log').read_text().splitlines() if len(l.split())==3}
flags={}
for name,want in [('_pbam_irq_diag_enabled',0),('_pbam_exec_diag_enabled',0),('_pbam_compact_diag_enabled',1)]:
    va=syms[name];sp=[s for s in segs if s[0]<=va<s[0]+s[3]];assert len(sp)==1
    off=sp[0][2]+va-sp[0][0];value=struct.unpack_from('<I',kb,off)[0]
    assert value==want,(name,value,want)
    flags[name]={'offset':hex(off),'value':value}
print('CANDIDATE_KERNEL_SHA256',sha(kb),flush=True)
print('ACTUAL_FLAGS',json.dumps(flags),flush=True)
res={'passed':True,'scope':'offline byte identity only; no phone execution or service initialization proof','boot_sha256':sha(b),'kernel_sha256':sha(kb),'resident_spans_verified':len(d['resident_spans']),'flags':flags,'work_fstype':fstype}
(E/'v330-final-candidate-audit.json').write_text(json.dumps(res,indent=2)+'\n')
subprocess.run(['python3',str(R/'UniXNU-pbam00/scripts/report.py'),f'[离线 Ubuntu-22.04 WSL/非真机] v330最终boot候选解压与内核身份核验 — rc=0；实际gzip/驻留块/FAT提取kernel与开关值均通过；boot_sha256={sha(b)} kernel_sha256={sha(kb)}；证据v330-final-candidate-audit.json；未访问设备'],cwd=R,check=True)
print('PASS_OFFLINE_CANDIDATE_IDENTITY',flush=True)
