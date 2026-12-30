/* QEMU ONLY. No watchdog/backend, no phone candidate. All source pages are
 * supplied by the single QEMU Image loader. No second FAT/FD loader is used.
 * Does not establish the PBAM00 LK physical loading or DMA contract. */
#ifndef PBAM_QEMU_NATIVE_CARRIER
#error Explicit model only
#endif
#include "NativeCarrier.h"
#include "../Sec/BoardLayout.h"
#include "../Library/MemoryMapLib/NativeImageSource.h"
#include <libfdt.h>
extern unsigned char _start[],stack_top[],payload_start[],payload_end[];
extern void *memcpy(void *,const void *,unsigned long);
static unsigned u32(const unsigned char *p){return p[0]|((unsigned)p[1]<<8)|((unsigned)p[2]<<16)|((unsigned)p[3]<<24);}
static unsigned long long u64(const unsigned char *p){return u32(p)|((unsigned long long)u32(p+4)<<32);}
/* Model-only physical reader. The observer independently gates all source
 * ranges before invoking this callback. This backend has its own 68-byte
 * allowlist; no MMIO or arbitrary source-buffer access is provided here. */
__attribute__((noinline)) static int native_source_word(void *context,Phys address,unsigned *value) {
 Phys base=*(const Phys *)context;
 if (!value || (address&3) ||
     !((address>=base && address<base+64) || address==base+PBAM_IMAGE_STARTUP_RVA)) return 0;
 *value=*(const volatile unsigned *)(unsigned long)address;
 return 1;
}
_Static_assert(PBAM_NATIVE_SHIM_RVA==PBAM_IMAGE_SHIM_RVA,"model/source Shim layout");
_Static_assert(PBAM_NATIVE_STARTUP==PBAM_IMAGE_STARTUP_RVA,"model/source startup");
_Static_assert(PBAM_NATIVE_FOOTPRINT==PBAM_IMAGE_DECLARED_BYTES,"model/source footprint");
Phys prepare(const void *dt) {
 Phys shim,top;
 __asm__ volatile("adr %0, _start\n adr %1, stack_top" : "=r"(shim),"=r"(top));
 Phys image=shim-PBAM_NATIVE_SHIM_RVA;
 if ((Phys)payload_end<=shim || (Phys)payload_end>top ||
     (Phys)payload_end-(Phys)payload_start!=SEC_FV_SIZE) return 0;
 const Span firmware={SEC_FV_BASE,SEC_TOP};
 PbamNativeImageObservation observed;
 /* QEMU owns the complete input Image. This model-only context is NOT an
  * enumeration of real LK/DMA owners or phone qualification. FDT is already
  * accessible under the explicit model entry fixture. */
 if (!dt || PbamObserveNativeImageSource(dt,fdt_totalsize(dt),(Phys)dt,shim,top,
        &firmware,1,native_source_word,&image,&observed)!=PBAM_IMAGE_OK) return 0;
 const unsigned char *source=(const void *)observed.plan.image.base;
 const unsigned char *meta=source+0x1000;
 if(u64(meta)!=PBAM_NATIVE_MAGIC || u64(meta+8)!=PBAM_NATIVE_FAT_RVA ||
    u64(meta+16)!=PBAM_NATIVE_FAT_BYTES || u64(meta+24)!=PBAM_NATIVE_SHIM_RVA ||
    u64(meta+32)!=PBAM_NATIVE_FOOTPRINT ||
    source[PBAM_NATIVE_FAT_RVA+510]!=0x55 || source[PBAM_NATIVE_FAT_RVA+511]!=0xaa)return 0;
 Span owner={image,image+PBAM_NATIVE_FOOTPRINT};
 if(PbamCheckHandoff(dt,fdt_totalsize(dt),(Phys)dt,&owner,1,SEC_FV_BASE,SEC_TOP-SEC_FV_BASE)!=PBAM_OK)return 0;
 if((Phys)dt<owner.end && owner.base<(Phys)dt+fdt_totalsize(dt))return 0;
 memcpy((void *)SEC_FV_BASE,payload_start,SEC_FV_SIZE);
 volatile unsigned long long *log=(void *)BOARD_LOG;
 for(unsigned i=0;i<4096/8;i++)log[i]=0;
 volatile PbamNativeCarrier *out=(void *)PBAM_NATIVE_LOG;
 out->image=image;out->loaded=(Phys)payload_end-image;out->footprint=PBAM_NATIVE_FOOTPRINT;
 out->shim=shim;out->stack=top;out->fat=image+PBAM_NATIVE_FAT_RVA;
 out->bytes=PBAM_NATIVE_FAT_BYTES;out->entry=PBAM_NATIVE_SEC_ENTRY;out->dt=(Phys)dt;
 __asm__ volatile("dsb sy" ::: "memory");out->magic=PBAM_NATIVE_MAGIC;
 return PBAM_NATIVE_SEC_ENTRY;
}
