#include <Protocol/UniXNULoader.h>
#include <PiDxe.h>
#include <Protocol/FirmwareVolume2.h>
#include <Guid/FdtHob.h>
#include <Guid/Fdt.h>
#include <Library/HobLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>

// Publish a persistent, page-aligned copy, not the BootServicesData HOB buffer.
STATIC CONST CHAR8 *Publish (EFI_SYSTEM_TABLE *St) {
  UINT64 Control;
  __asm__ volatile ("mrs %0, sctlr_el1" : "=r" (Control));
  if ((Control & 0x1005) != 0x1005) return "DXE:MMU_OFF\n";
  EFI_BOOT_SERVICES *Bs = St->BootServices;
  EFI_HOB_GUID_TYPE *H = GetFirstGuidHob (&gFdtHobGuid);
  if (!H || GET_GUID_HOB_DATA_SIZE (H) != sizeof (UINT64)) return "DXE:HOB\n";
  UINT32 *Dt = (VOID *)(UINTN)*(UINT64 *)GET_GUID_HOB_DATA (H);
  if (!Dt || Dt[0] != 0xedfe0dd0) return "DXE:MAGIC\n";
  UINTN Bytes = SwapBytes32 (Dt[1]);
  if (Bytes < 40 || Bytes > SIZE_2MB) return "DXE:SIZE\n";
  UINTN Pages = EFI_SIZE_TO_PAGES (Bytes);
  EFI_PHYSICAL_ADDRESS Copy = 0;
  if (EFI_ERROR (Bs->AllocatePages (AllocateAnyPages, EfiACPIReclaimMemory, Pages, &Copy)))
    return "DXE:PAGES\n";
  VOID *Buffer = (VOID *)(UINTN)Copy;
  ZeroMem (Buffer, EFI_PAGES_TO_SIZE (Pages));
  CopyMem (Buffer, Dt, Bytes);
  if (EFI_ERROR (Bs->InstallConfigurationTable (&gFdtTableGuid, Buffer))) {
    Bs->FreePages (Copy, Pages);
    return "DXE:INSTALL\n";
  }
  UINTN I;
  for (I = 0; I < St->NumberOfTableEntries; ++I) {
    EFI_CONFIGURATION_TABLE *T = &St->ConfigurationTable[I];
    if (CompareGuid (&T->VendorGuid, &gFdtTableGuid) && T->VendorTable == Buffer) break;
  }
  if (I == St->NumberOfTableEntries || CompareMem (Buffer, Dt, Bytes)) return "DXE:TABLE\n";
  UINTN N = 0, Key, Stride;
  UINT32 Version;
  if (Bs->GetMemoryMap (&N, NULL, &Key, &Stride, &Version) != EFI_BUFFER_TOO_SMALL ||
      Stride < sizeof (EFI_MEMORY_DESCRIPTOR) || N > SIZE_1MB || Stride > N) return "DXE:QUERY\n";
  N += 8 * Stride;
  EFI_MEMORY_DESCRIPTOR *Map;
  if (EFI_ERROR (Bs->AllocatePool (EfiBootServicesData, N, (VOID **)&Map))) return "DXE:POOL\n";
  BOOLEAN Found = FALSE;
  if (!EFI_ERROR (Bs->GetMemoryMap (&N, Map, &Key, &Stride, &Version)) &&
      Stride >= sizeof (*Map) && N % Stride == 0 && Version == EFI_MEMORY_DESCRIPTOR_VERSION) {
    for (I = 0; I < N; I += Stride) {
      EFI_MEMORY_DESCRIPTOR *D = (VOID *)((UINT8 *)Map + I);
      if (D->Type == EfiACPIReclaimMemory && D->PhysicalStart <= Copy &&
          D->NumberOfPages >= Pages && EFI_SIZE_TO_PAGES (Copy - D->PhysicalStart) <= D->NumberOfPages - Pages)
        Found = TRUE;
    }
  }
  Bs->FreePool (Map);
  return Found ? "DXE:FDT+TABLE+MAP\n" : "DXE:MAP\n";
}

