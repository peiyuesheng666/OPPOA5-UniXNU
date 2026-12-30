#pragma once
#include "NativeImageRun.h"
#include "NativeImagePayload.h"
/* Local board adapter, not a new upstream ABI or source authentication.
 * Called only after BoardSec's exact DT-copy checks and complete native Image
 * reservation. The independently generated expectation is shared with Shim.
 * Dt is a writable, stable, protected COPY at FdtPhys, with Bytes readable;
 * Original is the original input FDT address, not dereferenced here.
 * Log is the accessible, stable 4KiB BOARD_LOG page. Arena/live and ALL DMA
 * owner lifetimes are caller guarantees, NOT established by this interface.
 * No source Image/partition reads, mappings, RAM grants, guard or MMIO effects.
 * Inputs, Out and HOBs must not alias except the documented protected DT copy.
 */
EFI_STATUS PbamPublishRunBoundPayload(VOID *Dt,UINTN Bytes,UINT64 FdtPhys,
    UINT64 Original,UINT64 Slot,CONST volatile unsigned *Log,
    CONST PbamImageBuild *Expected,CONST Span *Live,unsigned Count,Span Arena,
    PbamImagePayloadPlan *Out);
/* On ordinary refusal, restore both original initrd properties, leave HOBs
 * untouched, and zero Out. On success, keep the entire original Image reserved
 * and add only the documented upstream FDT-pointer GUID HOB. Original Android
 * initrd, original DT and diagnostic Slot are always added to the live list.
 * Success does NOT verify an installed FAT, content origin, DMA quiescence,
 * XNU bootability or caller ownership. No safety recovery from bus faults.
 */
