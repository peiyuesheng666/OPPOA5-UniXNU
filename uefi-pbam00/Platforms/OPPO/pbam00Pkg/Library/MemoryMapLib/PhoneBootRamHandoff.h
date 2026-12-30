/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "PhoneBootRam.h"
#include "../DebugGuardLib/GuardEpoch.h"
/* Private SEC -> DXE provenance, not ownership/authentication. Created only
 * AFTER the actual mapper/test/publish/hold sequence has succeeded. It cannot
 * establish the external physical handoff/DMA prerequisites of that sequence.
 * All pointers/ranges describe THIS boot; the entire source Image stays held.
 */
#define PBAM_PHONE_RAM_HANDOFF_GUID \
 {0x05f781cd,0x6475,0x4747,{0xa8,0xd1,0x4e,0x2f,0x7b,0xcf,0x95,0x30}}
typedef struct {
 UINT64 Version,Bytes;
 Span Run,Image,Arena;
 UINT64 Fdt,FdtBytes;
 PbamImageBinding Binding;
 PbamGuardEpoch Epoch;
 UINT64 PreparedAt;
} PbamPhoneRamHandoff;

/* Caller supplies stable, accessible HOB bytes in the original SEC arena.
 * Relocated Mu HOB lists are accepted using original-address offsets only. */
EFI_STATUS PbamInspectPhoneRamHandoff(CONST VOID *List,PbamPhoneRamHandoff *Out);
/* Read-only native current-binding and absolute guard-epoch check. */
EFI_STATUS PbamPhoneRamHandoffReady(CONST PbamPhoneRamHandoff *Handoff);
