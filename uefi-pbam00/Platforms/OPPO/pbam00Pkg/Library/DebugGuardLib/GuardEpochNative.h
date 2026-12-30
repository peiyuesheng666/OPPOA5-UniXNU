/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "GuardEpoch.h"
int PbamGuardEpochClockBeforeMmu(void *context,PbamEpochTick *value);
#ifdef PBAM_DEBUG_GUARD
int PbamArmEpochDebugGuard(const void *dt,unsigned length,const GuardIo *guard);
#endif
int PbamConsumeGuardEpoch(unsigned long original,unsigned bytes,PbamGuardEpoch *out);
