#include "NativeImagePayloadMmu.h"
#include <Library/ArmLib.h>
#include <Library/ArmMmuLib.h>
STATIC UINT64 Probe(UINT64 Address,BOOLEAN Write) {
  UINT64 Par;
  if(Write){__asm__ volatile("at s1e1w, %0"::"r"(Address):"memory");}
  else{__asm__ volatile("at s1e1r, %0"::"r"(Address):"memory");}
  __asm__ volatile("isb\n mrs %0, par_el1":"=r"(Par)::"memory");return Par;
}
EFI_STATUS PbamMapImagePayload(CONST PbamImagePayloadPlan *p) {
  if(ArmReadCurrentEL()!=AARCH64_EL1 || !ArmMmuEnabled())return EFI_NOT_READY;
  EFI_STATUS status=PbamValidateImagePayloadHobs(p);
  if(EFI_ERROR(status))return status;
  /* Even the source header and running-Shim backing must stay inaccessible;
   * execution has already transferred into the independent FV/arena. */
  for(UINT64 page=p->image.base;page<p->image.end;page+=EFI_PAGE_SIZE)
    if(!(Probe(page,FALSE)&1))return EFI_ACCESS_DENIED;
  CONST PbamPayloadPlan *q=&p->payload;
  status=ArmSetMemoryAttributes(q->reserved_base,q->reserved_bytes,
                               EFI_MEMORY_WB|EFI_MEMORY_RO|EFI_MEMORY_XP,0);
  if(EFI_ERROR(status))return status;
  for(UINT64 page=p->image.base;page<p->image.end;page+=EFI_PAGE_SIZE) {
    UINT64 r=Probe(page,FALSE);
    if(page>=q->reserved_base && page<q->reserved_base+q->reserved_bytes) {
      if((r&1) || (r&0x0000fffffffff000ULL)!=page || !(Probe(page,TRUE)&1))return EFI_DEVICE_ERROR;
    } else if(!(r&1))return EFI_DEVICE_ERROR;
  }
  return EFI_SUCCESS;
}
