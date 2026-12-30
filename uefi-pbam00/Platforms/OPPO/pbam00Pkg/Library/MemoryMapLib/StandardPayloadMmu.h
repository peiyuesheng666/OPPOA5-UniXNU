#pragma once
#include <PiPei.h>
#include "StandardPayload.h"
/* Call only with the exact plan from successful PbamPublishStandardPayload,
 * after the base SEC MMU is enabled. This does NOT establish physical ownership.
 * Requires an unmapped page on both sides; does not import allocatable RAM.
 */
EFI_STATUS PbamMapStandardPayload(CONST PbamPayloadPlan *Plan);
