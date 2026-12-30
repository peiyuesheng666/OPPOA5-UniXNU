#include "OwnedRamMmu.h"
#include <Library/ArmLib.h>
#include <Library/ArmMmuLib.h>
STATIC UINT64 Probe(UINT64 Address,BOOLEAN Write){
 UINT64 Par;
 if(Write){__asm__ volatile("at s1e1w, %0"::"r"(Address):"memory");}
 else{__asm__ volatile("at s1e1r, %0"::"r"(Address):"memory");}
 __asm__ volatile("isb\n mrs %0, par_el1":"=r"(Par)::"memory");return Par;
}
EFI_STATUS PbamMapOwnedRam(CONST PbamOwnedRamPlan *p){
 if(ArmReadCurrentEL()!=AARCH64_EL1 || !ArmMmuEnabled())return EFI_NOT_READY;
 EFI_STATUS status=PbamValidateOwnedRamHobs(p);if(EFI_ERROR(status))return status;
 for(UINT64 page=p->owned.base-EFI_PAGE_SIZE;page<=p->owned.end;page+=EFI_PAGE_SIZE)
  if(!(Probe(page,FALSE)&1))return EFI_ACCESS_DENIED;
 status=ArmSetMemoryAttributes(p->owned.base,p->owned.end-p->owned.base,EFI_MEMORY_WB|EFI_MEMORY_XP,0);
 if(EFI_ERROR(status))return status;
 for(UINT64 page=p->owned.base;page<p->owned.end;page+=EFI_PAGE_SIZE){
  UINT64 r=Probe(page,FALSE),w=Probe(page,TRUE);
  if((r&1)||(w&1)||(r&0x0000fffffffff000ULL)!=page||(w&0x0000fffffffff000ULL)!=page)
   return EFI_DEVICE_ERROR;
 }
 if(!(Probe(p->owned.base-EFI_PAGE_SIZE,FALSE)&1)||!(Probe(p->owned.end,FALSE)&1))return EFI_DEVICE_ERROR;
 return EFI_SUCCESS;
}
