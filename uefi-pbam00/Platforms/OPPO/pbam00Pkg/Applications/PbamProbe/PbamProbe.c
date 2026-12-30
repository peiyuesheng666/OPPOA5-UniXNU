#include <Uefi.h>
#include <Guid/Fdt.h>
#include <Library/BaseMemoryLib.h>
#include <Library/PrintLib.h>

#ifdef PBAM_NATIVE_SCANOUT32
#ifdef PBAM_UPSTREAM_TEXT_PROBE
#include "UpstreamTextProbe.h"
#else
#include "NativeGopProbe.h"
#endif
#endif
// No attempt to dereference the platform DTB. Native DEBUG additionally tests
// the real published GOP via write-only Fill, never pixel readback.
EFI_STATUS EFIAPI UefiMain (EFI_HANDLE Image, EFI_SYSTEM_TABLE *St) {
  (VOID)Image;
  UINTN Bytes = 0, Key, Step, I;
  UINT32 Version;
  EFI_STATUS Status;
  CHAR16 Line[128];
  BOOLEAN Fdt = FALSE;
  for (I = 0; I < St->NumberOfTableEntries; ++I) {
    EFI_CONFIGURATION_TABLE *Table = &St->ConfigurationTable[I];
    if (CompareGuid (&Table->VendorGuid, &gFdtTableGuid) && Table->VendorTable != NULL)
      Fdt = TRUE;
  }
  Status = St->BootServices->GetMemoryMap (&Bytes, NULL, &Key, &Step, &Version);
  if (Status != EFI_BUFFER_TOO_SMALL || Bytes == 0 || Step < sizeof (EFI_MEMORY_DESCRIPTOR))
    return EFI_DEVICE_ERROR;
#ifdef PBAM_NATIVE_SCANOUT32
  if(!Fdt)return EFI_NOT_FOUND;
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop=NULL;
  Status=St->BootServices->LocateProtocol(&gEfiGraphicsOutputProtocolGuid,NULL,(VOID **)&Gop);
  if(EFI_ERROR(Status))return Status;
#ifdef PBAM_UPSTREAM_TEXT_PROBE
  return PbamProbeUpstreamText(Gop);
#else
  Status=PbamProbeNativeGop(Gop);
#endif
  if(EFI_ERROR(Status))return Status;
#endif
  // Headless DXE: success requires the configuration table and map query.
  if (St->ConOut == NULL) return Fdt ? EFI_SUCCESS : EFI_NOT_FOUND;
  UnicodeSPrint (Line, sizeof (Line), L"PBAM_PROBE map_bytes=%Lu stride=%Lu fdt_table=%u\r\n",
                 (UINT64)Bytes, (UINT64)Step, (UINT32)Fdt);
  return St->ConOut->OutputString (St->ConOut, Line);
}
