#pragma once
/* XNU8792.81.2 producer ABI, opt-in forced include for DarwinBoot only.
 * Verified against Apple's pinned original arm64/boot.h. Does not validate
 * ADT/memory ownership or authorize Boot; no upstream/default layout change. */
#ifdef DARWIN_BOOT_ARGS_H_
#error XNU8792 ABI overlay must precede upstream BootArgs.h
#endif
#define DARWIN_BOOT_ARGS_H_
#include <Base.h>
typedef struct {
 UINT16 Revision;
 UINT16 Version;
 UINT32 Padding;
 UINT64 VirtualBase;
 UINT64 PhysicalBase;
 UINT64 MemorySize;
 UINT64 TopOfKernelData;
 UINT64 Video[6];
 UINT32 MachineType;
 UINT32 TreePadding;
 UINT64 DeviceTree;
 UINT32 DeviceTreeLength;
 CHAR8 CommandLine[608];
 UINT32 FlagsPadding;
 UINT64 BootFlags;
 UINT64 MemorySizeActual;
} DARWIN_BOOT_ARGS;
STATIC_ASSERT(OFFSET_OF(DARWIN_BOOT_ARGS,Video)==0x28,"XNU8792 video ABI");
STATIC_ASSERT(OFFSET_OF(DARWIN_BOOT_ARGS,DeviceTree)==0x60,"XNU8792 tree ABI");
STATIC_ASSERT(OFFSET_OF(DARWIN_BOOT_ARGS,CommandLine)==0x6c,"XNU8792 command ABI");
STATIC_ASSERT(OFFSET_OF(DARWIN_BOOT_ARGS,BootFlags)==0x2d0,"XNU8792 flags ABI");
STATIC_ASSERT(OFFSET_OF(DARWIN_BOOT_ARGS,MemorySizeActual)==0x2d8,"XNU8792 memory ABI");
STATIC_ASSERT(sizeof(DARWIN_BOOT_ARGS)==0x2e0,"XNU8792 boot_args size");
