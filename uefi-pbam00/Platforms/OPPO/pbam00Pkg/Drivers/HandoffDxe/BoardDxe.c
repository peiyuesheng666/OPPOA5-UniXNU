#ifdef PBAM_DARWIN_STAGE
#include <Protocol/UniXNULoader.h>
#include <Protocol/SimpleFileSystem.h>
#endif
#include "../../Sec/BoardLayout.h"
#ifdef PBAM_PSTORE_JOURNAL
#include "../../Sec/BoardJournal.h"
#endif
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

STATIC CONST CHAR8 *Launch (EFI_HANDLE Parent, EFI_BOOT_SERVICES *Bs, BOOLEAN DarwinStage) {
  EFI_GUID Probe = {0xa07015bb, 0xb51c, 0x4ea8, {0xae,0xe2,0x50,0xc7,0x74,0xa8,0xd0,0x76}};
  EFI_GUID Darwin = {0x1b64af87,0x8415,0x4b57,{0x9b,0x16,0x68,0x0d,0x70,0x91,0x3b,0x9f}};
  EFI_FIRMWARE_VOLUME2_PROTOCOL *Fv;
  EFI_HANDLE Child;
  VOID *Pe = NULL;
  UINTN Bytes = 0;
  UINT32 Auth;
  EFI_STATUS Status = Bs->LocateProtocol (&gEfiFirmwareVolume2ProtocolGuid, NULL, (VOID **)&Fv);
  if (EFI_ERROR (Status)) return "APP:NO_FV\n";
  Status = Fv->ReadSection (Fv, DarwinStage ? &Darwin : &Probe, EFI_SECTION_PE32, 0, &Pe, &Bytes, &Auth);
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
#ifdef PBAM_DARWIN_STAGE
  if (DarwinStage) {
    UNIXNU_LOADER_PROTOCOL *Loader = NULL;
    Status = Bs->HandleProtocol (Child, &gUniXNULoaderProtocolGuid, (VOID **)&Loader);
    if (EFI_ERROR (Status) || Loader == NULL ||
        Loader->Revision != UNIXNU_LOADER_REVISION || Loader->Boot == NULL) {
      return "APP:NO_LOADER\n";
    }
    return "APP:DARWINBOOT_V2\n";
  }
#endif
  return "APP:PROBE_OK\n";
}
#ifdef PBAM_DARWIN_STAGE
#ifdef PBAM_EMBEDDED_XNU
#include "ExpectedAdt.h"
#include "../../Library/ReadOnlyVolumeLib/ReadOnlyVolume.h"
// Compare the actual FV read against the generated PBAM00 tree. This is a
// consistency check, not authentication or a complete XNU memory map.
STATIC PBAM_RO_VOLUME *mRetainedOfflineVolume;
STATIC VOID *mRetainedOfflineKernel,*mRetainedOfflineTree;
STATIC EFI_STATUS CheckAdtAndWindow (EFI_BOOT_SERVICES *Bs, EFI_FIRMWARE_VOLUME2_PROTOCOL *Fv,
                                    VOID *Kernel,UINTN KernelSize,BOOLEAN *RetainKernel);
