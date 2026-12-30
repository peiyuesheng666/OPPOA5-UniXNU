/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <Uefi.h>
#include <Protocol/Cpu.h>
/* LOCAL BOARD DEBUG CONTRACT, not an upstream UniXNU/PI protocol and not a
 * HardwareInterrupt implementation. Published only after a real owned timer
 * handler, isolated GIC, TimerArch and core timer callback are established.
 * The separately reviewed board CpuDxe variant invokes Validate while actual
 * I is masked, switches ONLY its original shadow methods to original real
 * methods, then invokes Activated before its original optional IRQ enable.
 * No effect retries. Native Activated/fault rejection must fail-stop.
 */
#define PBAM_TIMER_CPU_READY_GUID {0x7d9914c7,0x7186,0x4d3f,{0x9b,0x8c,0xb9,0x3d,0x66,0x12,0x2a,0x6d}}
#define PBAM_TIMER_CPU_READY_REVISION 1ULL
typedef struct {
 UINT64 irqs,notifications,elapsed_100ns,period_100ns,last_iar,last_elr,last_spsr;
 UINT64 ctl,cval,count;
 UINT32 enable,pending,active,pmr,priority,error,state,activated;
} PbamTimerObservation;
typedef struct PbamTimerCpuReady PbamTimerCpuReady;
struct PbamTimerCpuReady {
 UINT64 revision;
 EFI_STATUS (EFIAPI *Validate)(PbamTimerCpuReady *,EFI_CPU_ARCH_PROTOCOL *);
 VOID (EFIAPI *Activated)(PbamTimerCpuReady *,EFI_CPU_ARCH_PROTOCOL *);
 /* Read-only diagnostic metadata, not image/partition/pixel readback. */
 EFI_STATUS (EFIAPI *Inspect)(PbamTimerCpuReady *,PbamTimerObservation *);
};
