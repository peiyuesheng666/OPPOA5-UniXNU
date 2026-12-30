/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Build-only DEBUG experiment: real Boot Services release of exactly the new,
 * tested/held interval. No QEMU addresses/ownership providers or RWX mapping.
 */
#if !defined(PBAM_PHONE_BOOT_RAM_EXPERIMENT) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG phone RAM experiment required
#endif
#include <PiDxe.h>
#include <Guid/HobList.h>
#include <Guid/DxeMemoryProtectionSettings.h>
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/Cpu.h>
#include <Protocol/MemoryAttribute.h>
#include "../../Sec/BoardLayout.h"
#include "PhoneBootRamRelease.h"
STATIC BOOLEAN Used;
STATIC BOOLEAN Overlap(Span a,Span b){return a.base<b.end && b.base<a.end;}
STATIC EFI_STATUS Hobs(PbamPhoneRamHandoff *out){
 if(!gST || !gST->ConfigurationTable || gST->NumberOfTableEntries>128)return EFI_COMPROMISED_DATA;
 VOID *list=NULL;
 for(UINTN i=0;i<gST->NumberOfTableEntries;i++)
  if(CompareGuid(&gST->ConfigurationTable[i].VendorGuid,&gEfiHobListGuid)){
   if(list)return EFI_COMPROMISED_DATA;
   list=gST->ConfigurationTable[i].VendorTable;
  }
 return PbamInspectPhoneRamHandoff(list,out);
}
STATIC EFI_STATUS Map(CONST VOID *map,UINTN size,UINTN stride,UINT32 version,Span run,EFI_MEMORY_TYPE type){
 if(stride<sizeof(EFI_MEMORY_DESCRIPTOR) || stride>256 || !size || size%stride ||
  size>SIZE_64KB || version!=EFI_MEMORY_DESCRIPTOR_VERSION)return EFI_COMPROMISED_DATA;
 UINT64 cursor=run.base;
 while(cursor<run.end){
  unsigned covers=0;UINT64 next=run.end;
  for(UINTN at=0;at<size;at+=stride){
   CONST EFI_MEMORY_DESCRIPTOR *m=(CONST VOID *)((CONST UINT8 *)map+at);
   if(!m->NumberOfPages || (m->PhysicalStart&4095) || m->Type>=EfiMaxMemoryType ||
    m->NumberOfPages>(MAX_UINT64-m->PhysicalStart)/4096)return EFI_COMPROMISED_DATA;
   UINT64 end=m->PhysicalStart+m->NumberOfPages*4096;
   if(m->PhysicalStart<=cursor && cursor<end){
    if(++covers!=1 || m->Type!=type || (m->Attribute&(EFI_MEMORY_RUNTIME|EFI_MEMORY_RO|EFI_MEMORY_RP)) ||
     !(m->Attribute&EFI_MEMORY_WB) || m->VirtualStart)return EFI_ACCESS_DENIED;
    if(end<next)next=end;
   }else if(m->PhysicalStart>cursor && m->PhysicalStart<next)next=m->PhysicalStart;
  }
  if(covers!=1 || next<=cursor)return EFI_ACCESS_DENIED;
  cursor=next;
 }
 return EFI_SUCCESS;
}
STATIC EFI_STATUS Attributes(EFI_MEMORY_ATTRIBUTE_PROTOCOL *p,Span run){
 UINT64 attr=0;EFI_STATUS s=p->GetMemoryAttributes(p,run.base,run.end-run.base,&attr);
 if(EFI_ERROR(s))return s;
 return attr==EFI_MEMORY_XP?EFI_SUCCESS:EFI_ACCESS_DENIED;
}
EFI_STATUS PbamReleasePhoneBootRam(UINT64 *released){
 if(!released)return EFI_INVALID_PARAMETER;
 *released=0;
 if(Used)return EFI_ALREADY_STARTED;
 Used=TRUE;
 if(!gBS || !gBS->LocateProtocol || !gBS->GetMemoryMap || !gBS->FreePages)return EFI_NOT_READY;
 PbamPhoneRamHandoff handoff;ZeroMem(&handoff,sizeof handoff);
 EFI_STATUS s=Hobs(&handoff);if(EFI_ERROR(s))return s;
 s=PbamPhoneRamHandoffReady(&handoff);if(EFI_ERROR(s))return s;
 EFI_CPU_ARCH_PROTOCOL *cpu=NULL;EFI_MEMORY_ATTRIBUTE_PROTOCOL *attr=NULL;
 s=gBS->LocateProtocol(&gEfiCpuArchProtocolGuid,NULL,(VOID **)&cpu);
 if(EFI_ERROR(s))return s;
 if(!cpu || !cpu->SetMemoryAttributes)return EFI_NOT_READY;
 s=gBS->LocateProtocol(&gEfiMemoryAttributeProtocolGuid,NULL,(VOID **)&attr);
 if(EFI_ERROR(s))return s;
 if(!attr || !attr->GetMemoryAttributes || !attr->SetMemoryAttributes || !attr->ClearMemoryAttributes)return EFI_NOT_READY;
 s=Attributes(attr,handoff.Run);if(EFI_ERROR(s))return s;
 UINTN size=0,key=0,stride=0;UINT32 version=0;
 s=gBS->GetMemoryMap(&size,NULL,&key,&stride,&version);
 if(s!=EFI_BUFFER_TOO_SMALL || stride<sizeof(EFI_MEMORY_DESCRIPTOR) || stride>256 || !size ||
  size>SIZE_64KB-16*stride)return EFI_COMPROMISED_DATA;
 UINTN capacity=size+16*stride;
 VOID *map=AllocatePool(capacity);if(!map)return EFI_OUT_OF_RESOURCES;
 /* This pre-release allocation MUST stay outside the held interval. Keep it
  * alive for the post-release map so verification cannot consume freed pages.
  */
 if((UINTN)map>MAX_UINTN-capacity || Overlap((Span){(UINTN)map,(UINTN)map+capacity},handoff.Run)){
  FreePool(map);return EFI_ACCESS_DENIED;
 }
 size=capacity;s=gBS->GetMemoryMap(&size,map,&key,&stride,&version);
 if(!EFI_ERROR(s) && size>capacity)s=EFI_COMPROMISED_DATA;
 if(!EFI_ERROR(s))s=Map(map,size,stride,version,handoff.Run,EfiBootServicesData);
 if(!EFI_ERROR(s))s=PbamPhoneRamHandoffReady(&handoff);
 if(!EFI_ERROR(s))s=Attributes(attr,handoff.Run);
 if(!EFI_ERROR(s))s=PbamPhoneRamHandoffReady(&handoff);
 if(!EFI_ERROR(s))s=gBS->FreePages(handoff.Run.base,EFI_SIZE_TO_PAGES(handoff.Run.end-handoff.Run.base));
 /* FreePages may already have succeeded when a later check fails. No reuse,
  * rollback, executable promotion or second FreePages is attempted here.
  */
 if(!EFI_ERROR(s)){
  size=capacity;s=gBS->GetMemoryMap(&size,map,&key,&stride,&version);
  if(!EFI_ERROR(s) && size>capacity)s=EFI_COMPROMISED_DATA;
  if(!EFI_ERROR(s))s=Map(map,size,stride,version,handoff.Run,EfiConventionalMemory);
  if(!EFI_ERROR(s))s=Attributes(attr,handoff.Run);
  if(!EFI_ERROR(s))s=PbamPhoneRamHandoffReady(&handoff);
 }
 FreePool(map);
 if(!EFI_ERROR(s))*released=handoff.Run.end-handoff.Run.base;
 return s;
}