// Try the pinned kernel's 2 MiB congruence while its RAW buffer is still
// resident. No memory contents are changed and no kernel code is called.
STATIC EFI_STATUS TrialWindow (EFI_BOOT_SERVICES *Bs) {
  CONST UINT64 Alignment = 0x200000;
  CONST UINT64 Window = 0x10000000;
  CONST UINT64 Offset = 0x4000; // pinned 8792 minimum segment VA modulo Alignment
  UINT64 Base = ((UINT64)SEC_ARENA_BASE + Alignment - 1) & ~(Alignment - 1);
  for (; Base + Offset + Window <= (UINT64)SEC_TOP; Base += Alignment) {
    EFI_PHYSICAL_ADDRESS Address = Base + Offset;
    EFI_STATUS Status = Bs->AllocatePages (AllocateAddress, EfiLoaderCode,
                                           EFI_SIZE_TO_PAGES (Window), &Address);
    if (Status == EFI_NOT_FOUND || Status == EFI_OUT_OF_RESOURCES) continue;
    if (EFI_ERROR (Status)) return Status;
    return Bs->FreePages (Address, EFI_SIZE_TO_PAGES (Window));
  }
  return EFI_OUT_OF_RESOURCES;
}
STATIC EFI_STATUS CheckAdtAndWindow (EFI_BOOT_SERVICES *Bs, EFI_FIRMWARE_VOLUME2_PROTOCOL *Fv,
                                    VOID *Kernel,UINTN KernelSize,BOOLEAN *RetainKernel) {
  *RetainKernel=FALSE;
  if (mRetainedOfflineVolume) return EFI_ALREADY_STARTED;
  EFI_GUID Id = {0x72d81f4b,0x978d,0x44d8,{0xb0,0xe0,0xe3,0x8f,0xea,0xc1,0x34,0xd2}};
  VOID *Tree = NULL;
  UINTN Size = 0;
  UINT32 Auth = 0;
  EFI_STATUS Status = Fv->ReadSection (Fv, &Id, EFI_SECTION_RAW, 0, &Tree, &Size, &Auth);
  if (EFI_ERROR (Status)) return Status;
  if (!Tree) return EFI_LOAD_ERROR;
  if (Auth & EFI_AUTH_STATUS_TEST_FAILED) {
    Status = EFI_SECURITY_VIOLATION;
  } else if (Size != sizeof ExpectedAdt || CompareMem (Tree, ExpectedAdt, Size)) {
    Status = EFI_COMPROMISED_DATA;
  } else {
    BoardStage (9, 0x41354144);
    /* Explicit immutable FV buffers, NOT arbitrary discovered storage.
     * The .adt here remains PARTIAL; readback does not authorize Boot. */
    PBAM_RO_ENTRY Entries[]={{L"\\EFI\\UniXNU\\kernel.macho",Kernel,KernelSize},
                            {L"\\EFI\\UniXNU\\kernel.macho.adt",Tree,Size}};
    PBAM_RO_VOLUME *Volume=NULL;
    EFI_HANDLE Owned=NULL;
    Status=PbamRoCreate(Entries,2,&Volume);
    if (!EFI_ERROR(Status)) {
      Status=PbamRoInstall(Volume,Bs,&Owned);
      if (!EFI_ERROR(Status)) {
        EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Published=NULL;
        Status=Bs->HandleProtocol(Owned,&gEfiSimpleFileSystemProtocolGuid,(VOID **)&Published);
        if (!EFI_ERROR(Status) && Published!=PbamRoProtocol(Volume)) Status=EFI_COMPROMISED_DATA;
        if (!EFI_ERROR(Status)) Status=PbamRoVerifyFile(Published,Entries[0].Path,Kernel,KernelSize);
        if (!EFI_ERROR(Status)) Status=PbamRoVerifyFile(Published,Entries[1].Path,Tree,Size);
        EFI_STATUS Cleanup=PbamRoUninstall(Volume);
        if (EFI_ERROR(Cleanup)) {
          /* An installed interface must NEVER reference freed FV buffers. */
          mRetainedOfflineVolume=Volume;mRetainedOfflineKernel=Kernel;mRetainedOfflineTree=Tree;
          *RetainKernel=TRUE;return Cleanup;
        }
      }
      EFI_STATUS Cleanup=PbamRoDestroy(Volume);
      if (EFI_ERROR(Cleanup)) {
        mRetainedOfflineVolume=Volume;mRetainedOfflineKernel=Kernel;mRetainedOfflineTree=Tree;
        *RetainKernel=TRUE;return Cleanup;
      }
    }
    if (!EFI_ERROR(Status)) {
      BoardStage(9,0x41355652); /* source-volume readback, NOT XNU entry */
      Status=TrialWindow(Bs);
      BoardStage(9,EFI_ERROR(Status)?0x41354d46:0x41354d4f);
    }
  }
  Bs->FreePool (Tree);
  return Status;
}
// Only the enlarged offline FV contains this pinned 8792 build. No execution.
STATIC __attribute__((unused)) EFI_STATUS CheckKernel (EFI_BOOT_SERVICES *Bs) {
  EFI_GUID Kernel = {0x9e452fc7,0x621d,0x464c,{0xbf,0xe2,0x84,0xab,0xc4,0xbb,0x08,0xd5}};
  EFI_FIRMWARE_VOLUME2_PROTOCOL *Fv = NULL;
  VOID *Data = NULL;
  UINTN Bytes = 0;
  UINT32 Auth = 0;
  BOOLEAN RetainKernel=FALSE;
  EFI_STATUS Status = Bs->LocateProtocol (&gEfiFirmwareVolume2ProtocolGuid, NULL, (VOID **)&Fv);
  if (EFI_ERROR (Status)) return Status;
  Status = Fv->ReadSection (Fv, &Kernel, EFI_SECTION_RAW, 0, &Data, &Bytes, &Auth);
  if (EFI_ERROR (Status)) return Status;
  if (Data == NULL) return EFI_LOAD_ERROR;
  BoardStage (9, 0x41355241); // RAW buffer returned, not yet checked.
  if (Auth & EFI_AUTH_STATUS_TEST_FAILED) {
    Status = EFI_SECURITY_VIOLATION;
  } else if (Bytes != 13610376) {
    Status = EFI_BAD_BUFFER_SIZE;
  } else {
    UINT32 H[8];
    CopyMem (H, Data, sizeof H);
    Status = EFI_LOAD_ERROR;
    if (H[0] == 0xfeedfacf && H[1] == 0x0100000c && H[3] == 2 &&
        H[4] != 0 && H[4] <= H[5] / 8 && H[5] <= Bytes - sizeof H) {
      BoardStage (9, 0x41355248); // Header only; not authentication or XNU entry.
      Status = CheckAdtAndWindow (Bs, Fv, Data, Bytes, &RetainKernel);
    }
  }
  if (!RetainKernel) Bs->FreePool (Data);
  return Status;
}
#else
// Diagnostic only. Never choose an arbitrary volume or invoke Boot on header evidence.
STATIC __attribute__((unused)) EFI_STATUS CheckKernel (EFI_BOOT_SERVICES *Bs) {
  EFI_HANDLE *Volumes = NULL;
  UINTN Count = 0;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs = NULL;
  EFI_FILE_PROTOCOL *Root = NULL, *File = NULL;
  UINT32 Header[8] = {0};
  UINTN Size = sizeof Header;
  EFI_STATUS Status = Bs->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid,
                                              NULL, &Count, &Volumes);
  if (EFI_ERROR (Status)) {
    BoardStage (9, 0x41354e46);
    return Status;
  }
  if (Count != 1) {
    BoardStage (9, 0x41354d56);
    Bs->FreePool (Volumes);
    return EFI_NO_MAPPING;
  }
  Status = Bs->HandleProtocol (Volumes[0], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs);
  Bs->FreePool (Volumes);
  if (EFI_ERROR (Status) || !Fs || !Fs->OpenVolume) return EFI_NOT_READY;
  BoardStage (9, 0x41354653);
  Status = Fs->OpenVolume (Fs, &Root);
  if (EFI_ERROR (Status)) return Status;
  Status = Root->Open (Root, &File, L"\\EFI\\UniXNU\\kernel.macho", EFI_FILE_MODE_READ, 0);
  Root->Close (Root);
  if (EFI_ERROR (Status)) return Status;
  BoardStage (9, 0x41354b4f);
  Status = File->Read (File, &Size, Header);
  File->Close (File);
  if (EFI_ERROR (Status)) return Status;
  if (Size != sizeof Header || Header[0] != 0xfeedfacf || Header[1] != 0x0100000c ||
      Header[3] != 2 || !Header[4] || Header[4] > Header[5] / 8) return EFI_LOAD_ERROR;
  BoardStage (9, 0x41354b48); // ARM64 MH_EXECUTE header only.
  return EFI_SUCCESS;
}
#endif
#endif
#ifdef PBAM_NATIVE_SCANOUT32
#include "NativeGop.h"
#elif defined(PBAM_SPLASH_HANDOFF)
#include "../../Sec/SplashMarkerDraw.h"
STATIC BOOLEAN mSplashDrawAttempted;
STATIC int SplashByte(VOID *Context,unsigned long long Address,unsigned char Value) {
  (VOID)Context;
  // Renderer owns exactly x/y16..47. No framebuffer byte is ever read back.
  UINT64 Offset=Address-PBAM_SPLASH_BASE;
  if(Address<PBAM_SPLASH_BASE || Offset>=PBAM_SPLASH_BYTES ||
     Offset/PBAM_SPLASH_STRIDE<16 || Offset/PBAM_SPLASH_STRIDE>=48 ||
     Offset%PBAM_SPLASH_STRIDE<48 || Offset%PBAM_SPLASH_STRIDE>=144)return 0;
  *(volatile UINT8 *)(UINTN)Address=Value;return 1;
}
STATIC int SplashBarrier(VOID *Context) {
  (VOID)Context;__asm__ volatile("dsb sy":::"memory");return 1;
}
STATIC BOOLEAN DxeSplashMarker(VOID) {
  if(mSplashDrawAttempted)return FALSE;
  mSplashDrawAttempted=TRUE;
  UINT64 El,Control,Par;
  __asm__ volatile("mrs %0, CurrentEL":"=r"(El));
  if(El!=4)return FALSE;
  __asm__ volatile("mrs %0, sctlr_el1":"=r"(Control));
  if((Control&0x1005)!=0x1005)return FALSE;
  volatile unsigned *Log=(volatile unsigned *)(UINTN)BOARD_LOG;
  PbamSplashPlan Splash;
  if(!PbamSplashRead(Log,EFI_PAGE_SIZE/sizeof(unsigned),Log[18],Log[19],&Splash))return FALSE;
  for(UINTN Page=Splash.base;Page<Splash.base+Splash.mapped_bytes;Page+=EFI_PAGE_SIZE) {
    __asm__ volatile("at s1e1w, %1\n isb\n mrs %0, par_el1":"=r"(Par):"r"(Page):"memory");
    if((Par&1) || (Par&0x0000fffffffff000ULL)!=Page || (Par>>56)!=0)return FALSE;
  }
  unsigned Written=0;
  return PbamSplashGlyph(&Splash,SplashByte,SplashBarrier,NULL,&Written) && Written==3072;
}
#endif
EFI_STATUS EFIAPI HandoffMain (EFI_HANDLE Image, EFI_SYSTEM_TABLE *St) {
  BoardStage (2, 0x41354431);
#ifdef PBAM_PSTORE_JOURNAL
  BoardJournalEmit();
#endif
  if (AsciiStrCmp (Publish (St), "DXE:FDT+TABLE+MAP\n")) return EFI_DEVICE_ERROR;
  BoardStage (3, 0x41354432);
#ifdef PBAM_NATIVE_SCANOUT32
  if(EFI_ERROR(DxeNativeGop(Image,St->BootServices)))return EFI_DEVICE_ERROR;
  BoardStage(5,PBAM_NATIVE32_GOP); /* real framebuffer GOP installed, NOT visible output */
  BoardJournalEmit();
  BoardStage(5,0x41354631);
#elif defined(PBAM_SPLASH_HANDOFF)
  if(!DxeSplashMarker())return EFI_DEVICE_ERROR;
  BoardStage(5,0x4135444d); /* mapped DXE glyph callback/barrier returned, NOT scanout */
  BoardJournalEmit();
  BoardStage(5,0x41354631);
#endif
  if (AsciiStrCmp (Launch (Image, St->BootServices, FALSE), "APP:PROBE_OK\n")) return EFI_DEVICE_ERROR;
  BoardStage (4, 0x41354131);
#ifdef PBAM_PSTORE_JOURNAL
#ifdef PBAM_NATIVE_SCANOUT32
  /* Distinct commit: actual EFI application's seven GOP Fill calls returned,
   * not just old headless memory-map/FDT checks. No visible scanout claim. */
#ifdef PBAM_UPSTREAM_TEXT_PROBE
  BoardStage(5,0x41355458u); /* ten upstream UI write calls; NOT visible text proof */
#else
  BoardStage(5,0x41354742u);
#endif
  BoardJournalEmit();
  BoardStage(5,0x41354631u);
#else
  BoardJournalEmit();
#endif
#endif
#ifdef PBAM_DARWIN_STAGE
  if (AsciiStrCmp (Launch (Image, St->BootServices, TRUE), "APP:DARWINBOOT_V2\n")) {
    return EFI_DEVICE_ERROR;
  }
  BoardStage (8, 0x41354c32); /* Loader protocol available, not a kernel entry. */
#ifdef PBAM_DARWIN_JOURNAL
  /* This profile verifies the actual official loader registration only.
   * No volume guessing, kernel patching or incomplete ADT kernel dispatch. */
  BoardStage(5,0x41354c32);
  BoardJournalEmit();
  return EFI_SUCCESS;
#else
  return CheckKernel (St->BootServices);
#endif
#endif
  return EFI_SUCCESS;
}
