/* Synthetic raw-Image owner only. Not a phone integration/ownership contract. */
#ifndef PBAM_QEMU_IMAGE_PAYLOAD
#error Explicit QEMU Image reservation + payload chain only
#endif
#define PbamEnableMmu PbamReservedPayloadEnableMmu
#include "../Sec/BoardSec.c"
#undef PbamEnableMmu
#include "NativeCarrier.h"
#include "../Library/MemoryMapLib/NativeImageHob.h"
#include "../Library/MemoryMapLib/NativeImagePayload.h"
#include "../Library/MemoryMapLib/NativeImagePayloadMmu.h"
#include <libfdt.h>
BOOLEAN PbamEnableMmu(UINTN Copy,UINTN Original);
STATIC int SourceWord(void *Context,Phys Address,unsigned *Value) {
  PbamNativeImagePlan *p=Context;
  if(!Value || !PbamNativeImageReadAddress(p,Address))return 0;
  *Value=*(CONST volatile unsigned *)(UINTN)Address;return 1;
}
STATIC BOOLEAN Address(CONST VOID *Dt,int Chosen,CONST CHAR8 *Name,UINT64 *Value) {
  int n;CONST VOID *p=fdt_getprop(Dt,Chosen,Name,&n);
  if(!p || (n!=4 && n!=8))return FALSE;
  *Value=n==4?fdt32_ld(p):fdt64_ld(p);return TRUE;
}
STATIC BOOLEAN SetAddress(VOID *Dt,int Chosen,CONST CHAR8 *Name,UINT64 Value) {
  int n;if(!fdt_getprop(Dt,Chosen,Name,&n))return FALSE;
  if(n==4 && Value<=MAX_UINT32){fdt32_t v=cpu_to_fdt32(Value);return !fdt_setprop_inplace(Dt,Chosen,Name,&v,4);}
  if(n==8){fdt64_t v=cpu_to_fdt64(Value);return !fdt_setprop_inplace(Dt,Chosen,Name,&v,8);}
  return FALSE;
}
BOOLEAN PbamReservedPayloadEnableMmu(UINTN Copy,UINTN Original) {
  CONST volatile PbamNativeCarrier *d=(CONST VOID *)(UINTN)PBAM_NATIVE_LOG;
  if(d->magic!=PBAM_NATIVE_MAGIC || !d->image || (d->image&4095) ||
     d->footprint!=PBAM_NATIVE_FOOTPRINT || d->loaded<=PBAM_NATIVE_SHIM_RVA || d->loaded>d->footprint ||
     d->shim!=d->image+PBAM_NATIVE_SHIM_RVA || d->stack>d->image+d->footprint ||
     d->fat!=d->image+PBAM_NATIVE_FAT_RVA || d->bytes!=PBAM_NATIVE_FAT_BYTES ||
     d->entry<SEC_FV_BASE || d->entry>=SEC_FV_BASE+SEC_FV_SIZE || d->dt!=Original)return FALSE;
  VOID *tree=(VOID *)Copy;UINTN bytes=SwapBytes32(((CONST UINT32 *)tree)[1]);
  if(fdt_check_full(tree,bytes))return FALSE;
  int chosen=fdt_path_offset(tree,"/chosen");UINT64 oldstart,oldend;
  if(chosen<0 || !Address(tree,chosen,"linux,initrd-start",&oldstart) ||
     !Address(tree,chosen,"linux,initrd-end",&oldend) || oldend<=oldstart)return FALSE;
  Span live[]={{SEC_FV_BASE,SEC_TOP},{Original,Original+bytes},{oldstart,oldend}};
  PbamNativeImagePlan source,reserved;
  if(PbamPlanNativeImageSource(tree,bytes,Copy,d->shim,d->stack,live,3,&source)!=PBAM_IMAGE_OK)return FALSE;
  PbamNativeImageObservation observed;
  if(PbamObserveNativeImageSource(tree,bytes,Copy,d->shim,d->stack,live,3,SourceWord,&source,&observed)!=PBAM_IMAGE_OK ||
     EFI_ERROR(PbamReserveNativeImage(tree,bytes,Copy,&observed,live,3,(Span){SEC_ARENA_BASE,SEC_TOP},&reserved)))return FALSE;
  if(!SetAddress(tree,chosen,"linux,initrd-start",d->fat) ||
     !SetAddress(tree,chosen,"linux,initrd-end",d->fat+d->bytes))return FALSE;
  PbamImagePayloadPlan plan;
  EFI_STATUS status=PbamPublishImagePayload(tree,bytes,Copy,reserved.image,live,3,
                                          (Span){SEC_ARENA_BASE,SEC_TOP},&plan);
  *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x120)=status;
  if(EFI_ERROR(status) || !PbamEnableMmu(Copy,Original))return FALSE;
  status=PbamMapImagePayload(&plan);
  *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x128)=status;
  *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x130)=plan.payload.reserved_base;
  *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x138)=plan.payload.reserved_bytes;
  return !EFI_ERROR(status);
}
