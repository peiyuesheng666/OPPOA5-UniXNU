#pragma once
#include "NativeImagePayload.h"
/* Call only with the successful publisher's stable plan, after base MMU setup.
 * Map the FAT read-only/XN while keeping all other Image pages unmapped.
 * Failure may follow a partial ArmSetMemoryAttributes update; STOP, no rollback.
 * No ownership, source authenticity, DMA-quiescence or XNU execution claim.
 */
EFI_STATUS PbamMapImagePayload(CONST PbamImagePayloadPlan *Plan);
