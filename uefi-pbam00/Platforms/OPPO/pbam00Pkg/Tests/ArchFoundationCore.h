#pragma once
/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Explicit DEBUG diagnostic core; never selected by a default/release build.
 * Real CpuArch exception registration, ARM TimerLib and UEFI Stall.
 * Does NOT provide a timer protocol or claim successful ExitBootServices.
 */
#include <Uefi.h>
#include <Protocol/Cpu.h>
#include <Protocol/DebugSupport.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#define MAGIC 0x315243414d414250ULL
typedef struct {
 UINT64 Magic,Stage,Status,Cpu,Vbar,Frequency,StartCount,EndCount;
 UINT64 DelayReturned,ExceptionCount,Kind,Esr,Elr,Far,Spsr,X0,X18,Lr;
 UINT64 Resumed,TimerControlBefore,TimerControlAfter,PstateBefore,PstateAfter;
 UINT64 RegisterStatus,DuplicateStatus,UnregisterStatus,UnsupportedStatus;
 UINT64 ConvertedNs,StallStart,StallEnd,StallStatus,TrapResult;
} FOUNDATION_RESULT;
STATIC volatile FOUNDATION_RESULT R;
extern UINT64 EFIAPI FoundationTrap(VOID);
extern VOID FoundationBrkSite(VOID);
extern VOID FoundationAfterBrk(VOID);
STATIC UINT64 ReadVbar(VOID){UINT64 v;__asm__ volatile("mrs %0,vbar_el1":"=r"(v));return v;}
STATIC UINT64 ReadTimerControl(VOID){UINT64 v;__asm__ volatile("mrs %0,cntv_ctl_el0":"=r"(v));return v;}
STATIC UINT64 ReadDaif(VOID){UINT64 v;__asm__ volatile("mrs %0,daif":"=r"(v));return v;}
STATIC VOID EFIAPI FoundationHandler(EFI_EXCEPTION_TYPE Kind,EFI_SYSTEM_CONTEXT Context){
 EFI_SYSTEM_CONTEXT_AARCH64 *c=Context.SystemContextAArch64;
 R.ExceptionCount++;R.Kind=Kind;R.Esr=c->ESR;R.Elr=c->ELR;R.Far=c->FAR;
 R.Spsr=c->SPSR;R.X0=c->X0;R.X18=c->X18;R.Lr=c->LR;
 /* Only this test BRK may be resumed. Never skip a firmware/kernel fault. */
 if(Kind!=EXCEPT_AARCH64_SYNCHRONOUS_EXCEPTIONS || c->ELR!=(UINTN)FoundationBrkSite ||
    c->ESR!=0xf200a510ULL || c->X0!=0x12345678 || c->X18!=0x76543210){
  R.Stage=0xf001;CpuDeadLoop();
 }
 c->ELR=(UINTN)FoundationAfterBrk;
}
EFI_STATUS EFIAPI ArchFoundationRun(VOID){
 EFI_CPU_ARCH_PROTOCOL *cpu=NULL;UINT64 lo=0,hi=0;EFI_STATUS status;
 ZeroMem((VOID *)&R,sizeof(R));R.Magic=MAGIC;R.Stage=1;R.Status=EFI_NOT_STARTED;
 status=gBS->LocateProtocol(&gEfiCpuArchProtocolGuid,NULL,(VOID **)&cpu);
 if(EFI_ERROR(status)){R.Status=status;return status;}R.Cpu=(UINTN)cpu;
 R.Vbar=ReadVbar();R.TimerControlBefore=ReadTimerControl();R.PstateBefore=ReadDaif();
 R.Frequency=GetPerformanceCounterProperties(&lo,&hi);
 if(!R.Vbar || (R.Vbar&0x7ff) || !R.Frequency || lo!=0 || hi!=MAX_UINT64){R.Status=EFI_DEVICE_ERROR;return EFI_DEVICE_ERROR;}
 R.RegisterStatus=cpu->RegisterInterruptHandler(cpu,0,FoundationHandler);
 if(EFI_ERROR(R.RegisterStatus)){R.Status=R.RegisterStatus;return R.Status;}
 R.DuplicateStatus=cpu->RegisterInterruptHandler(cpu,0,FoundationHandler);
 R.UnsupportedStatus=cpu->RegisterInterruptHandler(cpu,4,FoundationHandler);
 if(R.DuplicateStatus!=EFI_ALREADY_STARTED || R.UnsupportedStatus!=EFI_UNSUPPORTED){R.Stage=0xf002;CpuDeadLoop();}
 R.Stage=2;R.TrapResult=FoundationTrap();R.Resumed=1;R.Stage=3;
 R.UnregisterStatus=cpu->RegisterInterruptHandler(cpu,0,NULL);
 if(R.TrapResult || R.ExceptionCount!=1 || EFI_ERROR(R.UnregisterStatus)){R.Status=EFI_DEVICE_ERROR;return EFI_DEVICE_ERROR;}
 R.StartCount=GetPerformanceCounter();R.DelayReturned=NanoSecondDelay(1000000);R.EndCount=GetPerformanceCounter();
 R.ConvertedNs=GetTimeInNanoSecond(R.Frequency);
 R.StallStart=GetPerformanceCounter();R.StallStatus=gBS->Stall(1000);R.StallEnd=GetPerformanceCounter();
 R.TimerControlAfter=ReadTimerControl();R.PstateAfter=ReadDaif();
 if(R.DelayReturned!=1000000 || R.EndCount-R.StartCount<(R.Frequency+999)/1000 ||
    R.ConvertedNs!=1000000000 || EFI_ERROR(R.StallStatus) ||
    R.StallEnd-R.StallStart<(R.Frequency+999)/1000 ||
    R.TimerControlBefore!=R.TimerControlAfter || R.PstateBefore!=R.PstateAfter){R.Status=EFI_DEVICE_ERROR;return EFI_DEVICE_ERROR;}
 R.Stage=4;R.Status=EFI_SUCCESS;return EFI_SUCCESS;
}
