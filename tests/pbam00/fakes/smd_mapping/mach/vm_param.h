// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>
using vm_offset_t=uintptr_t;using vm_size_t=uintptr_t;
extern size_t smdMappingPageMask;
#define PAGE_MASK smdMappingPageMask
