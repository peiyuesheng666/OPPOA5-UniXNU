#pragma once
#include <Uefi.h>
#include "StandardPayload.h"
#include "NativeImageSource.h"
/* Board-local raw Image container, NOT an upstream protocol or owner proof.
 * Consumer handoff is the upstream UINT64 FDT pointer GUID. The Image must
 * already have exactly one complete reserved resource/allocation HOB pair.
 * Caller has independently validated Image origin/lifetime and prepared a
 * mapped, stable FDT copy with initrd pointing to the installed FAT below.
 * Live includes the original Android initrd and ALL other firmware/DMA owners;
 * the Image prefix/suffix are added here, never silently removed from Live.
 * No source bytes are dereferenced. No allocator RAM or mappings are added.
 * Accessible arena and inputs are trusted, stable, non-aliasing, single-threaded.
 */
#define PBAM_IMAGE_PAYLOAD_RVA 0x2000ULL
#define PBAM_IMAGE_PAYLOAD_BYTES 0x1000000ULL
typedef struct {
  PbamPayloadPlan payload;
  Span image;
  Span arena;
} PbamImagePayloadPlan;
/* Only adds the standard entry-argument GUID HOB. It reuses, not duplicates or
 * splits, the existing whole-Image reservation. Refusal leaves HOB/FDT/source
 * unchanged and clears Out. This does not install/verify FAT or load XNU.
 */
EFI_STATUS PbamPublishImagePayload(CONST VOID *Dt,UINTN Length,UINT64 FdtPhys,
    Span Image,CONST Span *Live,unsigned Count,Span Arena,PbamImagePayloadPlan *Out);
/* Recheck exact HOB provenance/geometry for the subsequent mapping step.
 * This reads only the already mapped, caller-owned arena, not source/FDT bytes.
 * It does not prove physical RAM/DMA ownership or guarantee MMIO access.
 */
EFI_STATUS PbamValidateImagePayloadHobs(CONST PbamImagePayloadPlan *Plan);
