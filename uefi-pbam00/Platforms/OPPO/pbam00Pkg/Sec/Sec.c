#include <PiPei.h>
#include <Pi/PiFirmwareVolume.h>
#include <Guid/FdtHob.h>
#include <Library/BaseLib.h>
#include <Library/ArmLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Library/PrePiLib.h>
#include <Library/PrePiHobListPointerLib.h>
#include "QemuLayout.h"

BOOLEAN PbamEnableMmu (UINTN Copy, UINTN Original);
// Diagnostic SEC for the QEMU-only FD. No device address defaults.
CONST CHAR8 *PbamSecMain (UINTN Dt, UINTN X1, UINTN X2, UINTN X3, UINTN Sp, UINTN Pc) {
  CONST EFI_FIRMWARE_VOLUME_HEADER *Fv = (VOID *)SEC_FV_BASE;
  CONST UINT16 *Words = (CONST UINT16 *)(UINTN)Fv;
  UINT16 Sum = 0;
  UINTN I;
  if (Pc < (UINTN)Fv || Pc >= (UINTN)Fv + SEC_FV_SIZE || Sp != SEC_TOP || X1 || X2 || X3)
    return "SEC:ABI\n";
  if (Fv->Signature != EFI_FVH_SIGNATURE || Fv->FvLength != SEC_FV_SIZE ||
      Fv->HeaderLength < sizeof (*Fv) || Fv->HeaderLength > 4096 || (Fv->HeaderLength & 1))
    return "SEC:FV\n";
  for (I = 0; I < Fv->HeaderLength / 2; ++I) Sum = (UINT16)(Sum + Words[I]);
  if (Sum != 0) return "SEC:CHECKSUM\n";
  if (!Dt || (Dt & 7) || *(CONST UINT32 *)Dt != 0xedfe0dd0) return "SEC:FDT\n";
  // Only the bounded, validated workspace is available to the allocator.
  UINTN Bytes = SwapBytes32 (((CONST UINT32 *)Dt)[1]);
  if (Bytes < 40 || Bytes > SIZE_2MB) return "SEC:SIZE\n";
  UINTN Pages = EFI_SIZE_TO_PAGES (Bytes);
  UINTN Stack = SEC_TOP - SEC_STACK_SIZE;
  UINT64 Copy = Stack - EFI_PAGES_TO_SIZE (Pages);
  CopyMem ((VOID *)(UINTN)Copy, (VOID *)Dt, Bytes);
  EFI_HOB_HANDOFF_INFO_TABLE *Hit = HobConstructor (
    (VOID *)SEC_ARENA_BASE, SEC_ARENA_SIZE, (VOID *)SEC_ARENA_BASE, (VOID *)(UINTN)Copy);
  if (EFI_ERROR (PrePeiSetHobList (Hit)) || GetHobList () != Hit) return "SEC:PHIT\n";
  BuildResourceDescriptorHob (EFI_RESOURCE_SYSTEM_MEMORY,
    EFI_RESOURCE_ATTRIBUTE_PRESENT | EFI_RESOURCE_ATTRIBUTE_INITIALIZED |
    EFI_RESOURCE_ATTRIBUTE_TESTED | EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE,
    SEC_ARENA_BASE, SEC_ARENA_SIZE);
  BuildStackHob (Stack, SEC_STACK_SIZE);
  BuildMemoryAllocationHob (Copy, EFI_PAGES_TO_SIZE (Pages), EfiBootServicesData);
  BuildResourceDescriptorHob (EFI_RESOURCE_FIRMWARE_DEVICE, EFI_RESOURCE_ATTRIBUTE_PRESENT | EFI_RESOURCE_ATTRIBUTE_INITIALIZED | EFI_RESOURCE_ATTRIBUTE_UNCACHEABLE, SEC_FV_BASE, SEC_FV_SIZE);
  BuildFvHob (SEC_FV_BASE, SEC_FV_SIZE);
  BuildCpuHob (ArmGetPhysicalAddressBits (), 16);
  BuildGuidDataHob (&gFdtHobGuid, &Copy, sizeof Copy);
  EFI_HOB_GUID_TYPE *Guid = GetFirstGuidHob (&gFdtHobGuid);
  EFI_HOB_RESOURCE_DESCRIPTOR *Ram = GetFirstHob (EFI_HOB_TYPE_RESOURCE_DESCRIPTOR);
  EFI_HOB_FIRMWARE_VOLUME *Volume = GetFirstHob (EFI_HOB_TYPE_FV);
  EFI_HOB_CPU *Cpu = GetFirstHob (EFI_HOB_TYPE_CPU);
  EFI_HOB_MEMORY_ALLOCATION *StackHob = GetFirstHob (EFI_HOB_TYPE_MEMORY_ALLOCATION);
  if (!StackHob || StackHob->AllocDescriptor.MemoryBaseAddress != Stack ||
      StackHob->AllocDescriptor.MemoryLength != SEC_STACK_SIZE) return "SEC:STACK_HOB\n";
  EFI_HOB_MEMORY_ALLOCATION *DtbHob = GetNextHob (EFI_HOB_TYPE_MEMORY_ALLOCATION, GET_NEXT_HOB (StackHob));
  if (!DtbHob || DtbHob->AllocDescriptor.MemoryBaseAddress != Copy ||
      DtbHob->AllocDescriptor.MemoryLength != Stack - Copy ||
      !Volume || Volume->BaseAddress != SEC_FV_BASE || Volume->Length != SEC_FV_SIZE ||
      !Cpu || Cpu->SizeOfMemorySpace != ArmGetPhysicalAddressBits () ||
      !Guid || GET_GUID_HOB_DATA_SIZE (Guid) != sizeof Copy ||
      *(UINT64 *)GET_GUID_HOB_DATA (Guid) != Copy || CompareMem ((VOID *)(UINTN)Copy, (VOID *)Dt, Bytes) ||
      !Ram || Ram->PhysicalStart != SEC_ARENA_BASE || Ram->ResourceLength != SEC_ARENA_SIZE ||
      Hit->EfiFreeMemoryTop != Copy || Hit->EfiFreeMemoryBottom >= Copy ||
      Hit->EfiFreeMemoryBottom != Hit->EfiEndOfHobList + sizeof (EFI_HOB_GENERIC_HEADER) ||
      ((EFI_HOB_GENERIC_HEADER *)(UINTN)Hit->EfiEndOfHobList)->HobType != EFI_HOB_TYPE_END_OF_HOB_LIST)
    return "SEC:HOB_INVALID\n";
  if (!PbamEnableMmu ((UINTN)Copy, Dt)) return "SEC:MMU_FAILED\n";
  CONST CHAR8 *Msg = "SEC:FV+ABI+FDT+HOB+MMU\n";
  while (*Msg) *(volatile UINT32 *)0x09000000 = *Msg++;
  LoadDxeCoreFromFv (NULL, 0);
  return "SEC:DXE_LOAD_FAILED\n";
}
