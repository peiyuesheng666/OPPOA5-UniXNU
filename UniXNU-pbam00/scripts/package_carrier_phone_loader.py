"""Stock-v0 layout only for isolated bounded phone loader diagnostic."""
from pathlib import Path
import argparse,datetime,hashlib,json,shutil,struct,subprocess,sys,traceback
from a35_image import STOCK_SHA,unpack,align,boot_id,branch_target,shim_layout
from a35_developer_avb import attach,verify_container
from carrier_phone_loader_profile import PROFILE,validate_manifest
ROOT=Path(__file__).resolve().parents[2]
HOLD='ed5cf0ccf1cd018afdc4e8cd7efeb83c7e69c9b8e93e90a0dee2f642dabafddb'
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def main():
 ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--chain',type=Path,required=True);ap.add_argument('--data',type=Path,required=True);a=ap.parse_args()
 chain=a.chain.resolve();data=a.data.resolve()
 d=ROOT/'out/test-logs'/('carrier-phone-loader-candidate-'+datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S%fZ'));d.mkdir()
 m=dict(passed=False,profile=PROFILE,status='FAIL',device_access=False,camera_access=False,phone_eligible=False,flash_eligible=False,transaction_authorized=False,runtime_verified=False,source_ram_release=False,UEFI_executed=False,XNU_executed=False,partition_readback=False,pixel_readback=False,model_reclaim_compiled=False,bounded_before_kernel_writes=True,whole_image_stays_reserved=True,bark_seconds_nominal=28,bite_seconds_nominal=31)
 try:
  cm=json.loads((chain/'manifest.json').read_text());dm=json.loads((data/'manifest.json').read_text())
  assert cm['passed'] and dm['passed'] and dm['chain']==str(chain.relative_to(ROOT))
  assert cm['phone_loader_stage']['bounded_before_kernel_writes'] and cm['phone_loader_stage']['whole_image_stays_reserved']
  from phone_context_profile import validate_chain
  validate_chain(cm)
  assert sha(chain/'bound-shim.bin')==cm['shim_sha256']==dm['shim_sha256']
  assert sha(chain/'bound.fd')==cm['fd_sha256']==dm['fd_sha256']
  assert sha(data/'expanded-carrier.Image')==dm['source_image_sha256']
  assert sha(data/'kernel-component.data')==dm['gzip_component_sha256']
  assert sha(ROOT/'out/test-logs/PSTORE_LAYOUT_HOLD.json')==HOLD
  stockraw=(ROOT/'out/stock/original-boot.img').read_bytes();assert hashlib.sha256(stockraw).hexdigest()==STOCK_SHA
  stock=unpack(stockraw);kernel=(data/'kernel-component.data').read_bytes();header=bytearray(stock.header)
  struct.pack_into('<I',header,8,len(kernel));header[576:608]=boot_id(kernel,stock.ramdisk)
  body=bytes(header)+kernel+bytes(-len(kernel)%stock.page)+stock.ramdisk+bytes(-len(stock.ramdisk)%stock.page)
  avbtool=Path('/root/sheng-pixelos/android/external/avb/avbtool.py')
  trial,avb=attach(stockraw,body,avbtool);parsed=unpack(trial)
  assert len(trial)==67108864 and parsed.image==(data/'expanded-carrier.Image').read_bytes()
  assert parsed.ramdisk==stock.ramdisk and parsed.tail==stock.tail and parsed.page==2048
  for i,(x,y) in enumerate(zip(stock.header,parsed.header)):
   if x!=y:assert 8<=i<12 or 576<=i<608
  assert branch_target(parsed.image,4,allow_link=False)==0x1780000
  assert branch_target(parsed.image,0x1780000,allow_link=False)==0x1d33000
  entry,foot=shim_layout((chain/'bound-shim.bin').read_bytes())
  assert branch_target(parsed.image,0x1d33000,allow_link=False)==0x1d33000+entry
  assert foot==cm['actual_shim_bytes']
  assert avb['policy']['algorithm_type']==0 and avb['policy']['flags']==0 and not avb['authenticated']
  assert verify_container(stockraw,trial,avbtool)['policy']==avb['policy']
  image=d/'sec-uefi-boot.img';image.write_bytes(trial)
  ledger={}
  for p in [Path(__file__),ROOT/'UniXNU-pbam00/scripts/carrier_phone_loader_profile.py',ROOT/'UniXNU-pbam00/scripts/phone_context_profile.py',chain/'manifest.json',data/'manifest.json',chain/'bound.fd',chain/'bound-shim.bin',chain/'binding.json',data/'kernel-component.data',data/'expanded-carrier.Image',ROOT/'out/stock/original-boot.img',ROOT/'UniXNU-pbam00/scripts/a35_image.py',ROOT/'UniXNU-pbam00/scripts/a35_developer_avb.py']:ledger[str(p.relative_to(ROOT))]=sha(p)
  (d/'source-sha256.json').write_text(json.dumps(ledger,indent=2))
  lifecycle=cm.get('phone_lifecycle_observation',False)
  m.update(passed=True,status='PASS',trace_id=cm['run_nonce'],nonce=cm['run_nonce'],pstore_slot=0,boot_bytes=len(trial),boot_sha256=sha(image),candidate_path=str(image.relative_to(ROOT)),expanded_image_bytes=len(parsed.image),chain=str(chain.relative_to(ROOT)),data=str(data.relative_to(ROOT)),hold_sha256=HOLD,source_header_changed_byte_ranges=[[8,12],[576,608]],ramdisk_sha256=hashlib.sha256(parsed.ramdisk).hexdigest(),appended_dtb_sha256=hashlib.sha256(parsed.tail).hexdigest(),metadata_policy_unchanged=True,avb=avb,phone_fresh_context_diagnostic=cm.get('phone_fresh_context_diagnostic',False),phone_carrier_dma_observation=cm.get('phone_carrier_dma_observation',False),phone_psci_observation=cm.get('phone_psci_observation',False),phone_lifecycle_observation=lifecycle,terminal_before_dxe=bool(cm.get('phone_carrier_dma_observation',False) or cm.get('phone_psci_observation',False) or lifecycle),scope=('Same-epoch compressed AP/USB/SDCC/DBM read-only observation; terminal before DXE; no RAM grant or XNU entry' if lifecycle else 'Standard read-only PSCI status observation; terminal before DXE; no AP parking, RAM release or XNU entry' if cm.get('phone_psci_observation',False) else 'Same-epoch fresh-context USB+SDCC read-only observation; terminal stop before DXE; no RAM release, loader call or XNU entry' if cm.get('phone_carrier_dma_observation',False) else 'Bounded diagnostic only: real resident RAMdisk/FAT/Loader.Boot, journal read/parse/allocation outcomes; never source reclaim, kernel placement, EBS or XNU entry'))
  validate_manifest(m)
 except Exception:m.update(passed=False,status='FAIL',error=traceback.format_exc())
 shutil.copy2(__file__,d/'packager.py');(d/'manifest.json').write_text(json.dumps(m,indent=2)+'\n')
 subprocess.run([sys.executable,ROOT/'UniXNU-pbam00/scripts/report.py','[WSL离线/非真机] PBAM00原厂布局手机加载器诊断打包 — '+m['status']+'；证据 '+str(d.relative_to(ROOT))+'；不授权写入，不证明UEFI/XNU运行。'],check=True)
 print(json.dumps({k:v for k,v in m.items() if k!='avb'},indent=2));print('EVIDENCE',d.relative_to(ROOT));return 0 if m['passed'] else 1
if __name__=='__main__':raise SystemExit(main())
