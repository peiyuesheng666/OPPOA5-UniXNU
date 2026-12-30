/* QEMU ONLY: real raw Image -> bounded source observer -> private handoff ->
 * actual SEC wrapper. No hardware watchdog, display, PMIC or phone candidate.
 * QEMU supplies all RAM/source lifetime; this is NOT LK/DMA evidence. */
#if !defined(PBAM_QEMU_IMAGE_RESERVATION) || defined(PBAM_DEBUG_GUARD)
#error Isolated model only, never a phone boot candidate
#endif
#include "ImageReservationFixture.h"
#include "../Sec/BoardLayout.h"
#include "../Library/MemoryMapLib/NativeImageHandoff.h"
#include <libfdt.h>
extern unsigned char _start[],stack_top[],payload_start[],payload_end[];
extern void *memcpy(void *,const void *,unsigned long);
typedef struct {Phys base;unsigned reads,writes,barriers;} Context;
__attribute__((noinline)) static int source_read(void *ctx,Phys at,unsigned *value) {
 Context *c=ctx;
 if(!value || (at&3) || c->reads>=17 ||
    !((at>=c->base && at<c->base+64) || at==c->base+PBAM_IMAGE_STARTUP_RVA))return 0;
 *value=*(const volatile unsigned *)(unsigned long)at;c->reads++;return 1;
}
static int log_write(void *ctx,unsigned word,unsigned value) {
 Context *c=ctx;
 if(word<PBAM_IMAGE_HANDOFF_WORD || word>=PBAM_IMAGE_HANDOFF_WORD+PBAM_IMAGE_HANDOFF_WORDS)return 0;
 ((volatile unsigned *)(unsigned long)BOARD_LOG)[word]=value;c->writes++;return 1;
}
static int log_barrier(void *ctx) {
 Context *c=ctx;__asm__ volatile("dsb sy" ::: "memory");c->barriers++;return 1;
}
Phys prepare(const void *dt) {
 Phys start,top;
 __asm__ volatile("adr %0, _start\n adr %1, stack_top":"=r"(start),"=r"(top));
 if((Phys)dt!=PBAM_IMAGE_MODEL_DT || top-start!=PBAM_IMAGE_MODEL_SHIM_BYTES ||
    (Phys)payload_end-(Phys)payload_start!=SEC_FV_SIZE || (Phys)payload_end>top)return 0;
 Context c={start-PBAM_IMAGE_SHIM_RVA,0,0,0};
 const Span live[]={{SEC_FV_BASE,SEC_TOP},{PBAM_IMAGE_MODEL_SLOT,PBAM_IMAGE_MODEL_SLOT+4096ULL}};
 PbamNativeImageObservation observed;
 if(PbamObserveNativeImageSource(dt,fdt_totalsize(dt),(Phys)dt,start,top,live,2,
     source_read,&c,&observed)!=PBAM_IMAGE_OK || c.reads!=17)return 0;
 Span source=observed.plan.image;
 if(PbamCheckHandoff(dt,fdt_totalsize(dt),(Phys)dt,&source,1,
       SEC_FV_BASE,SEC_TOP-SEC_FV_BASE)!=PBAM_OK)return 0;
 memcpy((void *)(unsigned long)SEC_FV_BASE,payload_start,SEC_FV_SIZE);
 volatile unsigned *log=(volatile unsigned *)(unsigned long)BOARD_LOG;
 for(unsigned i=0;i<1024;i++)log[i]=0;
 log[6]=PBAM_IMAGE_MODEL_NONCE;log[7]=~PBAM_IMAGE_MODEL_NONCE;
 PbamImageBinding binding={PBAM_IMAGE_MODEL_NONCE,(unsigned)(Phys)dt,
  fdt_totalsize(dt),PBAM_IMAGE_MODEL_SLOT,PBAM_IMAGE_MODEL_BUILD,PBAM_IMAGE_MODEL_SHIM_BYTES};
 if(!PbamPublishImageHandoff(&observed,&binding,log_write,log_barrier,&c))return 0;
 log[24]=c.reads;log[25]=~c.reads;log[26]=c.writes;log[27]=c.barriers;
 __asm__ volatile("dsb sy" ::: "memory");log[5]=0x41354631;
 __asm__ volatile("dsb sy" ::: "memory");
 return PBAM_IMAGE_MODEL_SEC_ENTRY;
}
