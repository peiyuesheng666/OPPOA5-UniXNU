/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <PiDxe.h>
#include <Protocol/Timer.h>
#include <Protocol/DebugSupport.h>
#include "Ppi20TimerService.h"
/* PI TimerArch adapter, NOT an interrupt-controller protocol or installer.
 * Attach only after the native caller has opened the owned service with the
 * real FDT/MMU/CpuArch backend. No protocol publishing or CPU activation here.
 * CPU0/EL1 single-threaded: mask saves actual DAIF and masks I/F. Pinned Mu
 * real ArmEnableInterrupts clears I/F together: accept 300/340/380/3c0 with
 * D/A masked; restore exact saved I/F only after isolation was revalidated.
 * Methods never Raise/RestoreTPL: CoreRestoreTpl does not preserve DAIF.I.
 * IRQ uses the ORIGINAL CpuArch frame/ERET. It raises TPL_HIGH_LEVEL for the
 * notification; all core state is committed before RestoreTPL may reenter.
 * A fatal fault keeps CPU I masked, masks the saved frame, and may retain
 * TPL_HIGH_LEVEL; caller must fail-stop under the unchanged test guard.
 * EBS event only quiesces; it DOES NOT restore PMR, unhook, change mappings,
 * or assert that EBS completed. Post-success cleanup/ownership is separate.
 */
typedef struct {
 void *opaque;
 int (*mask)(void *,uint64_t *);
 int (*restore)(void *,uint64_t);
 /* Native fault trap MUST NOT return into a CoreRestoreTpl dispatcher that
  * can reopen IRQ. Synthetic tests may return to inspect the failure. */
 void (*fault)(void *);
} PbamTimerArchGate;
typedef struct {
 EFI_TIMER_ARCH_PROTOCOL protocol; /* first member, actual PI ABI */
 PbamTimerService *service;
 EFI_BOOT_SERVICES *bs;
 EFI_TIMER_NOTIFY notify;
 PbamTimerArchGate gate;
 unsigned attached,fault,exit_seen;
 uint64_t notifications,elapsed_100ns;
} PbamTimerArch;
EFI_STATUS PbamTimerArchAttach(PbamTimerArch *,PbamTimerService *,EFI_BOOT_SERVICES *,const PbamTimerArchGate *);
EFI_STATUS PbamTimerArchIrq(PbamTimerArch *,unsigned,EFI_SYSTEM_CONTEXT);
VOID EFIAPI PbamTimerArchExitEvent(EFI_EVENT,VOID *);
/* Native AArch64 gate functions; no Boot Services or privileged host tests. */
int PbamTimerArchNativeMask(void *,uint64_t *);
int PbamTimerArchNativeRestore(void *,uint64_t);
