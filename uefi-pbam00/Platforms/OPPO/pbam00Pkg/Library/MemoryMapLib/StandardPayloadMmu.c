#include "StandardPayloadMmu.h"
#include <Uefi/UefiSpec.h>
#include <Library/ArmLib.h>
#include <Library/ArmMmuLib.h>
#include <Library/HobLib.h>
#include <Library/BaseMemoryLib.h>

STATIC UINT64 Probe (UINT64 Va, BOOLEAN Write) {
  UINT64 Par;
  if (Write) { __asm__ volatile ("at s1e1w, %0" :: "r" (Va) : "memory"); }
  else { __asm__ volatile ("at s1e1r, %0" :: "r" (Va) : "memory"); }
  __asm__ volatile ("isb\n mrs %0, par_el1" : "=r" (Par) :: "memory");
  return Par;
}
EFI_STATUS PbamMapStandardPayload(CONST PbamPayloadPlan *p) {
  if (!p || ArmReadCurrentEL()!=AARCH64_EL1 || !ArmMmuEnabled() ||
      !p->reserved_base || !p->reserved_bytes ||
      ((p->reserved_base|p->reserved_bytes)&EFI_PAGE_MASK) ||
      p->reserved_bytes>0x10001000ULL ||
      p->reserved_base+p->reserved_bytes<=p->reserved_base ||
      p->reserved_base+p->reserved_bytes>=0x100000000ULL ||
      p->initrd_base<p->reserved_base || !p->initrd_bytes ||
      p->initrd_bytes>p->reserved_bytes ||
      p->initrd_base>p->reserved_base+p->reserved_bytes-p->initrd_bytes)
    return EFI_INVALID_PARAMETER;
  /* Require the published exact reservation, not any containing RAM resource. */
  UINTN resources=0,allocations=0;
  for(EFI_PEI_HOB_POINTERS h={.Raw=GetHobList()};!END_OF_HOB_LIST(h);h.Raw=GET_NEXT_HOB(h)) {
    if(h.Header->HobType==EFI_HOB_TYPE_RESOURCE_DESCRIPTOR &&
       h.ResourceDescriptor->PhysicalStart==p->reserved_base &&
       h.ResourceDescriptor->ResourceLength==p->reserved_bytes &&
       h.ResourceDescriptor->ResourceType==EFI_RESOURCE_MEMORY_RESERVED)resources++;
    if(h.Header->HobType==EFI_HOB_TYPE_MEMORY_ALLOCATION &&
       h.MemoryAllocation->AllocDescriptor.MemoryBaseAddress==p->reserved_base &&
       h.MemoryAllocation->AllocDescriptor.MemoryLength==p->reserved_bytes &&
       h.MemoryAllocation->AllocDescriptor.MemoryType==EfiReservedMemoryType)allocations++;
  }
  if(resources!=1 || allocations!=1)return EFI_NOT_READY;
  UINT64 end=p->reserved_base+p->reserved_bytes;
  for(UINT64 page=p->reserved_base-EFI_PAGE_SIZE;page<=end;page+=EFI_PAGE_SIZE)
    if(!(Probe(page,FALSE)&1))return EFI_ACCESS_DENIED;
  EFI_STATUS status=ArmSetMemoryAttributes(p->reserved_base,p->reserved_bytes,
                              EFI_MEMORY_WB|EFI_MEMORY_RO|EFI_MEMORY_XP,0);
  if(EFI_ERROR(status))return status;
  for(UINT64 page=p->reserved_base;page<end;page+=EFI_PAGE_SIZE) {
    UINT64 rd=Probe(page,FALSE),wr=Probe(page,TRUE);
    if((rd&1) || (rd&0x0000fffffffff000ULL)!=page || !(wr&1))return EFI_DEVICE_ERROR;
  }
  if(!(Probe(p->reserved_base-EFI_PAGE_SIZE,FALSE)&1) || !(Probe(end,FALSE)&1))
    return EFI_DEVICE_ERROR;
  return EFI_SUCCESS;
}
