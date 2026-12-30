/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "OwnedRam.h"
#include "BootCarrierTest.h"

/* Experimental normal Linux/Image handoff, NOT a RAM-ownership proof.
 * /memory minus reservations is only a geometry input. Before any physical
 * use the platform must independently establish the normal boot contract:
 * initialized non-secure HLOS DDR, stopped other APs, no outstanding DMA into
 * this span, and all retained firmware inputs in Live. Pattern tests cannot
 * prove that contract. Never use a Recovery allocation from another boot.
 *
 * This deliberately uses the phone's upper DDR bank, not the synthetic
 * 0x24000000 QEMU resource, and never reclaims any original Image byte.
 */
#define PBAM_PHONE_BOOT_RAM_BYTES 0x12000000ULL
#define PBAM_PHONE_BOOT_RAM_FLOOR 0xc0000000ULL
#define PBAM_PHONE_BOOT_RAM_CEILING 0xffc00000ULL
#define PBAM_PHONE_BOOT_RAM_PASSES 3u
typedef struct {
 PbamOwnedRamPlan Ram;
 Span Image;
 unsigned CandidatesChecked;
} PbamPhoneBootRamPlan;

/* Pure planning: no physical RAM access, MMU/HOB change or authorization.
 * Requires an explicit full Image extent and retains both guard pages.
 */
EFI_STATUS PbamPlanPhoneBootRam(CONST VOID *Dt,UINTN Bytes,UINT64 FdtPhys,
 Span Image,CONST Span *Live,unsigned Count,Span Arena,PbamPhoneBootRamPlan *Out);

typedef struct {
 UINT64 WrittenBytes,VerifiedBytes,FaultAddress,Expected,Observed;
 unsigned CompletedPasses;
} PbamPhoneBootRamTestResult;

/* Destructive full-span address/~address/zero test. Caller already owns Run
 * under the contract above and has verified RW/WB/XN identity mappings.
 * No HOB mutation, allocation, MMU change, peripheral write or watchdog pet.
 * Single-thread SEC caller; Run, Ops, Context, Out, stack, code and all input
 * state must remain stable and non-aliasing. All state except Run must be
 * accessible OUTSIDE Run throughout. No concurrent CPU/DMA users permitted.
 * All blocks are written before ANY is verified (cross-page alias detection).
 * Failure leaves partially changed RAM; caller must abandon this boot path.
 */
EFI_STATUS PbamTestPhoneBootRam(Span Run,CONST PbamCarrierTestOps *Ops,
 PbamPhoneBootRamTestResult *Out);
