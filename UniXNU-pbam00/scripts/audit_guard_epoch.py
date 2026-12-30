"""Offline review of guard epoch evidence; no emulator/device execution."""
from pathlib import Path
import datetime,hashlib,json,re,subprocess,sys,traceback
from audit_boot_carrier_native import instructions,FORBIDDEN
ROOT=Path(__file__).resolve().parents[2]
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def body(asm,name):
 found=re.search(r'(?m)^[0-9a-f]+ <'+re.escape(name)+r'>:',asm)
 if not found:raise AssertionError('missing body '+name)
 rest=asm[found.end():];end=re.search(r'(?m)^[0-9a-f]+ <',rest)
 return rest[:end.start()] if end else rest
def edges(text,name):
 return re.findall(r'(?m)^.*\b(?:bl|b)\s+[0-9a-f]+\s+<'+re.escape(name)+r'>.*$',text)
def main():
 E=(ROOT/sys.argv[1]).resolve();d=ROOT/'out/test-logs'/('guard-epoch-review-'+datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S%fZ'));d.mkdir()
 m=dict(passed=False,device_access=False,xnu_executed=False,checks=[])
 def ck(label,ok):
  m['checks'].append(dict(label=label,passed=bool(ok)))
  if not ok:raise AssertionError(label)
 try:
  a=json.loads((E/'manifest.json').read_text());ws=Path(a['workspace'])
  ck('staged mock and compile scope only',a['passed'] and a['mmio_mocked'] and a['counter_mocked'] and a['staged_actual_callers_compiled'] and not any(a[k] for k in ('device_access','xnu_executed','phone_eligible','binding_rebuilt','firmware_packaged','reclaim_executed','watchdog_runtime_verified')))
  ck('expected command statuses',all(v['returncode']==v['expected'] for v in a['commands']))
  labels={v['label'] for v in a['commands']}
  ck('complete command inventory',labels=={'host-build','host-test','arm-build','arm-test','staged-shim-link','staged-shim-asm','staged-sec-build','staged-sec-asm','default-refusal','release-refusal'})
  ck('host ARM output identical',(E/'host-test.stdout').read_bytes()==(E/'arm-test.stdout').read_bytes())
  ck('all documented mock checks',b'checks=39470 packet_mutations=36 metadata_failures=40 guard_io_failures=8 hardware_executed=false' in (E/'host-test.stdout').read_bytes())
  for label in ('default','release'):ck(label+' explicit native refusal',b'Explicit DEBUG 28/31-second guard epoch profile required' in (E/(label+'-refusal.stderr')).read_bytes())
  for name,want in a['source_sha256'].items():
   ck('current input '+name,sha(ROOT/name)==want)
   ck('archived input '+name,sha(E/'sources'/name)==want)
  for name,want in a['stage']['before_sha256'].items():ck('original unchanged '+name,sha(ROOT/'uefi-pbam00'/name)==want)
  for name,want in a['stage']['after_sha256'].items():ck('actual staged source '+name,sha(ws/name)==want)
  ck('nonoverlap extension only',a['stage']['epoch_words']==[192,228] and not a['stage']['reclaim_enabled'])
  shim=(E/'staged-shim-asm.stdout').read_text();sec=(E/'staged-sec-asm.stdout').read_text()
  p=body(shim,'prepare');co=body(shim,'PbamArmGuardWithEpoch');native=body(shim,'PbamGuardEpochClockBeforeMmu');mainsec=body(sec,'PbamSecMain')
  ck('prepare one wrapper no direct second guard',len(edges(p,'PbamArmEpochDebugGuard'))==1 and not edges(p,'PbamArmDebugGuard'))
  ck('one original arm in coordinator',len(edges(co,'PbamArmDebugGuard'))==1)
  ck('guard before image observation/copy',p.index('<PbamArmEpochDebugGuard>')<p.index('<PbamImageSourceObserve>')<p.index('<memcpy>'))
  ck('SEC reserve then epoch then MMU',mainsec.index('<PbamReserveBoundNativeImage>')<mainsec.index('<PbamConsumeGuardEpoch>')<mainsec.index('<PbamEnableMmu>')<mainsec.index('<LoadDxeCoreFromFv>'))
  ops=instructions(native)
  ck('real native clock code not empty',len(ops)>15)
  ck('clock no system/security/cache writer',all(op not in FORBIDDEN for op,args in ops))
  ck('only store is caller output x0 at x1',[(op,args) for op,args in ops if op.startswith('st')]==[('str','x0, [x1]')])
  ck('caller output pointer not reassigned',not any(args.split(',')[0].strip() in ('x1','w1') for op,args in ops if op not in ('cbz','cbnz','cmp','tst') and not op.startswith('b')))
  # The pointer is an independently owned caller stack local, not a new MMIO
  # permission. This machine-code check alone does not prove its ownership.
  for reg in ('currentel','daif','cntv_ctl_el0','cntfrq_el0','mpidr_el1','sctlr_el1','cntvct_el0'):
   ck('architectural clock prerequisite '+reg,any(op=='mrs' and reg in args.lower() for op,args in ops))
  consumer=body(sec,'PbamConsumeGuardEpoch')
  ck('real SEC binding and packet readers',len(edges(consumer,'PbamBindNativeImageRun'))==1 and len(edges(consumer,'PbamReadGuardEpoch'))==1)
  for name,want in json.loads((ROOT/'out/test-logs/bound-native-image-20261225T080735627641Z/manifest.json').read_text())['source_sha256'].items():ck('protected source '+name,sha(ROOT/name)==want)
  ck('HOLD unchanged',sha(ROOT/'out/test-logs/PSTORE_LAYOUT_HOLD.json')=='1d50b8fc88a5af8346f0b25398f7e734aaed7cc5a6112053361685f219d98576')
  ck('default kernel unchanged',sha(ROOT/'out/8792/kernel.macho')=='27ceb6c9a7a058d6f408c7b6481b2420a391ff1a22ebe2623719aef1a774fc8b')
  pkg=ROOT/'uefi-pbam00/Platforms/OPPO/pbam00Pkg';cfg=list(pkg.rglob('*.inf'))+list(pkg.rglob('*.dsc'))
  ck('original firmware does not select epoch',all('GuardEpoch.c' not in p.read_text() and 'GuardEpochNative.c' not in p.read_text() for p in cfg))
  reports=ROOT/'UniXNU-pbam00/reports';nr=[int(n) for n in re.findall(r'^- R(\d+) ',(reports/'TESTS.md').read_text(),re.M)];na=[int(n) for n in re.findall(r'^- R(\d+) ',(reports/'ARCHIVE.md').read_text(),re.M)]
  ck('50 recent with continuous history',len(nr)==50 and na+nr==list(range(1,nr[-1]+1)))
  m.update(passed=True,source_evidence=str(E.relative_to(ROOT)),scope='mock guard epoch and actual staged caller compilation only; no fresh Image binding/full boot image, ownership, clock calibration, phone or XNU proof')
 except Exception:m['error']=traceback.format_exc()
 (d/'auditor.py').write_bytes(Path(__file__).read_bytes());(d/'manifest.json').write_text(json.dumps(m,indent=2)+'\n')
 subprocess.run([sys.executable,ROOT/'UniXNU-pbam00/scripts/report.py','[WSL本地原始模型及实际Shim/SEC机器码独立复核，非真机] guard epoch — '+('PASS' if m['passed'] else 'FAIL')+'；证据 '+str(d.relative_to(ROOT))+'；核对单次原guard调用/SEC消费顺序/计时指令/266源/HOLD及归档，不证明手机时钟/完整启动或XNU，无设备操作。'],check=True,cwd=ROOT)
 print(json.dumps({k:v for k,v in m.items() if k!='checks'},indent=2));print('CHECKS',len(m['checks']),'EVIDENCE',d.relative_to(ROOT));return 0 if m['passed'] else 1
if __name__=='__main__':raise SystemExit(main())
