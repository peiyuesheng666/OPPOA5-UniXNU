#pragma once
#include <PiPei.h>
#include "NativeImageSource.h"
/* LOCAL, unselected board integration helper; NOT an upstream protocol.
 * Reserve the complete observed Image with standard resource/allocation HOBs.
 * Revalidates the source plan using the CURRENT stable FDT and ALL other live
 * spans. The Shim already inside Image must not be repeated in other_live.
 *
 * hob_arena is a caller-trusted, mapped, writable, page-aligned PHIT arena,
 * not a range derived from an untrusted HOB. GetHobList() must equal its base.
 * FDT must have a matching GUID HOB and protective allocation HOB. All input,
 * output and HOB memory must remain stable and must not alias each other
 * (except dt may reside in the protected area inside hob_arena).
 *
 * Success emits ONLY a reserved resource + EfiReservedMemoryType allocation.
 * No source dereference, public GUID, RAM import, mapping or ownership grant.
 * Does NOT establish loaded payload contents, loader/DMA quiescence, physical
 * ownership, source lifetime or allocator compliance beyond these HOB bytes.
 * A pre-existing exact pair returns ALREADY_STARTED, regardless of publisher;
 * a partial/conflicting pair is refused. No HOB mutation on normal refusal.
 * Bounded to 1MiB HOB bytes; assumes single-threaded PrePi execution.
 */
EFI_STATUS PbamReserveNativeImage(const VOID *dt,UINTN length,UINT64 fdt_phys,
    const PbamNativeImageObservation *observed,const Span *other_live,unsigned count,
    Span hob_arena,PbamNativeImagePlan *out);
