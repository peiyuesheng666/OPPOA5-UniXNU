"""Opt-in DEBUG standard FDT-only RAMdisk + real normal DXE observer.
All original platform drivers remain packaged. APRIORI orders standard data
consumers/observer before hardware drivers; the observer fail-stops offline.
No phone candidate, new mailbox, fake BootServices or source RAM release.
"""
from pathlib import Path
import hashlib,shutil
from stage_guard_epoch_profile import ROOT,PKG
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def stage(ws,loader=False):
 ws=Path(ws).resolve();assert ws.is_relative_to(Path('/root/pbam00-build'))
 pkg=ws/PKG;lib=pkg/'Library/MemoryMapLib'
 sec=pkg/'Sec/BoardSec.c';inf=pkg/'Sec/BoundImageSec.inf';dsc=pkg/'Board.dsc';fdf=pkg/'BoardSec.fdf'
 assert 'PBAM_CARRIER_SPARSE_READ' in inf.read_text()
 source=ROOT/'uefi-pbam00'/PKG
 (pkg/'Sec/CarrierSparseEntrySec.c').write_bytes((source/'Sec/CarrierSparseEntrySec.c').read_bytes())
 shutil.copytree(source/'Tests/CarrierFatProbeDxe',pkg/'Tests/CarrierFatProbeDxe')
 t=sec.read_text();decl='EFI_STATUS PbamMapBoundCarrierResidents(UINTN Copy,UINTN Original,UINTN Bytes);'
 assert t.count(decl)==1;t=t.replace(decl,decl+'\nEFI_STATUS PbamPublishReservedSparseEntry(UINTN Copy,UINTN Original,UINTN Bytes);')
 mark='  BoardStage (1, 0x41355332);';assert t.count(mark)==1
 t=t.replace(mark,'  if (EFI_ERROR(PbamPublishReservedSparseEntry((UINTN)Copy,Dt,Bytes))) return "SEC:SPARSE_ENTRY\\n";\n'+mark);sec.write_text(t)
 t=inf.read_text().replace('  CarrierSparseReadSec.c','  CarrierSparseReadSec.c\n  CarrierSparseEntrySec.c').replace('-DPBAM_CARRIER_SPARSE_READ ','-DPBAM_CARRIER_SPARSE_READ -DPBAM_CARRIER_SPARSE_ENTRY ');inf.write_text(t)
 # Explicit historical revision, never silently overwrites shared upstream.
 original=ROOT/'uefi-pbam00/Tests/Upstream/ramdisk-fdt-1ded1891'
 pins={'UniXNURamDiskDxe.c':'6f6432417d15d9ffa445796245609c9dea61f300ca027c17691064e6be42dd2a','UniXNURamDiskDxe.inf':'844b6538f609a43a4f3ec5c8f927feb13f588854054eb6a4f13a855653dbb76f'}
 for n,h in pins.items():assert sha(original/n)==h,n
 assert not (ws/'UniXNUPkg').exists()
 shutil.copytree(ROOT/'refs/unixnu-src/package/UniXNUPkg',ws/'UniXNUPkg',ignore=shutil.ignore_patterns('__pycache__','.git'))
 target=ws/'UniXNUPkg/Driver/UniXNURamDiskDxe'
 for n in [*pins,'LICENSE','provenance.json']:shutil.copy2(original/n,target/n)
 loader_sources={}
 if loader:
  original_loader=ROOT/'refs/darwinboot/DarwinBootPkg'
  assert sha(original_loader/'Driver/DarwinBoot.c')=='d8953a808e25aca67890debe06d6f92ba88b5b7ae46b803341cd92f6f9151fb3'
  assert sha(original_loader/'Driver/DarwinBoot.inf')=='3ae1feded485d67fc1c03b0da2ffb732cfbddbe0ad67944e5b352d5c922e411d'
  assert not (ws/'DarwinBootPkg').exists()
  shutil.copytree(original_loader,ws/'DarwinBootPkg')
  shutil.copy2(ROOT/'refs/darwinboot/LICENSE',ws/'DarwinBootPkg/LICENSE')
  loader_sources={str(p.relative_to(ws)):sha(p) for p in sorted((ws/'DarwinBootPkg').rglob('*')) if p.is_file()}
  probe=pkg/'Tests/CarrierFatProbeDxe/CarrierFatProbeDxe.inf';t=probe.read_text()
  t=t.replace('  MdePkg/MdePkg.dec','  MdePkg/MdePkg.dec\n  UniXNUPkg/UniXNUPkg.dec').replace('  BaseLib','  BaseLib\n  BaseMemoryLib')
  t=t.replace('  gEfiBlockIoProtocolGuid','  gUniXNULoaderProtocolGuid\n  gEfiBlockIoProtocolGuid').replace('-DPBAM_CARRIER_FAT_PROBE','-DPBAM_CARRIER_FAT_PROBE -DPBAM_CARRIER_LOADER_PROBE');probe.write_text(t)
 modules=['UniXNUPkg/Driver/UniXNURamDiskDxe/UniXNURamDiskDxe.inf',
  'MdeModulePkg/Universal/Disk/DiskIoDxe/DiskIoDxe.inf',
  'MdeModulePkg/Universal/Disk/UnicodeCollation/EnglishDxe/EnglishDxe.inf',
  'FatPkg/EnhancedFatDxe/Fat.inf',PKG+'/Tests/CarrierFatProbeDxe/CarrierFatProbeDxe.inf']
 t=dsc.read_text();t+='\n[Components]\n'+'\n'.join('  '+n for n in modules)+'\n'
 t+='\n[LibraryClasses.common.DXE_DRIVER, LibraryClasses.common.UEFI_DRIVER]\n  FdtLib|MdePkg/Library/BaseFdtLib/BaseFdtLib.inf\n';dsc.write_text(t)
 t=fdf.read_text()
 # PI FDF places APRIORI before the FV's first file/INF statement.
 # Inserting it after existing INF/FILE statements makes this Mu parser leave
 # the FV, so the subsequent diagnostic misleadingly reports an earlier INF.
 first='INF '+PKG+'/Sec/BoundImageSec.inf';assert t.count(first)==1
 order=modules[:-1]+(['DarwinBootPkg/Driver/DarwinBoot.inf'] if loader else [])+modules[-1:]
 apriori='APRIORI DXE {\n'+'\n'.join('  INF '+n for n in order)+'\n}\n'
 t=t.replace(first,apriori+first)
 mark='[Rule.Common.SEC]';assert t.count(mark)==1
 t=t.replace(mark,'\n'.join('INF '+n for n in modules)+'\n\n'+mark)
 # PI standard compression for DXE driver payloads only. SEC and DXE core
 # stay directly readable by PrePi; the original fixed FD/log layout is intact.
 # Depex stays outside the compressed section for normal dispatcher handling.
 for rule in ['DXE_DRIVER','UEFI_DRIVER','DXE_RUNTIME_DRIVER']:
  marker='[Rule.Common.'+rule+']'
  start=t.index(marker);end=t.find('[Rule.',start+len(marker))
  if end<0:end=len(t)
  section=t[start:end]
  line='    PE32 PE32 $(INF_OUTPUT)/$(MODULE_NAME).efi'
  assert section.count(line)==1
  section=section.replace(line,'    COMPRESS PI_STD {\n  '+line+'\n    }')
  t=t[:start]+section+t[end:]
 fdf.write_text(t)
 return dict(phone_eligible=False,flash_eligible=False,whole_image_stays_reserved=True,
  standard_entry_guid='daee82e6-8090-4e72-bfb9-78c13cd4e359',
  consumer_revision='1ded1891385ff0417e654117a848ea19c556c5da',consumer_sha256=pins,
  local_mixed_version_overlay=True,apriori_modules=order,loader=loader,loader_sources=loader_sources,
  observer='DEBUG offline only; real DXE allocation/protocols, no fake gBS; stops before hardware dispatch',
  scope='Reserved-source dual-FDT bridge + standard entry GUID + pinned full FDT-only RAMdisk/DiskIO/FAT + observer, no content/ownership/physical-load authentication, no source RAM TESTED/release or XNU proof')
