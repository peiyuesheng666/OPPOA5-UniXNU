#!/usr/bin/env python3
"""Independent raw standard-HOB audit; no device or emulator invocation."""
from pathlib import Path
import datetime,hashlib,json,re,struct,subprocess,sys,traceback
ROOT=Path(__file__).resolve().parents[2]
E=ROOT/'out/test-logs/boot-carrier-hob-20261225T204859059823Z'
HPIN='1d50b8fc88a5af8346f0b25398f7e734aaed7cc5a6112053361685f219d98576'
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def load(p):return json.loads(Path(p).read_text())
def decode(data):
 rows=[];pos=0
 while True:
  kind,n,res=struct.unpack_from('<HHI',data,pos)
  if res or n<8 or n&7 or pos+n>len(data):raise ValueError('bad raw HOB length/header')
  row=dict(offset=pos,kind=kind,n=n,raw=data[pos:pos+n])
  if kind==3:
   row.update(zip(('type','attr','base','size'),struct.unpack_from('<IIQQ',data,pos+24)))
  elif kind==2:
   row.update(zip(('base','size','memory_type'),struct.unpack_from('<QQI',data,pos+24)))
  rows.append(row);pos+=n
  if kind==0xffff:
   if n!=8 or pos!=len(data):raise ValueError('bad terminal HOB')
   return rows

