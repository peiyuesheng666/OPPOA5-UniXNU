#!/usr/bin/env python3
"""Assemble an ordinary local expanded data Image, never an Android/flash candidate.
Includes the current full FD/Shim and existing sparse UNXNFAT1 residents only.
The startup is intentionally UEFI-directed; no claim of full LK/phone execution.
"""
from pathlib import Path
import datetime,gzip,hashlib,json,struct,subprocess,sys,traceback,zlib,shutil
from a35_image import unpack,STOCK_SHA,branch_target,shim_layout
ROOT=Path(__file__).resolve().parents[2]
PIN=ROOT/'out/test-logs/sparse-packed-carrier-20261225T201242409344Z'
IMAGE_BASE=0x10080000;IMAGE_BYTES=0x3380000;SOURCE_RVA=0x2000;SHIM_RVA=0x1d33000;STARTUP_RVA=0x1780000
HPIN='ed5cf0ccf1cd018afdc4e8cd7efeb83c7e69c9b8e93e90a0dee2f642dabafddb'
# These are the explicitly reviewed DEBUG-only worktree deltas used by the
# fresh carrier-chain builder.  The assembler must accept the same effective
# source set; otherwise a valid 64 MiB DEBUG chain is rejected before the
# local byte assembly step.
CONTROLLED_WORKTREE_DELTAS={
 'uefi-pbam00/Platforms/OPPO/pbam00Pkg/Library/MemoryMapLib/OwnedRam.c':'cee3d6c21ddad5121baa04114c59646817c9542792073fe40403787e43d426dc',
 'uefi-pbam00/Platforms/OPPO/pbam00Pkg/Library/MemoryMapLib/OwnedRam.h':'112db013150c6a11a21189682ec9602726f33a772b70e82a1d767e6e21b9d24b',
 'uefi-pbam00/Platforms/OPPO/pbam00Pkg/Sec/BoardLayout.h':'c40447e5c0b42d39a85c4c1b5077bf2ddb640b7368b53ceab414f6f6899fbd53',
}
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def assert_baseline_sources(base):
 for name,want in base.items():
  expected=CONTROLLED_WORKTREE_DELTAS.get(name,want)
  assert sha(ROOT/name)==expected,name
