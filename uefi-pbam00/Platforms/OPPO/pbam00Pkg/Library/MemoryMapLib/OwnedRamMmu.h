#pragma once
#include "OwnedRam.h"
/* SEC-only, caller-owned pages; fails closed on preexisting mappings.
 * Mapping failure may leave partial tables: caller must stop, no rollback.
 */
EFI_STATUS PbamMapOwnedRam(CONST PbamOwnedRamPlan *Plan);
