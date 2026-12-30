/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "PhoneBootRam.h"
#include <Library/BaseMemoryLib.h>
#include <Library/BaseLib.h>
#include <Library/CacheMaintenanceLib.h>
#define BLOCK_BYTES 0x10000ULL

STATIC UINT64 Pattern(unsigned pass,UINT64 address) {
 UINT64 word=address^0x6db6db6d92492492ULL;
 return pass==0?word:pass==1?~word:0;
}
STATIC EFI_STATUS Ready(Span run,CONST PbamCarrierTestOps *ops) {
 EFI_STATUS s=ops->Continue(ops->Context);
 if(EFI_ERROR(s))return s;
 s=ops->CheckAccess(ops->Context,run);
 if(EFI_ERROR(s))return s;
 return ops->Continue(ops->Context);
}
EFI_STATUS PbamTestPhoneBootRam(Span run,CONST PbamCarrierTestOps *ops,
 PbamPhoneBootRamTestResult *out) {
 if(!out)return EFI_INVALID_PARAMETER;
 ZeroMem(out,sizeof *out);
 if(!ops || !ops->Continue || !ops->CheckAccess ||
    run.base<PBAM_PHONE_BOOT_RAM_FLOOR || run.end<=run.base ||
    run.end>PBAM_PHONE_BOOT_RAM_CEILING ||
    ((run.base|run.end)&EFI_PAGE_MASK) ||
    run.end-run.base>PBAM_PHONE_BOOT_RAM_BYTES)return EFI_INVALID_PARAMETER;
 EFI_STATUS s=Ready(run,ops);if(EFI_ERROR(s))return s;
 for(unsigned pass=0;pass<PBAM_PHONE_BOOT_RAM_PASSES;pass++) {
  s=Ready(run,ops);if(EFI_ERROR(s))return s;
  for(UINT64 block=run.base;block<run.end;block+=BLOCK_BYTES) {
   s=ops->Continue(ops->Context);if(EFI_ERROR(s))return s;
   UINT64 end=run.end-block>BLOCK_BYTES?block+BLOCK_BYTES:run.end;
   for(UINT64 at=block;at<end;at+=8)
    *(volatile UINT64 *)(UINTN)at=Pattern(pass,at);
   out->WrittenBytes+=end-block;
  }
  MemoryFence();
  for(UINT64 block=run.base;block<run.end;block+=BLOCK_BYTES) {
   s=ops->Continue(ops->Context);if(EFI_ERROR(s))return s;
   UINTN n=run.end-block>BLOCK_BYTES?BLOCK_BYTES:run.end-block;
   if(WriteBackInvalidateDataCacheRange((VOID *)(UINTN)block,n)!=(VOID *)(UINTN)block)
    return EFI_DEVICE_ERROR;
  }
  MemoryFence();
  s=Ready(run,ops);if(EFI_ERROR(s))return s;
  for(UINT64 block=run.base;block<run.end;block+=BLOCK_BYTES) {
   s=ops->Continue(ops->Context);if(EFI_ERROR(s))return s;
   UINT64 end=run.end-block>BLOCK_BYTES?block+BLOCK_BYTES:run.end;
   for(UINT64 at=block;at<end;at+=8) {
    UINT64 expected=Pattern(pass,at),observed=*(CONST volatile UINT64 *)(UINTN)at;
    out->VerifiedBytes+=8;
    if(observed!=expected) {
     out->FaultAddress=at;out->Expected=expected;out->Observed=observed;
     return EFI_DEVICE_ERROR;
    }
   }
  }
  out->CompletedPasses++;
 }
 return Ready(run,ops);
}