def main():
 chain=Path(sys.argv[1]).resolve();assert chain.is_relative_to(ROOT/'out/test-logs')
 d=ROOT/'out/test-logs'/('carrier-image-data-'+datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S%fZ'));d.mkdir()
 m=dict(passed=False,device_access=False,phone_eligible=False,flash_eligible=False,android_boot_created=False,xnu_executed=False,lk_executed=False,copy_initialized_proven=False,physical_ownership_proven=False,chain=str(chain.relative_to(ROOT)),source_sha256={},resident_spans=[])
 def read(p):
  m['source_sha256'][str(p)]=sha(p);return p.read_bytes()
 try:
  b=json.loads(read(chain/'manifest.json'));assert b['passed'] and b['binding_rebuilt'] and b['firmware_packaged'] and b['retired_entry'] and not b['phone_eligible'] and b['carrier_stage']['image_declared_bytes']==IMAGE_BYTES
  hold=ROOT/'out/test-logs/PSTORE_LAYOUT_HOLD.json';assert sha(hold)==HPIN
  base=json.loads((ROOT/'out/test-logs/bound-native-image-20261225T080735627641Z/manifest.json').read_text())['source_sha256']
  assert_baseline_sources(base)
  stockpath=ROOT/'out/stock/original-boot.img';stock=read(stockpath);assert hashlib.sha256(stock).hexdigest()==STOCK_SHA;boot=unpack(stock)
  shim=read(chain/'bound-shim.bin');fd=read(chain/'bound.fd');assert sha(chain/'bound-shim.bin')==b['shim_sha256'] and sha(chain/'bound.fd')==b['fd_sha256']
  entry,footprint=shim_layout(shim);assert footprint==b['actual_shim_bytes'] and footprint<=0x188000 and len(shim)<=footprint
  assert shim[b['iterations'][-1]['payload_start']:b['iterations'][-1]['payload_end']]==fd
  payload=PIN
  payload_sha='42a27db9558dfbbaf1edb76ef3431ae0e18e9be22e7ce69b5bc6b07d731d2070'
  if b.get('qemu_carrier_head_release') or b.get('stream_kernel_experiment'):
   payload=ROOT/'out/test-logs/carrier-sparse-window-20261226T053334820793Z'
   pm=json.loads(read(payload/'manifest.json'));assert pm['passed'] and not pm['phone_eligible']
   payload_sha=pm['source_sha256']['sparse-packed.bin']
  import os
  custom_sparse=os.environ.get('PBAM_CUSTOM_SPARSE_BIN')
  if custom_sparse:
   raw=read(Path(custom_sparse))
   m['custom_sparse_bin']=custom_sparse
  else:
   raw=read(payload/'sparse-packed.bin');assert hashlib.sha256(raw).hexdigest()==payload_sha
  m['payload_reference']=str(payload.relative_to(ROOT));m['model_head_release']=bool(b.get('qemu_carrier_head_release'))
  m['stream_kernel_experiment']=bool(b.get('stream_kernel_experiment'));m['source_ram_release']=False
  assert len(raw)==IMAGE_BYTES-SOURCE_RVA
  magic,size,chunk,count=struct.unpack_from('<8sQII',raw);assert magic==b'UNXNFAT1' and chunk==0x100000 and 1<=count<=64 and size==count*chunk
  entries=[struct.unpack_from('<II',raw,24+8*i) for i in range(count)]
  spans=[(SOURCE_RVA,SOURCE_RVA+24+8*count,'packed-metadata')]+[(SOURCE_RVA+a,SOURCE_RVA+a+n,'packed-chunk-%02d'%i) for i,(a,n) in enumerate(entries)]
  other=[(0,SOURCE_RVA,'original-prefix'),(STARTUP_RVA,STARTUP_RVA+4,'startup-B'),(SHIM_RVA,SHIM_RVA+footprint,'Shim-and-zero-stack')]
  for i,(a,z,name) in enumerate(spans+other):
   assert 0<=a<z<=IMAGE_BYTES,name
   assert all(z<=c or e<=a for c,e,_ in (spans+other)[:i]),'overlapping installed regions '+name
  # Zero initialize the local file envelope, not evidence of physical RAM initialization.
  image=bytearray(IMAGE_BYTES);image[:SOURCE_RVA]=boot.image[:SOURCE_RVA]
  struct.pack_into('<Q',image,16,IMAGE_BYTES)
  struct.pack_into('<I',image,STARTUP_RVA,0x14000000|((SHIM_RVA-STARTUP_RVA)>>2))
  image[SHIM_RVA:SHIM_RVA+len(shim)]=shim
  for a,z,name in spans:image[a:z]=raw[a-SOURCE_RVA:z-SOURCE_RVA]
  assert branch_target(image,4,allow_link=False)==STARTUP_RVA and branch_target(image,STARTUP_RVA,allow_link=False)==SHIM_RVA
  assert branch_target(image,SHIM_RVA,allow_link=False)==SHIM_RVA+entry
  expected=bytearray(boot.image[:SOURCE_RVA]);struct.pack_into('<Q',expected,16,IMAGE_BYTES);assert image[:SOURCE_RVA]==expected
  assert image[SHIM_RVA+len(shim):SHIM_RVA+footprint]==bytes(footprint-len(shim))
  if b.get('load_witness'):
   from carrier_load_witness import ranges,fill
   if b.get('compact_load_witness'):
    from carrier_load_witness_compact import fill
   witness_tool=ROOT/'UniXNU-pbam00/scripts/carrier_load_witness.py'
   assert sha(witness_tool)==b['source_sha256']['tools/carrier_load_witness.py']
   read(witness_tool)
   witness_ranges=ranges(ROOT)
   assert [list(x) for x in witness_ranges]==b['load_witness_stage']['witness_ranges']
   if b.get('compact_load_witness'):
    compact_tool=ROOT/'UniXNU-pbam00/scripts/carrier_load_witness_compact.py'
    assert sha(compact_tool)==b['source_sha256']['tools/carrier_load_witness_compact.py'];read(compact_tool)
   fill(image,b['run_nonce'],witness_ranges)
   m['load_witness']=dict(pattern_version=2 if b.get('compact_load_witness') else 1,nonce=b['run_nonce'],ranges=witness_ranges,bytes=sum(z-a for a,z in witness_ranges),source_ram_release=False)
  out=d/'expanded-carrier.Image';out.write_bytes(image)
  # Bounded host gzip + original appended DTB tail only. No boot header, signing,
  # AVB edits, ramdisk changes or deployment artifact is generated.
  component=gzip.compress(image,compresslevel=6,mtime=0)+boot.tail
  if b.get('compact_load_witness'):
   assert ((len(component)+2047)&~2047)+((len(boot.ramdisk)+2047)&~2047)<=0x1fffe00,'compact payload exceeds ordinary single chunk'
  (d/'kernel-component.data').write_bytes(component)
  dec=zlib.decompressobj(31);loaded=dec.decompress(component,IMAGE_BYTES+1)
  assert dec.eof and not dec.unconsumed_tail and loaded==image and dec.unused_data==boot.tail
  (d/'original-appended-dtb.bin').write_bytes(boot.tail)
  for a,z,name in spans:
   assert loaded[a:z]==raw[a-SOURCE_RVA:z-SOURCE_RVA]
   assert z<=0x10204000-IMAGE_BASE or a>=0x12000000-IMAGE_BASE
   m['resident_spans'].append(dict(name=name,start=hex(IMAGE_BASE+a),end=hex(IMAGE_BASE+z),sha256=hashlib.sha256(image[a:z]).hexdigest()))
  (d/'binding.json').write_bytes(read(chain/'binding.json'));(d/'NativeImageBoundGenerated.h').write_bytes(read(chain/'NativeImageBoundGenerated.h'))
  assert_baseline_sources(base)
  assert sha(hold)==HPIN
  m.update(passed=True,source_image_sha256=sha(out),image_bytes=IMAGE_BYTES,image_base=hex(IMAGE_BASE),shim_rva=hex(SHIM_RVA),startup_rva=hex(STARTUP_RVA),shim_bytes=len(shim),shim_footprint=footprint,fd_sha256=b['fd_sha256'],shim_sha256=b['shim_sha256'],binding_sha256=b['shared_binding_sha256'],gzip_component_sha256=sha(d/'kernel-component.data'),gzip_component_bytes=len(component),appended_dtb_sha256=hashlib.sha256(boot.tail).hexdigest(),prefix_except_size_unchanged=True,all_resident_bytes_unchanged=True,local_file_zero_initialized=not bool(b.get('load_witness')),scope='One ordinary local Image with fresh bound full FD/Shim, patched original startup and unchanged sparse chunk bytes; host gzip roundtrip only. Not loaded by LK, no physical initialization/lifetime/MMU/GCD/guard/XNU proof. Original Android header/ramdisk not repacked; no flash image.')
 except Exception:m['error']=traceback.format_exc()
 (d/'assembler.py').write_bytes(Path(__file__).read_bytes());(d/'manifest.json').write_text(json.dumps(m,indent=2)+'\n')
 subprocess.run([sys.executable,ROOT/'UniXNU-pbam00/scripts/report.py','[WSL本地完整扩展载体字节组装及host gzip往返，非真机] '+('PASS_LOCAL_IMAGE_ONLY' if m['passed'] else 'FAIL')+'；证据 '+str(d.relative_to(ROOT))+'；新FD/Shim共同绑定，原DTB尾及压缩块保持；非Android boot/可刷候选，不证明LK装载、物理RAM初始化、回收、guard或XNU。'],cwd=ROOT,check=True)
 print(json.dumps({k:v for k,v in m.items() if k not in ('source_sha256','resident_spans')},indent=2));print('EVIDENCE',d.relative_to(ROOT));return 0 if m['passed'] else 1
if __name__=='__main__':raise SystemExit(main())
