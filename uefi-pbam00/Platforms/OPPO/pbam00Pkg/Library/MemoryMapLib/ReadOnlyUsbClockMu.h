/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
/* Mu BaseFdtLib string.h maps memset/memcmp to SetMem/CompareMem.
 * Size-optimize ONLY these pure bounded selectors/readers. BoardSec, MMU,
 * timer and native MMIO accessor keep their original optimization flags.
 * This explicit native diagnostic is currently built with GCCNOLTO only. */
#if !defined(__GNUC__) || defined(__clang__)
#error USBCLK diagnostic requires separately reviewed compiler settings
#endif
#pragma GCC push_options
#pragma GCC optimize ("Os")
#include "../../../../../BootShim/ReadOnlyUsbClock.h"
#pragma GCC pop_options
