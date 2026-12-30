#!/usr/bin/env python3
"""Independent system-QEMU carrier evidence audit. No devices or emulator."""
from pathlib import Path
import datetime,hashlib,json,re,struct,subprocess,sys,traceback
from audit_boot_carrier_hob_round import decode
ROOT=Path(__file__).resolve().parents[2]
HPIN='1d50b8fc88a5af8346f0b25398f7e734aaed7cc5a6112053361685f219d98576'
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def load(p):return json.loads(Path(p).read_text())
FORBIDDEN={'msr','smc','hvc','dc','ic','tlbi','sys','sysl'}
def instructions(asm):
 return re.findall('^[ \t]*[0-9a-f]+:[ \t]+[0-9a-f]{8}[ \t]+([a-z][a-z0-9.]*)[ \t]*(.*)$',asm,re.M)
def main():
 E=(ROOT/sys.argv[1]).resolve()
 d=ROOT/'out/test-logs'/('boot-carrier-native-review-'+datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S%fZ'));d.mkdir()
 m=dict(passed=False,device_access=False,xnu_executed=False,checks=[])
 def ck(label,ok):
  m['checks'].append(dict(label=label,passed=bool(ok)))
  if not ok:raise AssertionError(label)
 try:
  a=load(E/'manifest.json');r=load(E/'system-result.json')
  ck('successful synthetic model only',a['passed'] and a['simulation_only'] and not any(a[k] for k in ['device_access','phone_eligible','phone_ownership_proven','dma_clearance_proven','guard_executed','xnu_executed']))
  ck('all commands obey expected status',all((c['returncode']!=0 if c.get('expected_refusal') else c['returncode']==0) for c in a['commands']))
  ck('default and release explicitly refused',sum(c.get('expected_refusal',False) for c in a['commands'])==2)
  ck('terminal observed with no fault',r['passed'] and not r['failure_line'] and r['phase']==6 and r['done']==0x4341525249455254 and not any(r['fault']))
  rows=r['rows'];ck('11 actual results',len(rows)==11 and [v[0] for v in rows]==list(range(1,12)))
  expected={1:0,2:15,3:15,4:15,5:15,6:15,7:3,8:18,9:0,10:15,11:0}
  for row in rows:
   i,status,want,written,verified,passes,promoted,start,stop,last,at,total=row
   exp=expected[i];exp=exp|(1<<63) if exp else 0
   ck('expected raw EFI result '+str(i),status==want==exp)
   if i in range(2,9) or i==10:ck('refusal before RAM write/promotion '+str(i),written==verified==passes==promoted==0)
   if i in (9,11):
    ck('full5passes and byte coverage '+str(i),passes==5 and written==verified==total*5 and promoted>0)
    ck('absolute cap respected '+str(i),start<=last<stop and 0<stop-start<=27*19200000)
   if i in (1,9,10):ck('same immutable original cap '+str(i),row[7:9]==rows[0][7:9])
  ck('full sample exact reclaimed bytes',rows[-1][11]==48418816 and rows[-1][3]==242094080)
  before=(E/'before.hobs').read_bytes();after=(E/'after.hobs').read_bytes();old=decode(before);new=decode(after)
  ck('HOB length stable',len(before)==len(after) and len(old)==len(new))
  allowed=set();parts=[];head=(0x10204000,0x12fcc000);image=(0x10080000,0x13400000)
  for x,y in zip(old,new):
   ck('record identity '+str(x['offset']),(x['kind'],x['n'],x['offset'])==(y['kind'],y['n'],y['offset']))
   if x['kind']==3 and image[0]<=x['base']<image[1]:
    parts.append(y)
    if x['type']==0:
     ck('only TESTED promoted '+str(x['offset']),x['attr']==0x2003 and y['attr']==0x2007 and x['raw'][:28]==y['raw'][:28] and x['raw'][32:]==y['raw'][32:]);allowed.add(x['offset']+28)
    else:ck('retained resource unchanged '+str(x['offset']),x['type']==5 and x['raw']==y['raw'])
   else:ck('other HOB unchanged '+str(x['offset']),x['raw']==y['raw'])
  ck('only2attribute bytes changed',{i for i,(x,y) in enumerate(zip(before,after)) if x!=y}==allowed and len(allowed)==2)
  ck('PHIT unchanged',old[0]['raw']==new[0]['raw'])
  ck('one head stays allocated BootServicesData',len([r for r in new if r['kind']==2 and (r['base'],r['base']+r['size'],r['memory_type'])==(*head,4)])==1)
  resident=[(image[0],image[0]+8192)]+load(E/'placement.json')['residents']
  wanted=[];observed=[]
  for page in range(*image,4096):
   wanted.append(any(page<z and b<page+4096 for b,z in resident))
   row=next(r for r in parts if r['base']<=page<r['base']+r['size']);observed.append(row['type']==5)
  ck('every page retains original packed union',wanted==observed)
  asm=(E/'native-disassembly.stdout').read_text()
  ops=instructions(asm)
  ck('machine instructions decoded',len(ops)>100)
  ck('hex dc address is not DC instruction',instructions('  dc:\tf100145f \tcmp\tx2, #0x5')[0][0]=='cmp')
  for op in sorted(FORBIDDEN):
   ck('forbidden mnemonic parser '+op,instructions('  dc: d5000000 '+op+' x0')[0][0] in FORBIDDEN)
  ck('native adapter no register writers or security calls',all(op not in FORBIDDEN for op,args in ops))
  for op,arg in [('at','s1e1r'),('at','s1e1w'),('mrs','cntvct_el0'),('mrs','ttbr0_el1')]:
   ck('real architectural inspection '+op+' '+arg,any(n==op and arg in args.lower() for n,args in ops))
  symbols=(E/'symbols.stdout').read_text()
  for n in ['ArmConfigureMmu','ArmSetMemoryAttributes','WriteBackInvalidateDataCacheRange','ArmCleanInvalidateDataCacheEntryByMVA','ArmDataCacheLineLength','MemoryFence','PbamCarrierNativeAccess','PbamCarrierNativeContinue','PbamTestBootCarrierHobs']:
   ck('actual linked implementation '+n,bool(re.search(r' [Tt] '+n+r'$',symbols,re.M)))
  for src,want in a['source_sha256'].items():ck('current tested input '+src,sha(src)==want)
  baseline=load(ROOT/'out/test-logs/bound-native-image-20261225T080735627641Z/manifest.json')['source_sha256']
  for src,want in baseline.items():ck('266 protected source '+src,sha(ROOT/src)==want)
  ck('current HOLD unchanged',sha(ROOT/'out/test-logs/PSTORE_LAYOUT_HOLD.json')==HPIN)
  ck('default kernel unchanged',sha(ROOT/'out/8792/kernel.macho')=='27ceb6c9a7a058d6f408c7b6481b2420a391ff1a22ebe2623719aef1a774fc8b')
  profiles=list((ROOT/'uefi-pbam00/Platforms/OPPO/pbam00Pkg').rglob('*.inf'))+list((ROOT/'uefi-pbam00/Platforms/OPPO/pbam00Pkg').rglob('*.dsc'))
  ck('unselected by phone firmware',all('BootCarrierNative.c' not in p.read_text() and 'BootCarrierTest.c' not in p.read_text() for p in profiles))
  reports=ROOT/'UniXNU-pbam00/reports';nr=[int(v) for v in re.findall(r'^- R(\d+) ',(reports/'TESTS.md').read_text(),re.M)];na=[int(v) for v in re.findall(r'^- R(\d+) ',(reports/'ARCHIVE.md').read_text(),re.M)]
  ck('50recent archive continuous',len(nr)==50 and na+nr==list(range(1,nr[-1]+1)))
  m.update(passed=True,source_evidence=str(E.relative_to(ROOT)),system_cases=len(rows),cache_mapping_deadline_injected=False,phone_ownership_proven=False,complete_SEC_DXE_GCD=False)
 except Exception:m['error']=traceback.format_exc()
 (d/'auditor.py').write_bytes(Path(__file__).read_bytes());(d/'manifest.json').write_text(json.dumps(m,indent=2)+'\n')
 subprocess.run([sys.executable,ROOT/'UniXNU-pbam00/scripts/report.py','[WSL本地系统QEMU原始证据独立审计，非真机] '+('PASS' if m['passed'] else 'FAIL')+'；证据 '+str(d.relative_to(ROOT))+'；原生EL1/MMU/cache/期限及HOB属性位/载荷页/head/266源/HOLD核对，无手机归属/DMA/完整SEC-DXE-GCD/guard/XNU证明。'],cwd=ROOT,check=True)
 print(json.dumps({k:v for k,v in m.items() if k!='checks'},indent=2));print('CHECKS',len(m['checks']),'EVIDENCE',d.relative_to(ROOT));return 0 if m['passed'] else 1
if __name__=='__main__':raise SystemExit(main())
