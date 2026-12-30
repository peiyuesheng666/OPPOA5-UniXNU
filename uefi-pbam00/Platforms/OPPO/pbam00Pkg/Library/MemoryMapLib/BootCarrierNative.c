/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#if !defined(PBAM_BOOT_CARRIER_TEST) || defined(MDEPKG_NDEBUG)
#error Carrier native access requires explicit DEBUG selection
#endif
#include "BootCarrierNative.h"
#include "../../Sec/BoardLayout.h"
#include <Library/BaseMemoryLib.h>
#define PA_MASK 0x0000fffffffff000ULL
#define TABLE_FLAGS 3ULL
#define RW_WB_XN_FLAGS ((1ULL<<54)|(1ULL<<53)|(3ULL<<8)|(1ULL<<10)|3ULL)
static UINT64 probe(UINT64 a,BOOLEAN w){
 UINT64 v;
 if(w)__asm__ volatile("at s1e1w,%0"::"r"(a):"memory");
 else __asm__ volatile("at s1e1r,%0"::"r"(a):"memory");
 __asm__ volatile("isb\n mrs %0,par_el1":"=r"(v)::"memory");return v;
}
static EFI_STATUS regime(UINT64 *tcr,UINT64 *ttbr,UINT64 *mair,UINT64 *now){
 UINT64 el,daif,ctl,hz,mpidr,sctlr,ttbr1;
 __asm__ volatile("mrs %0,CurrentEL":"=r"(el));if(el!=4)return EFI_UNSUPPORTED;
 __asm__ volatile("mrs %0,daif":"=r"(daif));
 __asm__ volatile("mrs %0,cntv_ctl_el0":"=r"(ctl));
 __asm__ volatile("mrs %0,cntfrq_el0":"=r"(hz));
 __asm__ volatile("mrs %0,mpidr_el1":"=r"(mpidr));
 __asm__ volatile("mrs %0,sctlr_el1":"=r"(sctlr));
 if(daif!=0x3c0 || (ctl!=0 && ctl!=2) || hz!=PBAM_CARRIER_HZ ||
    (mpidr&0xff00ffffffULL) || (sctlr&0x1005)!=0x1005)return EFI_UNSUPPORTED;
 __asm__ volatile("mrs %0,tcr_el1":"=r"(*tcr));
 __asm__ volatile("mrs %0,ttbr0_el1":"=r"(*ttbr));
 __asm__ volatile("mrs %0,ttbr1_el1":"=r"(ttbr1));
 __asm__ volatile("mrs %0,mair_el1":"=r"(*mair));
 /* Strict original-style TTBR0 regime. Refuse TBI/HA/HD/HPD/AS/DS, tagging,
  * TTBR ASID/CnP and every unreviewed control instead of interpreting them.
  */
 const UINT64 allowed=63ULL|(3ULL<<8)|(3ULL<<10)|(3ULL<<12)|(1ULL<<23)|(3ULL<<30)|(7ULL<<32);
 unsigned t0=(unsigned)(*tcr&63);
 if((*tcr&~allowed) || t0<16 || t0>39 || !(*tcr&(1ULL<<23)) || ((*tcr>>30)&3)!=2 ||
    ((*tcr>>8)&3)!=1 || ((*tcr>>10)&3)!=1 || ((*tcr>>12)&3)!=3 ||
    ((*tcr>>32)&7)>5 || (*ttbr&~PA_MASK) || !*ttbr || ttbr1)return EFI_UNSUPPORTED;
 __asm__ volatile("isb\n mrs %0,cntvct_el0":"=r"(*now)::"memory");return EFI_SUCCESS;
}
static BOOLEAN table_readable(CONST PbamCarrierNative *c,UINT64 page){
 if((page&4095) || page<c->Tables.base || page>=c->Tables.end || c->Tables.end-page<4096)return FALSE;
 UINT64 r=probe(page,FALSE),w=probe(page,TRUE);
 return !(r&1) && !(w&1) && (r&PA_MASK)==page && (w&PA_MASK)==page && (r>>56)==0xff && (w>>56)==0xff;
}
static BOOLEAN leaf(CONST PbamCarrierNative *c,UINT64 page){
 UINT64 table=c->Ttbr;unsigned first=((unsigned)(c->Tcr&63)-16)/9;
 for(unsigned level=first;level<=3;level++){
  if(!table_readable(c,table))return FALSE;
  unsigned ix=(unsigned)((page>>(39-9*level))&511);
  UINT64 pte=((CONST volatile UINT64 *)(UINTN)table)[ix];
  if(level<3){if((pte&~PA_MASK)!=TABLE_FLAGS)return FALSE;table=pte&PA_MASK;}
  else{
   unsigned idx=(unsigned)((pte>>2)&7);
   if((pte&~(PA_MASK|0x1cULL))!=RW_WB_XN_FLAGS || (pte&PA_MASK)!=page || ((c->Mair>>(8*idx))&255)!=255)return FALSE;
  }
 }
 UINT64 r=probe(page,FALSE),w=probe(page,TRUE);
 return !(r&1) && !(w&1) && (r&PA_MASK)==page && (w&PA_MASK)==page && (r>>56)==255 && (w>>56)==255;
}
EFI_STATUS PbamCarrierNativeContinue(VOID *context){
 PbamCarrierNative *c=context;
 if(!c || c->Tables.base<SEC_ARENA_BASE || c->Tables.end>SEC_TOP || c->Tables.base>=c->Tables.end ||
    ((c->Tables.base|c->Tables.end)&4095) || !c->Started || c->Deadline<=c->Started ||
    c->Deadline-c->Started>PBAM_CARRIER_MAX_SECONDS*PBAM_CARRIER_HZ || c->Last<c->Started)return EFI_INVALID_PARAMETER;
 UINT64 tcr,ttbr,mair,now;EFI_STATUS s=regime(&tcr,&ttbr,&mair,&now);if(EFI_ERROR(s))return s;
 if(tcr!=c->Tcr || ttbr!=c->Ttbr || mair!=c->Mair || now<c->Last)return EFI_COMPROMISED_DATA;
 if(now>=c->Deadline)return EFI_TIMEOUT;
 c->Last=now;return EFI_SUCCESS;
}
EFI_STATUS PbamCarrierNativeAccess(VOID *context,Span run){
 PbamCarrierNative *c=context;EFI_STATUS s=PbamCarrierNativeContinue(c);if(EFI_ERROR(s))return s;
 if(run.base<0x10000000ULL || run.end<=run.base || run.end>0xffc00000ULL ||
    run.end-run.base>SIZE_512MB || ((run.base|run.end)&4095) ||
    (run.base<SEC_TOP && SEC_FV_BASE<run.end) ||
    run.end>(1ULL<<(64-(c->Tcr&63))))return EFI_INVALID_PARAMETER;
 for(UINT64 page=run.base;page<run.end;page+=4096){
  /* Inspect without ever reading/writing the candidate RAM page itself. */
  if(!leaf(c,page))return EFI_ACCESS_DENIED;
  if((page&0xffff)==0){s=PbamCarrierNativeContinue(c);if(EFI_ERROR(s))return s;}
 }
 return PbamCarrierNativeContinue(c);
}
EFI_STATUS PbamInitCarrierNative(PbamCarrierNative *c,Span tables,UINT64 start,UINT64 stop,PbamCarrierTestOps *ops){
 if(!c || !ops)return EFI_INVALID_PARAMETER;
 ZeroMem(c,sizeof *c);ZeroMem(ops,sizeof *ops);
 if(tables.base<SEC_ARENA_BASE || tables.end>SEC_TOP || tables.end<=tables.base ||
    ((tables.base|tables.end)&4095) || !start || stop<=start || stop-start>PBAM_CARRIER_MAX_SECONDS*PBAM_CARRIER_HZ)return EFI_INVALID_PARAMETER;
 PbamCarrierNative n={0};n.Tables=tables;n.Started=start;n.Deadline=stop;
 EFI_STATUS s=regime(&n.Tcr,&n.Ttbr,&n.Mair,&n.Last);if(EFI_ERROR(s))return s;
 if(n.Last<start)return EFI_COMPROMISED_DATA;
 if(n.Last>=stop)return EFI_TIMEOUT;
 if(!table_readable(&n,n.Ttbr))return EFI_ACCESS_DENIED;
 *c=n;ops->Context=c;ops->Continue=PbamCarrierNativeContinue;ops->CheckAccess=PbamCarrierNativeAccess;return EFI_SUCCESS;
}
