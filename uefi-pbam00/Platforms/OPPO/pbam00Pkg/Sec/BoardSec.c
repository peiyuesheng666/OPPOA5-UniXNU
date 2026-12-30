#include <PiPei.h>
#include <Pi/PiFirmwareVolume.h>
#include <Guid/FdtHob.h>
#include <Library/BaseLib.h>
#include <Library/ArmLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Library/PrePiLib.h>
#include <Library/PrePiHobListPointerLib.h>
#include "BoardLayout.h"
#ifdef PBAM_NATIVE_SCANOUT32
#include "SecDtbVerify.h"
#define SEC_DTB_MISMATCH(a,b,n) (!PbamSecDtbEqual((a),(b),(n)))
#else
#define SEC_DTB_MISMATCH(a,b,n) CompareMem((a),(b),(n))
#endif
#ifdef PBAM_SPLASH_HANDOFF
#include "SplashHandoff.h"
#endif
#ifdef PBAM_PSTORE_JOURNAL
#include "BoardJournal.h"
#endif
#if defined(PBAM_SEC_PSTORE) && !defined(PBAM_PSTORE_JOURNAL)
#include "DebugPstoreRecord.h"
/* Consume only the run-bound descriptor published by the validated Shim.
 * Called before MMU setup: no mapping of arbitrary physical memory. This
 * descriptor is not a substitute for Shim ownership/FDT validation. */
__attribute__((noinline)) STATIC VOID SecInputPstore (UINTN Dt, UINTN Bytes) {
  volatile unsigned *Log=(volatile unsigned *)(UINTN)BOARD_LOG;
  UINTN Base=Log[10], Zones=Log[12];
  if (Log[14]!=0x41355031 || Log[11]!=(unsigned)~Base ||
      Log[13]!=(unsigned)~Zones || !Log[6] || Log[7]!=~Log[6] ||
      Log[5]!=0x41354631 || !Base || (Base&4095) || Zones<4 || Zones>8 ||
      Base+0x100000<=Base || Base+0x100000>0x100000000ULL ||
      !(SEC_TOP<=Base || SEC_FV_BASE>=Base+0x100000) ||
      !(Dt+Bytes<=Base || Dt>=Base+0x100000)) return;
  (VOID)debug_record_next((volatile unsigned *)Base,(unsigned)Zones,
                         (const volatile unsigned char *)Log);
}
#endif

#if defined(PBAM_NATIVE_SCANOUT32) && defined(PBAM_PSTORE_JOURNAL)
/* Failure-only bounded journal evidence, not exception recovery. The existing
 * descriptor + writable-identity/Device checks still gate every append. */
__attribute__((noinline)) STATIC CONST CHAR8 *SecDiagnosticFailure(unsigned Reason,CONST CHAR8 *Text) {
  if(Reason>=1 && Reason<=5) {
    BoardStage(5,0x41354500u+Reason);
    BoardJournalEmit();
  }
  return Text;
}
#define SEC_REFUSE(reason,text) SecDiagnosticFailure((reason),(text))
#else
#define SEC_REFUSE(reason,text) (text)
#endif

BOOLEAN PbamEnableMmu (UINTN Copy, UINTN Original);
#ifdef PBAM_IMAGE_RESERVE
BOOLEAN PbamReserveBoundNativeImage(UINTN Copy,UINTN Original,UINTN Bytes);
#endif
// Requires bootloader-initialized RAM and an independent reset path.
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
  BoardStage (0, 0x41355331);
#ifdef PBAM_PSTORE_JOURNAL
  BoardJournalEmit();
#elif defined(PBAM_SEC_PSTORE)
  SecInputPstore (Dt, Bytes);
#endif
  UINTN Pages = EFI_SIZE_TO_PAGES (Bytes);
  UINTN Stack = SEC_TOP - SEC_STACK_SIZE;
  UINT64 Copy = Stack - EFI_PAGES_TO_SIZE (Pages);
  CopyMem ((VOID *)(UINTN)Copy, (VOID *)Dt, Bytes);
#if defined(PBAM_NATIVE_SCANOUT32) && defined(PBAM_PSTORE_JOURNAL)
  /* Uses the only spare success row: native success becomes exactly50/50.
   * Copy completed, not compared yet; no HOB success implied. */
  BoardStage(5,0x41354350u);
  BoardJournalEmit();
  BoardStage(5,0x41354631u);
#endif
  EFI_HOB_HANDOFF_INFO_TABLE *Hit = HobConstructor (
    (VOID *)SEC_ARENA_BASE, SEC_ARENA_SIZE, (VOID *)SEC_ARENA_BASE, (VOID *)(UINTN)Copy);
  if (EFI_ERROR (PrePeiSetHobList (Hit)) || GetHobList () != Hit) return SEC_REFUSE(1,"SEC:PHIT\n");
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
#if defined(PBAM_NATIVE_SCANOUT32) && defined(PBAM_PSTORE_JOURNAL)
  /* Constructor/PHIT/basic HOB calls returned, not final consistency proof. */
  BoardStage(5,0x41354832u);
  BoardJournalEmit();
  BoardStage(5,0x41354631u);
