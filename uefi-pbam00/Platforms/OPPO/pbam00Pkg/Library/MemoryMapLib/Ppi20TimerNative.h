/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "Ppi20TimerArch.h"
/* Explicit DEBUG native backend, not a standalone bootable driver.
 * Caller must use the guarded owned-SEC image and bind a new reviewed test
 * journal/profile before ever calling on hardware. Single-use; no retry.
 * Preparation establishes actual FDT/HOB/MMU/CPU bounds and opens the owned
 * service/PI wrapper with real MMIO and original CpuArch registration.
 * Prepare deliberately does NOT publish ANY protocol, enable CPU IRQ, change
 * CpuDxe shadow policy, or claim EBS-safe lifetime. Failure leaves I masked;
 * caller must stop under the original test guard, not continue to DXE/XNU.
 * BS-only backend: no post-EBS cleanup is provided. Its hook/map/code memory
 * must stay reserved until a separately reviewed successful-EBS handoff.
 */
EFI_STATUS PbamTimerNativePrepare(EFI_SYSTEM_TABLE *,PbamTimerArch **);
/* Separate explicit installer: requires the reviewed board CpuDxe variant.
 * Publishes real TimerArch first, then the LOCAL typed readiness handshake.
 * Does not publish HardwareInterrupt. Any post-prepare fault traps under the
 * unchanged external test guard; no uncertain protocol publication retry. */
EFI_STATUS PbamTimerNativeInstall(EFI_SYSTEM_TABLE *);
