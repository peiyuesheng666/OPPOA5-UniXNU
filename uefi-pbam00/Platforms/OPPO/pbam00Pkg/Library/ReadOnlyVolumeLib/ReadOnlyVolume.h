#pragma once
#include <Uefi.h>
#include <Protocol/SimpleFileSystem.h>
/* Borrowed immutable buffers/paths MUST outlive volume + every open handle.
 * Catalog is explicit; no block device, path probing or partition access.
 * Intended for validated payload staging, not payload authentication. */
typedef struct {
  CONST CHAR16 *Path; /* Exact absolute path, backslash separator. */
  CONST VOID *Data;
  UINTN Size;
} PBAM_RO_ENTRY;
typedef struct PBAM_RO_VOLUME PBAM_RO_VOLUME;
EFI_STATUS PbamRoCreate(CONST PBAM_RO_ENTRY *Entries,UINTN Count,PBAM_RO_VOLUME **Volume);
EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *PbamRoProtocol(PBAM_RO_VOLUME *Volume);
EFI_STATUS PbamRoDestroy(PBAM_RO_VOLUME *Volume);

/* Dedicated owned handle only; never installs on a discovered device handle.
 * Uninstall refuses open files; on failure caller MUST retain volume+buffers. */
EFI_STATUS PbamRoInstall(PBAM_RO_VOLUME *Volume,EFI_BOOT_SERVICES *Services,EFI_HANDLE *Handle);
EFI_STATUS PbamRoUninstall(PBAM_RO_VOLUME *Volume);

/* Verify exact expected bytes through the public file protocol, no Boot call.
 * Fs/catalog buffers must remain stable for the whole synchronous operation. */
EFI_STATUS PbamRoVerifyFile(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs,CONST CHAR16 *Path,
                           CONST VOID *Expected,UINTN Size);
