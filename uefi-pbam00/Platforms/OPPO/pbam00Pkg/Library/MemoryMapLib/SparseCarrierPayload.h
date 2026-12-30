/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "BootCarrierHob.h"
/* Unselected experimental producer, NOT a new consumer/mailbox ABI. ResourceDt
 * remains the authoritative PBAM00 resource tree, byte-for-byte unchanged.
 * ConsumerDt is an already allocated, protected, exact writable copy; only its
 * two existing initrd address values change. The standard entry-argument GUID
 * points to ConsumerDt, while gFdtHobGuid continues to point to ResourceDt.
 * Only the explicitly pinned FDT-only upstream RAMdisk is supported, NOT the
 * latest driver's unconditional fixed-mailbox read. This local dual-view board
 * policy is not an upstream endorsement or firmware/default selection.
 *
 * Preconditions: single-threaded pre-DXE SEC, stable identity mappings, no HOB
 * observers, inputs/Out/HOB storage do not alias (apart from the two FDTs living
 * in protected arena allocations). Metadata points to accessible installed
 * header/table bytes at Source.base. Full source copy, initialized prefix,
 * CPU/stack/system-register/AP/DMA lifetime, content/build/run binding and all
 * surviving references MUST independently be established by the caller.
 * No parser/HOB/planning success establishes those facts or phone eligibility.
 *
 * Prepare publishes ONLY a standard entry GUID; source parent stays reserved.
 * Then call unchanged PbamPublishBootCarrierHobs with ORIGINAL ResourceDt and
 * Out.Live/LiveCount; a later-stage failure is terminal, NOT whole-chain rollback.
 * No mapping writer, RAM test/TESTED, head release, guard or XNU operation here.
 */
#define PBAM_PACKED_MAX_CHUNKS 20u
#define PBAM_PACKED_METADATA_MAX (24u + 8u*PBAM_PACKED_MAX_CHUNKS)
typedef struct {
  Span Source;
  UINT64 LogicalBytes;
  Span Residents[PBAM_PACKED_MAX_CHUNKS+1u];
  unsigned Count;
} PbamPackedResidents;
typedef struct {
  PbamPackedResidents Packed;
  Span Live[PBAM_CARRIER_MAX_LIVE];
  unsigned LiveCount;
  PbamCarrierReclaimPlan Reclaim;
  UINT64 ConsumerPhys;
} PbamSparsePayloadPlan;
/* Reads ONLY the exact bounded installed header/table, never chunk bytes/holes.
 * Conservative <=20-chunk profile; rejects overlap/aliases and clears Out on
 * refusal. Does not validate compressed bytes or authenticate the source.
 */
EFI_STATUS PbamReadPackedResidents(CONST VOID *Metadata,UINTN MetadataBytes,
    Span Source,PbamPackedResidents *Out);
EFI_STATUS PbamPrepareSparsePayload(CONST VOID *ResourceDt,UINTN Bytes,
    UINT64 ResourcePhys,VOID *ConsumerDt,UINT64 ConsumerPhys,
    CONST VOID *Metadata,UINTN MetadataBytes,Span Image,Phys InitializedBytes,
    Span Source,CONST Span *Live,unsigned Count,Span Arena,Span Head,
    PbamSparsePayloadPlan *Out);
