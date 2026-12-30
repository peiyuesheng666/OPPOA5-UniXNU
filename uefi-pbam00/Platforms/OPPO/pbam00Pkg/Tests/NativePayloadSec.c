/* Native Image carrier model, isolated from default SEC. */
#ifndef PBAM_QEMU_NATIVE_CARRIER
#error Explicit model only
#endif
#define PbamEnableMmu PbamNativePayloadEnableMmu
#include "../Sec/BoardSec.c"
#undef PbamEnableMmu
#include "NativeCarrier.h"
#include "../Library/MemoryMapLib/StandardPayloadHob.h"
#include "../Library/MemoryMapLib/StandardPayloadMmu.h"
#include <libfdt.h>
BOOLEAN PbamEnableMmu(UINTN Copy,UINTN Original);
STATIC BOOLEAN ReadAddress(const VOID *dt,int chosen,const char *name,UINT64 *out) {
 int n;const VOID *v=fdt_getprop(dt,chosen,name,&n);
 if(!v || (n!=4 && n!=8))return FALSE;
 *out=n==4?fdt32_ld(v):fdt64_ld(v);return TRUE;
}
STATIC BOOLEAN WriteAddress(VOID *dt,int chosen,const char *name,UINT64 value) {
 int n;if(!fdt_getprop(dt,chosen,name,&n))return FALSE;
 if(n==4 && value<=MAX_UINT32){fdt32_t v=cpu_to_fdt32(value);return !fdt_setprop_inplace(dt,chosen,name,&v,4);}
 if(n==8){fdt64_t v=cpu_to_fdt64(value);return !fdt_setprop_inplace(dt,chosen,name,&v,8);}
 return FALSE;
}
BOOLEAN PbamNativePayloadEnableMmu(UINTN Copy,UINTN Original) {
 const volatile PbamNativeCarrier *d=(const VOID *)(UINTN)PBAM_NATIVE_LOG;
 if(d->magic!=PBAM_NATIVE_MAGIC || !d->image || (d->image&4095) ||
    d->footprint!=PBAM_NATIVE_FOOTPRINT || d->loaded<=PBAM_NATIVE_SHIM_RVA || d->loaded>d->footprint ||
    d->shim!=d->image+PBAM_NATIVE_SHIM_RVA || d->stack>d->image+d->footprint ||
    d->fat!=d->image+PBAM_NATIVE_FAT_RVA || d->bytes!=PBAM_NATIVE_FAT_BYTES ||
    d->entry<SEC_FV_BASE || d->entry>=SEC_FV_BASE+SEC_FV_SIZE || d->dt!=Original)return FALSE;
 VOID *tree=(VOID *)Copy;UINTN bytes=SwapBytes32(((CONST UINT32 *)tree)[1]);
 if(fdt_check_full(tree,bytes))return FALSE;
 int chosen=fdt_path_offset(tree,"/chosen");UINT64 oldstart,oldend;
 if(chosen<0 || !ReadAddress(tree,chosen,"linux,initrd-start",&oldstart) ||
    !ReadAddress(tree,chosen,"linux,initrd-end",&oldend) || oldend<=oldstart)return FALSE;
 if(!WriteAddress(tree,chosen,"linux,initrd-start",d->fat) ||
    !WriteAddress(tree,chosen,"linux,initrd-end",d->fat+d->bytes))return FALSE;
 Span owner={d->fat,d->fat+d->bytes};
 Span live[]={{SEC_FV_BASE,SEC_TOP},{Original,Original+bytes},
   {d->image,d->fat},{d->fat+d->bytes,d->image+d->footprint},{oldstart,oldend}};
 PbamPayloadPlan plan;EFI_STATUS status=PbamPublishStandardPayload(tree,bytes,Copy,owner,live,5,&plan);
 *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x120)=status;
 if(EFI_ERROR(status) || !PbamEnableMmu(Copy,Original))return FALSE;
 status=PbamMapStandardPayload(&plan);
 *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x128)=status;
 *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x130)=plan.reserved_base;
 *(volatile UINT64 *)(UINTN)(BOARD_LOG+0x138)=plan.reserved_bytes;
 return !EFI_ERROR(status);
}
