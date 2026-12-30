/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "PhoneBootRamMmu.h"
enum PbamPhoneRamStage {
 PbamPhoneRamNone,PbamPhoneRamPlanned,PbamPhoneRamMapped,
 PbamPhoneRamTested,PbamPhoneRamPublished,PbamPhoneRamHeld
};
typedef struct {
 PbamPhoneBootRamPlan Plan;
 PbamPhoneBootRamTestResult Test;
 enum PbamPhoneRamStage Stage;
} PbamPhoneRamPreparation;
/* Unselected DEBUG SEC coordinator; all physical ownership/lifetime and
 * complete-input prerequisites in PhoneBootRam.h MUST already be satisfied.
 * No bool or this function's success is evidence of those prerequisites.
 * State/stack/code/Dt/Live/Native/Out remain stable, nonaliasing, outside Run.
 * No AP/peripheral/guard writes. Original Image stays untouched. PHIT arena
 * bounds stay fixed; page-table allocation and HOB append advance free bounds.
 * Success publishes standard TESTED RAM AND holds the entire new span as
 * EfiBootServicesData until a separate DXE consumer verifies real CPU memory
 * attribute services and explicitly frees it. This function never enters DXE
 * or XNU and never grants an automatic release on construction alone.
 * Out retains last completed stage and diagnostics on failure; the caller
 * MUST abandon this boot after any failure, even after partial publication.
 */
EFI_STATUS PbamPreparePhoneBootRam(CONST VOID *Dt,UINTN Bytes,UINT64 FdtPhys,
 Span Image,CONST Span *Live,unsigned Count,Span Arena,PbamCarrierNative *Native,
 PbamPhoneRamPreparation *Out);
