/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * QEMU-only head coordinator. NOT a phone RAM ownership provider.
 * Called by an explicit local loader seam AFTER file reads and immediately
 * BEFORE the original AllocateSpan algorithm. Default/upstream source unchanged.
 */
#if !defined(PBAM_QEMU_CARRIER_HEAD_RELEASE) || defined(MDEPKG_NDEBUG)
#error Explicit QEMU-only DEBUG head coordinator required
#endif
#include <PiDxe.h>
#include <Guid/HobList.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#define BASE 0x10204000ULL
#define END  0x12fcc000ULL
#define ARENA 0x200e1000ULL
#define TOP 0x220e1000ULL
STATIC BOOLEAN Used;
__attribute__((noinline,noclone,used)) VOID PbamModelHeadCheckpoint(UINTN Phase,EFI_STATUS Status,VOID *Data,UINTN Bytes){
 __asm__ volatile(""::"r"(Phase),"r"(Status),"r"(Data),"r"(Bytes):"memory");
}
STATIC EFI_STATUS Ready(VOID){
 UINT64 now;__asm__ volatile("isb\n mrs %0,cntvct_el0":"=r"(now)::"memory");
 CONST volatile UINT32 *log=(VOID *)(UINTN)0x200e0000;
 UINT64 start=(UINT64)log[210]|((UINT64)log[211]<<32),deadline=(UINT64)log[214]|((UINT64)log[215]<<32);
 /* Same synthetic fixture epoch; never writes guard/timer state. */
 if(!start || deadline<=start || deadline-start!=27*19200000ULL || now<start || now>=deadline)return EFI_TIMEOUT;
 return EFI_SUCCESS;
}
STATIC EFI_STATUS Hobs(VOID){
 VOID *list=NULL;
 for(UINTN i=0;i<gST->NumberOfTableEntries;i++)
  if(CompareGuid(&gST->ConfigurationTable[i].VendorGuid,&gEfiHobListGuid)){
   if(list)return EFI_COMPROMISED_DATA;
   list=gST->ConfigurationTable[i].VendorTable;
  }
 /* DXE copies PHIT/HOBs into its owned pool, so bound to the entire known arena. */
 if((UINTN)list<ARENA || (UINTN)list>TOP-56)return EFI_ACCESS_DENIED;
 EFI_HOB_HANDOFF_INFO_TABLE *hit=list;
 if(hit->Header.HobType!=1 || hit->Header.HobLength!=56 || hit->Header.Reserved)return EFI_COMPROMISED_DATA;
 /* Core copies this list without relocating PHIT->EfiEndOfHobList.
  * Walk to the actual END record, bounded by the known model arena and 1 MiB.
  * The stale original-list address is not a bound for the copied list. */
 UINTN limit=TOP-(UINTN)list;
 if(limit>SIZE_1MB)limit=SIZE_1MB;
 limit+=(UINTN)list;
 unsigned resources=0,allocations=0;
 BOOLEAN terminated=FALSE;
 for(UINTN at=(UINTN)list;at<=limit-8;){
  EFI_HOB_GENERIC_HEADER *h=(VOID *)at;
  if(h->Reserved || h->HobLength<8 || (h->HobLength&7) || h->HobLength>limit-at)return EFI_COMPROMISED_DATA;
  if(h->HobType==0xffff){
   if(h->HobLength!=8)return EFI_COMPROMISED_DATA;
   terminated=TRUE;break;
  }
  if(h->HobType==3){
   if(h->HobLength!=sizeof(EFI_HOB_RESOURCE_DESCRIPTOR))return EFI_COMPROMISED_DATA;
   EFI_HOB_RESOURCE_DESCRIPTOR *r=(VOID *)h;UINT64 a=r->PhysicalStart,n=r->ResourceLength;
   if(!n || a+n<=a)return EFI_COMPROMISED_DATA;
   if(a<END && BASE<a+n){
    if(a!=BASE || n!=END-BASE || r->ResourceType!=EFI_RESOURCE_SYSTEM_MEMORY || r->ResourceAttribute!=0x2007)return EFI_ACCESS_DENIED;
    EFI_GUID zero={0};if(!CompareGuid(&r->Owner,&zero))return EFI_ACCESS_DENIED;resources++;
   }
  }else if(h->HobType==2){
   if(h->HobLength<sizeof(EFI_HOB_MEMORY_ALLOCATION))return EFI_COMPROMISED_DATA;
   EFI_HOB_MEMORY_ALLOCATION *a=(VOID *)h;UINT64 b=a->AllocDescriptor.MemoryBaseAddress,n=a->AllocDescriptor.MemoryLength;
   if(!n || b+n<=b)return EFI_COMPROMISED_DATA;
   if(b<END && BASE<b+n){
    EFI_GUID zero={0};
    if(b!=BASE || n!=END-BASE || a->AllocDescriptor.MemoryType!=EfiBootServicesData ||
     !CompareGuid(&a->AllocDescriptor.Name,&zero))return EFI_ACCESS_DENIED;
    allocations++;
   }
  }
  at+=h->HobLength;
 }
 return terminated && resources==1 && allocations==1?EFI_SUCCESS:EFI_ACCESS_DENIED;
}
EFI_STATUS PbamReleaseModelCarrierHead(UINT64 HeadSize){
 if(Used)return EFI_ALREADY_STARTED;
 Used=TRUE; /* One attempt, including refusals. No automatic retry. */
 if(HeadSize!=END-BASE)return EFI_BAD_BUFFER_SIZE;
 EFI_STATUS s=Ready();if(EFI_ERROR(s))return s;
 s=Hobs();if(EFI_ERROR(s))return s;
 UINTN size=0,key,stride;UINT32 version;
 s=gBS->GetMemoryMap(&size,NULL,&key,&stride,&version);
 if(s!=EFI_BUFFER_TOO_SMALL || stride<sizeof(EFI_MEMORY_DESCRIPTOR) || stride>256 || !size || size>SIZE_64KB)return EFI_COMPROMISED_DATA;
 size+=16*stride;VOID *map=AllocatePool(size);if(!map)return EFI_OUT_OF_RESOURCES;
 s=gBS->GetMemoryMap(&size,map,&key,&stride,&version);
 if(EFI_ERROR(s)){FreePool(map);return s;}
 if(stride<sizeof(EFI_MEMORY_DESCRIPTOR) || stride>256 || size%stride){FreePool(map);return EFI_COMPROMISED_DATA;}
 for(UINT64 page=BASE;page<END;page+=4096){
  unsigned covers=0;
  for(UINTN at=0;at<size;at+=stride){
   EFI_MEMORY_DESCRIPTOR *m=(VOID *)((UINT8 *)map+at);
   if(!m->NumberOfPages || m->NumberOfPages>(MAX_UINT64-m->PhysicalStart)/4096){FreePool(map);return EFI_COMPROMISED_DATA;}
   UINT64 end=m->PhysicalStart+m->NumberOfPages*4096;
   if(m->PhysicalStart<=page && page<end){
    if(m->Type!=EfiBootServicesData || (m->Attribute&EFI_MEMORY_RUNTIME)){FreePool(map);return EFI_ACCESS_DENIED;}
    covers++;
   }
  }
  if(covers!=1){FreePool(map);return EFI_ACCESS_DENIED;}
 }
 PbamModelHeadCheckpoint(1,EFI_SUCCESS,map,size);FreePool(map);
 s=Ready();if(EFI_ERROR(s))return s;
 s=gBS->FreePages(BASE,(END-BASE)/4096);
 PbamModelHeadCheckpoint(2,s,(VOID *)(UINTN)BASE,END-BASE);
 return s;
}
