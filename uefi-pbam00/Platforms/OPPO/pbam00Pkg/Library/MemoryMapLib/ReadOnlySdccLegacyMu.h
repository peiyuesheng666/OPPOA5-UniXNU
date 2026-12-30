/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
/* Mu BaseFdtLib string.h already maps memset/memcmp/strlen to SetMem/CompareMem/AsciiStrLen.
 * Keep reviewed selector bytes unchanged; no hosted libc or macro override. */
#include "../../../../../BootShim/ReadOnlySdccLegacy.h"
