/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <Uefi.h>
#include "../../Library/MemoryMapLib/PhoneBootRamHandoff.h"
/* One attempt including all refusals. A failure after FreePages means abort
 * the boot, not rollback/retry. Never clears XP or programs the guard. */
EFI_STATUS PbamReleasePhoneBootRam(UINT64 *ReleasedBytes);