def main():
 d=ROOT/'out/test-logs'/('boot-carrier-hob-review-'+datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S%fZ'));d.mkdir()
 checks=[];m=dict(passed=False,device_access=False,xnu_executed=False,checks=checks)
 def ck(label,v):
  checks.append(dict(label=label,passed=bool(v)))
  if not v:raise AssertionError(label)
 try:
  a=load(E/'manifest.json');ck('honest model boundary',a['passed'] and not a['phone_eligible'] and not a['device_access'] and not a['physical_ownership_proven'] and not a['mmu_tested'] and not a['dxe_tested'] and a['source_pages_prot_none'])
  ck('both executions complete and equal',(E/'arm64.stdout').read_bytes()==(E/'arm64-ubsan.stdout').read_bytes() and 'positives=5 refusals=44 checks=105409' in a['result'])
  before=(E/'arm64-evidence/before.hobs').read_bytes();old=decode(before)
  plan=load(E/'placement.json');resident=[(0x10080000,0x10082000)]+plan['residents']
  image=(0x10080000,0x13400000);oldhead=(0x10204000,0x12fcc000)
  parsed={}
  for name,expected_nr,expected_na in [('after.hobs',4,3),('max-live-after.hobs',129,64)]:
   data=(E/'arm64-evidence'/name).read_bytes()
   ck(name+' ARM64/UBSan raw equality',data==(E/'arm64-ubsan-evidence'/name).read_bytes())
   rows=decode(data);parts=[r for r in rows if r['kind']==3 and r['base']<image[1] and image[0]<r['base']+r['size']]
   alloc=[r for r in rows if r['kind']==2 and r['base']<image[1] and image[0]<r['base']+r['size']]
   ck(name+' exact part/allocation counts',len(parts)==expected_nr and len(alloc)==expected_na)
   ck(name+' contiguous source coverage',parts[0]['base']==image[0] and parts[-1]['base']+parts[-1]['size']==image[1] and all(x['base']+x['size']==y['base'] for x,y in zip(parts,parts[1:])))
   ck(name+' no invented TESTED attributes',all(r['attr']==0x2003 for r in parts))
   ck(name+' only system/reserved resource types',all(r['type'] in (0,5) for r in parts))
   live=resident if name=='after.hobs' else [(image[0]+(2*i-1)*4096,image[0]+2*i*4096) for i in range(1,64)]
   expected=[];observed=[]
   for page in range(image[0],image[1],4096):
    expected.append(any(page<b and aa<page+4096 for aa,b in live))
    r=next(r for r in parts if r['base']<=page<r['base']+r['size']);observed.append(r['type']==5)
   ck(name+' every page independently matches retained union',expected==observed)
   head=oldhead if name=='after.hobs' else (image[0]+0x80000,image[0]+0x80000+48005120)
   bs=[r for r in alloc if r['memory_type']==4]
   ck(name+' single exact head allocation',len(bs)==1 and (bs[0]['base'],bs[0]['base']+bs[0]['size'])==head)
   ck(name+' head resource is exact system range',any((r['base'],r['base']+r['size'],r['type'])==(*head,0) for r in parts))
   ck(name+' no allocation in free slack',all((r['memory_type']==4 and r is bs[0]) or (r['memory_type']==0 and all(any(p['type']==5 and p['base']<=page<p['base']+p['size'] for p in parts) for page in range(r['base'],r['base']+r['size'],4096))) for r in alloc))
   # PHIT: compare memory top/bottom/free top independently of changed list end.
   ov=struct.unpack_from('<IIQQQQQ',before,8);nv=struct.unpack_from('<IIQQQQQ',data,8)
   delta=len(data)-len(before)
   ck(name+' PHIT unchanged except bounded list growth',ov[:5]==nv[:5] and nv[5]==ov[5]+delta and nv[6]==ov[6]+delta)
   parent_count=0
   for row in old[1:-1]:
    nr=next(r for r in rows if r['offset']==row['offset'])
    isparent=row['kind'] in (2,3) and row.get('base')==image[0] and row.get('size')==image[1]-image[0]
    if isparent:
     parent_count+=1;ck(name+' parent UNUSED '+str(row['kind']),nr['kind']==0xfffe and nr['raw'][2:]==row['raw'][2:])
    else:ck(name+' unrelated HOB unchanged '+str(row['offset']),nr['raw']==row['raw'])
   ck(name+' retired exactly two parents',parent_count==2)
   parsed[name]=[dict((k,v) for k,v in r.items() if k!='raw') for r in rows]
  ck('normal post list is original length plus336',len((E/'arm64-evidence/after.hobs').read_bytes())==len(before)+336)
  ck('stress post list is original length plus9264',len((E/'arm64-evidence/max-live-after.hobs').read_bytes())==len(before)+9264)
  (d/'raw-hobs-decoded.json').write_text(json.dumps(parsed,indent=2)+'\n')
  # Exact extraction identity for original upstream GCD classification, not GCD services.
  text=(E/'MuGcd.c').read_text(encoding='utf-8-sig');inc=(E/'gcd-classification.inc').read_text()
  switch=text[text.index('      switch (ResourceHob->ResourceType) {'):text.index('      if (GcdMemoryType != EfiGcdMemoryTypeNonExistent) {')]
  ck('original GCD switch unmodified in compiled fixture',switch in inc)
  ck('pinned GCD source',sha(E/'MuGcd.c')=='3d82f7ff075dc491c8934979e8153dfb112fcab39148a4559a54c301c7dd034a')
  for name,wanted in a['source_sha256'].items():ck('current tested source '+name,sha(name)==wanted)
  # Ensure the newly added publisher is not in any firmware build profile.
  profiles=list((ROOT/'uefi-pbam00/Platforms/OPPO/pbam00Pkg').rglob('*.inf'))+list((ROOT/'uefi-pbam00/Platforms/OPPO/pbam00Pkg').rglob('*.dsc'))
  ck('no INF/DSC selects new publisher',all('BootCarrierHob' not in p.read_text() for p in profiles))
  pins=load(ROOT/'out/test-logs/bound-native-image-20261225T080735627641Z/manifest.json')['source_sha256'];ck('266 original inputs pinned',len(pins)==266)
  for name,wanted in pins.items():ck('protected '+name,sha(ROOT/name)==wanted)
  ck('HOLD unchanged',sha(ROOT/'out/test-logs/PSTORE_LAYOUT_HOLD.json')==HPIN)
  ck('default kernel unchanged',sha(ROOT/'out/8792/kernel.macho')=='27ceb6c9a7a058d6f408c7b6481b2420a391ff1a22ebe2623719aef1a774fc8b')
  failed=ROOT/'out/test-logs/boot-carrier-hob-20261225T204609021283Z';ck('initial compilation failure retained',not load(failed/'manifest.json')['passed'] and 'error:' in (failed/'arm64-build.stderr').read_text())
  rows=[]
  for name in ('ARCHIVE.md','TESTS.md'):
   rr=[int(x.split()[1][1:]) for x in (ROOT/'UniXNU-pbam00/reports'/name).read_text().splitlines() if x.startswith('- R')]
   if name=='TESTS.md':ck('exact latest50',len(rr)==50)
   rows+=rr
  ck('R1..R2869 continuity',rows==list(range(1,2870)))
  ck('limitations documented','不是 DXE 可分配内存' in (ROOT/'docs/BOOT_CARRIER_HOB.md').read_text())
  m.update(passed=True,scope='Independent raw HOB/provenance audit only; no source RAM/CPU retirement, actual GCD services, full SEC/DXE/MMU, phone or XNU proof.')
 except Exception:m['error']=traceback.format_exc()
 (d/'audit-source.py').write_bytes(Path(__file__).read_bytes());(d/'manifest.json').write_text(json.dumps(m,indent=2)+'\n')
 subprocess.run([sys.executable,ROOT/'UniXNU-pbam00/scripts/report.py','[WSL本地原始HOB独立审计，非真机] '+('PASS' if m['passed'] else 'FAIL')+'；证据 '+str(d.relative_to(ROOT))+'；逐页保留并集/标准类型/旧parent UNUSED/head占用/PHIT不扩/原GCD分类器/266源/HOLD/default kernel/50轮连续性核对；未测试资源仍reserved，无设备作用或XNU证明。'],check=True,cwd=ROOT)
 print(json.dumps(dict(passed=m['passed'],checks=len(checks),evidence=str(d.relative_to(ROOT)),error=m.get('error')),indent=2));return 0 if m['passed'] else 1
if __name__=='__main__':raise SystemExit(main())
