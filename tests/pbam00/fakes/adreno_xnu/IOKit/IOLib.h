// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <strings.h>
#include "IOBufferMemoryDescriptor.h"
IOReturn IOFlushProcessorCache(task_t, IOVirtualAddress, IOByteCount);
