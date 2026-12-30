/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Explicit DEBUG observation of the missing native diagnostic boundary.
 * Reads CPU state only. No BRK, IRQ changes, timer control, delay, EBS or XNU.
 * The existing journal maps Device/XN and has exactly three free suffix rows.
 */
#if !defined(PBAM_NATIVE_ARCH_FOUNDATION) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG native selection required
#endif
#include <Uefi.h>
#include <Library/BaseLib.h>
#include "../Sec/BoardLayout.h"
#include "../Sec/DebugJournalDescriptor.h"
#include "NativeArchJournal.h"
#define PRECHECK_ENTRY 0x41354170u
#define PRECHECK_PUBLISH 0x41354171u
#define PRECHECK_READY 0x41354172u
STATIC UINT64 Slot,StartTicks;
STATIC unsigned Nonce,PrefixReady;
STATIC UINT64 ReadEl(VOID){UINT64 v;__asm__ volatile("mrs %0,CurrentEL":"=r"(v));return v;}
STATIC UINT64 ReadDaif(VOID){UINT64 v;__asm__ volatile("mrs %0,daif":"=r"(v));return v;}
STATIC UINT64 ReadCtl(VOID){UINT64 v;__asm__ volatile("mrs %0,cntv_ctl_el0":"=r"(v));return v;}
STATIC UINT64 ReadHz(VOID){UINT64 v;__asm__ volatile("mrs %0,cntfrq_el0":"=r"(v));return v;}
STATIC UINT64 ReadVbar(VOID){UINT64 v;__asm__ volatile("mrs %0,vbar_el1":"=r"(v));return v;}
STATIC UINT64 ReadTicks(VOID){UINT64 v;__asm__ volatile("isb\n mrs %0,cntvct_el0":"=r"(v)::"memory");return v;}
STATIC BOOLEAN Accessible(UINT64 slot) {
 UINT64 ctl,par;
 if(ReadEl()!=4)return FALSE;
 __asm__ volatile("mrs %0,sctlr_el1":"=r"(ctl));
 if(!(ctl&1))return !(ctl&4);
 __asm__ volatile("at s1e1w,%1\n isb\n mrs %0,par_el1":"=r"(par):"r"(slot):"memory");
 return !(par&1) && (par&0x0000fffffffff000ULL)==slot && !(par>>56);
}
STATIC BOOLEAN Emit(unsigned Tag,unsigned a,unsigned b,unsigned c,unsigned d,unsigned e) {
 unsigned record[8]={a,b,c,d,e,Tag,Nonce,~Nonce};
 return journal_append((volatile unsigned *)(UINTN)Slot,4096,
                       (const volatile unsigned char *)record);
}
EFI_STATUS EFIAPI PbamNativePrecheckBegin(VOID) {
 if(Slot || ReadEl()!=4)return EFI_UNSUPPORTED;
 volatile unsigned *log=(volatile unsigned *)(UINTN)BOARD_LOG;
 unsigned long long selected=0;
 Nonce=log[6];
 if(!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&selected) || !Accessible(selected) ||
    !native_arch_ready((const volatile unsigned *)(UINTN)selected,4096,Nonce))
  return EFI_NOT_READY;
 Slot=selected;PrefixReady=1;StartTicks=ReadTicks();
 UINT64 hz=ReadHz();
 /* Truncation is an explicit flag, never silently accepting an oversized CNTFRQ. */
 unsigned flags=0x10001u|(hz>0xffffffffULL?2u:0u);
 return Emit(PRECHECK_ENTRY,(unsigned)ReadEl(),(unsigned)ReadDaif(),
             (unsigned)ReadCtl(),(unsigned)hz,flags)?EFI_SUCCESS:EFI_DEVICE_ERROR;
}
STATIC unsigned PublicationCode(CONST CHAR8 *Result) {
 STATIC CONST CHAR8 *Names[]={
  "DXE:FDT+TABLE+MAP\n","DXE:MMU_OFF\n","DXE:HOB\n","DXE:MAGIC\n",
  "DXE:SIZE\n","DXE:PAGES\n","DXE:INSTALL\n","DXE:TABLE\n",
  "DXE:QUERY\n","DXE:POOL\n","DXE:MAP\n"
 };
 if(!Result)return 0xffffffffu;
 for(unsigned i=0;i<sizeof(Names)/sizeof(Names[0]);i++)
  if(!AsciiStrCmp(Result,Names[i]))return i;
 return 0xfffffffeu;
}
EFI_STATUS EFIAPI PbamNativePrecheckEnd(CONST CHAR8 *Result) {
 if(!Slot || !Nonce || !PrefixReady || !Accessible(Slot))return EFI_NOT_READY;
 unsigned code=PublicationCode(Result);
 UINT64 elapsed=ReadTicks()-StartTicks;
 if(!Emit(PRECHECK_PUBLISH,code,(unsigned)elapsed,(unsigned)(elapsed>>32),
          (unsigned)ReadDaif(),(unsigned)ReadCtl()))return EFI_DEVICE_ERROR;
 unsigned long long selected=0;
 volatile unsigned *log=(volatile unsigned *)(UINTN)BOARD_LOG;
 UINT64 el=ReadEl(),daif=ReadDaif(),ctl=ReadCtl(),hz=ReadHz(),vbar=ReadVbar();
 unsigned flags=0;
#define CHECKBIT(n,c) do{if(c)flags|=1u<<(n);}while(0)
 CHECKBIT(0,el==4);CHECKBIT(1,daif==0x3c0);CHECKBIT(2,ctl==0);
 CHECKBIT(3,hz>0 && hz<=1000000000ULL);
 CHECKBIT(4,vbar!=0 && !(vbar&0x7ff));
 CHECKBIT(5,journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&selected) && selected==Slot && log[6]==Nonce);
 CHECKBIT(6,Accessible(Slot));CHECKBIT(7,PrefixReady==1);CHECKBIT(8,code==0);
 CHECKBIT(9,hz>0xffffffffULL || elapsed>0xffffffffULL);
#undef CHECKBIT
 if(!Emit(PRECHECK_READY,(unsigned)vbar,(unsigned)(vbar>>32),flags,
          (unsigned)hz,elapsed>0xffffffffULL?0xffffffffu:(unsigned)elapsed))
  return EFI_DEVICE_ERROR;
 return (flags==0x1ffu)?EFI_SUCCESS:EFI_UNSUPPORTED;
}
