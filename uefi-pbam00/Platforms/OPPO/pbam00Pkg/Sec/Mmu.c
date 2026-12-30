#include <PiPei.h>
#include <Library/ArmLib.h>
#include <Library/ArmMmuLib.h>
#include "QemuLayout.h"

// AT probes translations without dereferencing untrusted or unmapped memory.
STATIC UINT64 Translate (UINTN Va, BOOLEAN Write) {
  UINT64 Par;
  if (Write) {
    __asm__ volatile ("at s1e1w, %0" :: "r" (Va) : "memory");
  } else {
    __asm__ volatile ("at s1e1r, %0" :: "r" (Va) : "memory");
  }
  __asm__ volatile ("isb\n mrs %0, par_el1" : "=r" (Par) :: "memory");
  return Par;
}

STATIC BOOLEAN Identity (UINTN Page, BOOLEAN Writable) {
  UINT64 R = Translate (Page, FALSE);
  UINT64 W = Translate (Page, TRUE);
  return !(R & 1) && (R & 0x0000fffffffff000ULL) == Page &&
         (Writable ? !(W & 1) : (W & 1));
}

// Only call after the DT copy and PHIT are complete. No mapping of the
// original shim, DT, or all of /memory. The UART is virt PL011, not SDM450.
BOOLEAN PbamEnableMmu (UINTN Copy, UINTN Original) {
  if (ArmReadCurrentEL () != AARCH64_EL1 || ArmMmuEnabled () ||
      Copy <= SEC_ARENA_BASE || Copy >= SEC_TOP || (Copy & EFI_PAGE_MASK)) return FALSE;
  ARM_MEMORY_REGION_DESCRIPTOR Regions[] = {
    {0x09000000, 0x09000000, EFI_PAGE_SIZE, ARM_MEMORY_REGION_ATTRIBUTE_DEVICE},
    {SEC_FV_BASE, SEC_FV_BASE, SEC_FV_SIZE, ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK_RO},
    {SEC_ARENA_BASE, SEC_ARENA_BASE, Copy - SEC_ARENA_BASE, ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK},
    {Copy, Copy, SEC_TOP - Copy, ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK_XP},
#if defined(PBAM_WIDE_8792)
    {0x61000000, 0x61000000, SIZE_64MB, ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK_RO},
#elif defined(PBAM_XNU_REPLAY)
    {0x61000000, 0x61000000, SIZE_32MB, ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK_RO},
#endif
    {0, 0, 0, 0}
  };
  VOID *Root;
  UINTN Size;
  if (EFI_ERROR (ArmConfigureMmu (Regions, &Root, &Size)) || !ArmMmuEnabled () ||
      Size == 0 || Size > EFI_PAGE_SIZE || (UINTN)Root < SEC_ARENA_BASE ||
      (UINTN)Root > Copy - EFI_PAGE_SIZE) return FALSE;
  for (UINTN Page = SEC_FV_BASE; Page < SEC_TOP; Page += EFI_PAGE_SIZE)
    if (!Identity (Page, Page >= SEC_ARENA_BASE)) return FALSE;
#ifdef PBAM_WIDE_8792
  for (UINTN Page = 0x61000000; Page < 0x65000000; Page += EFI_PAGE_SIZE)
    if (!Identity (Page, FALSE)) return FALSE;
  if (!(Translate (0x65000000, FALSE) & 1)) return FALSE;
#endif
  CONST UINTN Absent[] = {0, 0x09001000, 0x42000000, 0x46000000, Original,
    SEC_FV_BASE - EFI_PAGE_SIZE, SEC_TOP, 0x90001000, 0x91400000};
  for (UINTN I = 0; I < ARRAY_SIZE (Absent); ++I)
    if (!(Translate (Absent[I], FALSE) & 1)) return FALSE;
  return Identity (0x09000000, TRUE);
}