EFI_STATUS InstallExitTimer (EFI_BOOT_SERVICES *Bs);
EFI_STATUS InstallFixture (EFI_BOOT_SERVICES *Bs);
STATIC CONST CHAR8 *Launch (EFI_HANDLE Parent, EFI_BOOT_SERVICES *Bs, UINTN Kind) {
  EFI_GUID Probe = {0xa07015bb, 0xb51c, 0x4ea8, {0xae,0xe2,0x50,0xc7,0x74,0xa8,0xd0,0x76}};
  EFI_GUID Darwin = {0x1b64af87,0x8415,0x4b57,{0x9b,0x16,0x68,0x0d,0x70,0x91,0x3b,0x9f}};
  EFI_GUID Manager = {0x9b665204,0xa133,0x47a2,{0x93,0x96,0x9e,0x2b,0x37,0x0a,0x4e,0x25}};
  EFI_FIRMWARE_VOLUME2_PROTOCOL *Fv;
  EFI_HANDLE Child;
  VOID *Pe = NULL;
  UINTN Bytes = 0;
  UINT32 Auth;
  EFI_STATUS Status = Bs->LocateProtocol (&gEfiFirmwareVolume2ProtocolGuid, NULL, (VOID **)&Fv);
  if (EFI_ERROR (Status)) return "APP:NO_FV\n";
  Status = Fv->ReadSection (Fv, Kind == 2 ? &Darwin : Kind == 1 ? &Manager : &Probe, EFI_SECTION_PE32, 0, &Pe, &Bytes, &Auth);
  if (EFI_ERROR (Status)) return "APP:READ\n";
  if (Auth & EFI_AUTH_STATUS_TEST_FAILED) {
    Bs->FreePool (Pe);
    return "APP:AUTH\n";
  }
  Status = Bs->LoadImage (FALSE, Parent, NULL, Pe, Bytes, &Child);
  Bs->FreePool (Pe);
  if (EFI_ERROR (Status)) return "APP:LOAD\n";
  Status = Bs->StartImage (Child, NULL, NULL);
  if (Status != EFI_SUCCESS) return "APP:START_FAILED\n";
  if (Kind == 2) {
    UNIXNU_LOADER_PROTOCOL *Loader;
    if (EFI_ERROR (Bs->HandleProtocol (Child, &gUniXNULoaderProtocolGuid, (VOID **)&Loader)) ||
        Loader->Revision != UNIXNU_LOADER_REVISION || !Loader->Boot) return "APP:NO_LOADER\n";
    return "APP:DARWINBOOT_V2\n";
  }
  return Kind ? "APP:UNIXNU_RETURNED\n" : "APP:PROBE_OK\n";
}

STATIC VOID EFIAPI OnExit (EFI_EVENT Event, VOID *Context) {
  CONST CHAR8 *Msg = "UEFI:EXIT_BOOT_SERVICES\n";
  while (*Msg) *(volatile UINT32 *)0x09000000 = *Msg++;
}

// QEMU-only completion marker and exit. No PBAM00 MMIO.
EFI_STATUS EFIAPI HandoffMain (EFI_HANDLE Image, EFI_SYSTEM_TABLE *St) {
  CONST CHAR8 *Msg = Publish (St);
  BOOLEAN Ready = AsciiStrCmp (Msg, "DXE:FDT+TABLE+MAP\n") == 0;
  while (*Msg) *(volatile UINT32 *)0x09000000 = *Msg++;
  Msg = Ready ? Launch (Image, St->BootServices, FALSE) : "APP:SKIP\n";
  while (*Msg) *(volatile UINT32 *)0x09000000 = *Msg++;
  if (Ready && !EFI_ERROR (InstallExitTimer (St->BootServices)) && !EFI_ERROR (InstallFixture (St->BootServices))) {
    Msg = Launch (Image, St->BootServices, 2);
    Ready = !AsciiStrCmp (Msg, "APP:DARWINBOOT_V2\n");
    while (*Msg) *(volatile UINT32 *)0x09000000 = *Msg++;
    EFI_EVENT Exit;
    if (Ready) Ready = !EFI_ERROR (St->BootServices->CreateEvent (
      EVT_SIGNAL_EXIT_BOOT_SERVICES, TPL_NOTIFY, OnExit, NULL, &Exit));
    Msg = Ready ? Launch (Image, St->BootServices, 1) : "APP:SKIP\n";
    while (*Msg) *(volatile UINT32 *)0x09000000 = *Msg++;
  }
  __asm__ volatile ("mov w0, #0x84000000\n add w0,w0,#8\n hvc #0" ::: "x0", "memory");
  return EFI_DEVICE_ERROR;
}
