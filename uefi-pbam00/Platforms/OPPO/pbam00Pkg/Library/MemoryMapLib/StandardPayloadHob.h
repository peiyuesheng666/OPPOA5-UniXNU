#pragma once
#include <PiPei.h>
#include "StandardPayload.h"
/* Offline integration until loader ownership, MMU mapping and historical
 * upstream driver selection are qualified. Not called from BoardSec yet.
 * dt is an already copied/stable FDT protected by an existing allocation HOB.
 * Payload must be outside the entire PHIT arena and all resource/allocation
 * HOBs. This producer NEVER imports more allocatable RAM or changes PHIT top.
 */
EFI_STATUS PbamPublishStandardPayload(const VOID *dt,UINTN length,UINT64 fdt_phys,
    Span owned,const Span *live,unsigned count,PbamPayloadPlan *out);