#endif
#ifdef PBAM_SPLASH_HANDOFF
  PbamSplashPlan Splash;
  if(Dt>MAX_UINT32 || !PbamSplashRead((volatile unsigned *)(UINTN)BOARD_LOG,
    EFI_PAGE_SIZE/sizeof(unsigned),(unsigned)Dt,(unsigned)Bytes,&Splash))return SEC_REFUSE(2,"SEC:SPLASH_HANDOFF\n");
  // Preserve the scanout buffer as reserved memory, NOT a free allocator arena.
  BuildResourceDescriptorHob(EFI_RESOURCE_MEMORY_RESERVED,
    EFI_RESOURCE_ATTRIBUTE_PRESENT|EFI_RESOURCE_ATTRIBUTE_INITIALIZED|EFI_RESOURCE_ATTRIBUTE_UNCACHEABLE,
    Splash.base,Splash.mapped_bytes);
  BuildMemoryAllocationHob(Splash.base,Splash.mapped_bytes,EfiReservedMemoryType);
#endif
  EFI_HOB_GUID_TYPE *Guid = GetFirstGuidHob (&gFdtHobGuid);
  EFI_HOB_RESOURCE_DESCRIPTOR *Ram = GetFirstHob (EFI_HOB_TYPE_RESOURCE_DESCRIPTOR);
  EFI_HOB_FIRMWARE_VOLUME *Volume = GetFirstHob (EFI_HOB_TYPE_FV);
  EFI_HOB_CPU *Cpu = GetFirstHob (EFI_HOB_TYPE_CPU);
  EFI_HOB_MEMORY_ALLOCATION *StackHob = GetFirstHob (EFI_HOB_TYPE_MEMORY_ALLOCATION);
  if (!StackHob || StackHob->AllocDescriptor.MemoryBaseAddress != Stack ||
      StackHob->AllocDescriptor.MemoryLength != SEC_STACK_SIZE) return SEC_REFUSE(3,"SEC:STACK_HOB\n");
  EFI_HOB_MEMORY_ALLOCATION *DtbHob = GetNextHob (EFI_HOB_TYPE_MEMORY_ALLOCATION, GET_NEXT_HOB (StackHob));
#if defined(PBAM_NATIVE_SCANOUT32) && defined(PBAM_PSTORE_JOURNAL)
  /* Splash checks/reservation and lookups returned; CompareMem not confirmed. */
  BoardStage(5,0x41354833u);
  BoardJournalEmit();
  BoardStage(5,0x41354631u);
#endif
  if (!DtbHob || DtbHob->AllocDescriptor.MemoryBaseAddress != Copy ||
      DtbHob->AllocDescriptor.MemoryLength != Stack - Copy ||
      !Volume || Volume->BaseAddress != SEC_FV_BASE || Volume->Length != SEC_FV_SIZE ||
      !Cpu || Cpu->SizeOfMemorySpace != ArmGetPhysicalAddressBits () ||
      !Guid || GET_GUID_HOB_DATA_SIZE (Guid) != sizeof Copy ||
      *(UINT64 *)GET_GUID_HOB_DATA (Guid) != Copy || SEC_DTB_MISMATCH ((VOID *)(UINTN)Copy, (VOID *)Dt, Bytes) ||
      !Ram || Ram->PhysicalStart != SEC_ARENA_BASE || Ram->ResourceLength != SEC_ARENA_SIZE ||
      Hit->EfiFreeMemoryTop != Copy || Hit->EfiFreeMemoryBottom >= Copy ||
      Hit->EfiFreeMemoryBottom != Hit->EfiEndOfHobList + sizeof (EFI_HOB_GENERIC_HEADER) ||
      ((EFI_HOB_GENERIC_HEADER *)(UINTN)Hit->EfiEndOfHobList)->HobType != EFI_HOB_TYPE_END_OF_HOB_LIST)
    return SEC_REFUSE(4,"SEC:HOB_INVALID\n");
#ifdef PBAM_PSTORE_JOURNAL
  BoardStage(5,0x41354831); /* HOB checks complete, MMU not yet invoked. */
  BoardJournalEmit();
  BoardStage(5,0x41354631);
#endif
#ifdef PBAM_IMAGE_RESERVE
  /* Original HOB/FDT checks precede the new reservation; no arena expansion. */
  if (!PbamReserveBoundNativeImage((UINTN)Copy,Dt,Bytes)) return "SEC:IMAGE_RESERVE\n";
#endif
  if (!PbamEnableMmu ((UINTN)Copy, Dt)) return SEC_REFUSE(5,"SEC:MMU_FAILED\n");
  BoardStage (1, 0x41355332);
#ifdef PBAM_PSTORE_JOURNAL
  BoardJournalEmit();
#endif
  LoadDxeCoreFromFv (NULL, 0);
  return "SEC:DXE_LOAD_FAILED\n";
}
