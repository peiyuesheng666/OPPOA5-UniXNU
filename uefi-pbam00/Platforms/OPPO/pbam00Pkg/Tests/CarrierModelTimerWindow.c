/* Explicit QEMU-only synchronous-IO timing accommodation, not a guard. */
#if !defined(PBAM_QEMU_CARRIER_TIMER_WINDOW) || defined(MDEPKG_NDEBUG)
#error Explicit QEMU-only DEBUG timer window required
#endif
#include <Uefi.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/Timer.h>
__attribute__((noinline)) VOID PbamCarrierModelTimerCheckpoint(UINT64 Period,EFI_STATUS Status) {
 __asm__ volatile(""::"r"(Period),"r"(Status):"memory");
}
EFI_STATUS PbamCarrierModelTimerWindow(UINT64 Period) {
 EFI_TIMER_ARCH_PROTOCOL *Timer=NULL;
 EFI_STATUS Status=gBS->LocateProtocol(&gEfiTimerArchProtocolGuid,NULL,(VOID **)&Timer);
 if(!EFI_ERROR(Status))Status=Timer->SetTimerPeriod(Timer,Period);
 PbamCarrierModelTimerCheckpoint(Period,Status);
 return Status;
}
