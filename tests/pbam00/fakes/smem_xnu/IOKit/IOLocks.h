// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
using IOInterruptState=bool;
struct IOSimpleLock { bool held=false; };
bool ml_set_interrupts_enabled(bool);
bool IOSimpleLockTryLock(IOSimpleLock *);
void IOSimpleLockUnlockEnableInterrupt(IOSimpleLock *,IOInterruptState);
