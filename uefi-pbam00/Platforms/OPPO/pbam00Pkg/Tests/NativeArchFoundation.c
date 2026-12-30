/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Explicit DEBUG native diagnostic, called by BoardDarwinDxe after47 records.
 * No model mailbox, GIC MMIO, IRQ unmask, timer control/cval, or guard writes.
 * Only the owned test BRK is resumable. This does NOT invoke EBS or XNU.
 */
#if !defined(PBAM_NATIVE_ARCH_FOUNDATION) || defined(MDEPKG_NDEBUG)
#error Native foundation diagnostic requires explicit DEBUG opt-in
#endif
#include "ArchFoundationCore.h"
#ifdef PBAM_NATIVE_ARCH_QUIESCENT
#include <Library/ArmLib.h>
#endif
#include "../Sec/BoardLayout.h"
#include "../Sec/DebugJournalDescriptor.h"
#include "NativeArchJournal.h"
static inline int BoardJournalAccessible(unsigned long long slot) {
    unsigned long long el,control,par;
    __asm__ volatile ("mrs %0, CurrentEL" : "=r"(el));
    if (el!=4) return 0;
    __asm__ volatile ("mrs %0, sctlr_el1" : "=r"(control));
    if (!(control&1)) return !(control&4);
    __asm__ volatile ("at s1e1w, %1\n isb\n mrs %0, par_el1"
                      : "=r"(par) : "r"(slot) : "memory");
    return !(par&1) && (par&0x0000fffffffff000ULL)==slot && !(par>>56);
}
EFI_STATUS EFIAPI PbamNativeArchFoundation(VOID) {
    UINT64 el;__asm__ volatile("mrs %0,CurrentEL":"=r"(el));
    if(el!=4 || ReadDaif()!=0x3c0)return EFI_UNSUPPORTED;
    UINT64 timer=ReadTimerControl();
#ifdef PBAM_NATIVE_ARCH_QUIESCENT
    /* PBAM00 measured CNTV_CTL=2: ENABLE=0, IMASK=1. Counter-based
     * delay does not require changing IMASK. Accept only0 or2, never an
     * enabled/unknown control value; preserve the full value across the test.
     * No timer control/CVAL/TVAL, interrupt mask or guard writes here. */
    if(timer!=0 && timer!=ARM_ARCH_TIMER_IMASK)return EFI_UNSUPPORTED;
#else
    if(timer!=0)return EFI_UNSUPPORTED;
#endif
    volatile unsigned *log=(volatile unsigned *)(UINTN)BOARD_LOG;unsigned long long slot=0;
    unsigned nonce=log[6];
    if(!journal_descriptor(log,SEC_FV_BASE,SEC_TOP,&slot) || !BoardJournalAccessible(slot) ||
       !native_arch_ready((const volatile unsigned *)(UINTN)slot,4096,nonce))return EFI_NOT_READY;
    UINT64 vbar=ReadVbar(),hz=GetPerformanceCounterProperties(NULL,NULL);
    if(!vbar || (vbar&0x7ff) || !hz || hz>1000000000ULL)return EFI_UNSUPPORTED;
    unsigned data[5]={(unsigned)vbar,(unsigned)(vbar>>32),(unsigned)hz,(unsigned)ReadDaif(),(unsigned)ReadTimerControl()};
    if(!native_arch_emit((volatile unsigned *)(UINTN)slot,4096,data,PBAM_ARCH_PRE,nonce))return EFI_DEVICE_ERROR;
    EFI_STATUS status=ArchFoundationRun();
    UINT64 delay=R.EndCount-R.StartCount,stall=R.StallEnd-R.StallStart;
    unsigned flags=(1u<<16)|(unsigned)((status>>32)&0x80000000ULL);
#define FLAG(b,condition) do {if(condition)flags|=1u<<(b);}while(0)
    FLAG(0,status==EFI_SUCCESS);FLAG(1,R.Stage==4);FLAG(2,R.ExceptionCount==1);
    FLAG(3,R.X0==0x12345678);FLAG(4,R.X18==0x76543210);FLAG(5,R.DuplicateStatus==EFI_ALREADY_STARTED);
    FLAG(6,R.RegisterStatus==0 && R.UnregisterStatus==0);FLAG(7,R.UnsupportedStatus==EFI_UNSUPPORTED);
    FLAG(8,R.TrapResult==0 && R.Resumed==1);FLAG(9,R.Frequency==hz);FLAG(10,R.Vbar==vbar);
    FLAG(11,R.Cpu!=0);FLAG(12,R.DelayReturned==1000000);FLAG(13,R.ConvertedNs==1000000000);
    FLAG(14,R.StallStatus==0);FLAG(15,R.TimerControlBefore==R.TimerControlAfter && R.PstateBefore==R.PstateAfter);
    FLAG(17,(status&0x7fffffff00000000ULL)!=0 || delay>0xffffffffULL || stall>0xffffffffULL);
#undef FLAG
    data[0]=(unsigned)R.Esr;data[1]=(unsigned)R.Elr;data[2]=(unsigned)(R.Elr>>32);data[3]=(unsigned)status;data[4]=flags;
    if(!native_arch_emit((volatile unsigned *)(UINTN)slot,4096,data,PBAM_ARCH_TRAP,nonce))return EFI_DEVICE_ERROR;
    data[0]=delay>0xffffffffULL?0xffffffffu:(unsigned)delay;
    data[1]=stall>0xffffffffULL?0xffffffffu:(unsigned)stall;
    data[2]=(unsigned)R.TimerControlBefore;data[3]=(unsigned)R.TimerControlAfter;
    data[4]=((unsigned)R.PstateBefore&0xffffu)|((unsigned)R.PstateAfter<<16);
    if(!native_arch_emit((volatile unsigned *)(UINTN)slot,4096,data,PBAM_ARCH_DELAY,nonce))return EFI_DEVICE_ERROR;
    return (flags==0x1ffffu && delay>=(hz+999)/1000 && stall>=(hz+999)/1000)?EFI_SUCCESS:EFI_DEVICE_ERROR;
}
