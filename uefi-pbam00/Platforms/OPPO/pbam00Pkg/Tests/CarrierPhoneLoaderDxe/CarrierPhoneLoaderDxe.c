/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Phone-only bounded loader diagnostic. The complete source Image stays
 * reserved. No whole-disk verification/readback or duplicate kernel reads.
 */
#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/UniXNULoader.h>
#include "PhoneLoaderJournal.h"
STATIC VOID Need(UINTN Phase,EFI_STATUS Status) {
 PhoneLoaderEvent(Phase,Status,0);
 if(EFI_ERROR(Status))CpuDeadLoop();
}
EFI_STATUS EFIAPI CarrierPhoneLoaderEntry(EFI_HANDLE ImageHandle,EFI_SYSTEM_TABLE *SystemTable) {
 (VOID)ImageHandle;(VOID)SystemTable;
 EFI_HANDLE *Handles=NULL;UINTN Count=0;
 PhoneLoaderEvent(1,EFI_SUCCESS,0);
 Need(2,gBS->LocateHandleBuffer(ByProtocol,&gEfiBlockIoProtocolGuid,NULL,&Count,&Handles));
 if(Count!=1)Need(3,EFI_UNSUPPORTED);
 EFI_HANDLE Handle=Handles[0];EFI_BLOCK_IO_PROTOCOL *Block=NULL;
 Need(4,gBS->HandleProtocol(Handle,&gEfiBlockIoProtocolGuid,(VOID **)&Block));
 if(!Block || !Block->Media || Block->Media->BlockSize!=512 ||
    Block->Media->LastBlock!=32767 || !Block->Media->ReadOnly)Need(5,EFI_COMPROMISED_DATA);
 PhoneLoaderEvent(5,EFI_SUCCESS,0x1000000);
 PhoneLoaderEvent(12,EFI_SUCCESS,0); /* connection call boundary */
 Need(6,gBS->ConnectController(Handle,NULL,NULL,TRUE));
 EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs=NULL;
 Need(7,gBS->HandleProtocol(Handle,&gEfiSimpleFileSystemProtocolGuid,(VOID **)&Fs));
 UNIXNU_LOADER_PROTOCOL *Loader=NULL;
 Need(8,gBS->LocateProtocol(&gUniXNULoaderProtocolGuid,NULL,(VOID **)&Loader));
 if(!Loader || Loader->Revision!=UNIXNU_LOADER_REVISION || !Loader->Boot)Need(9,EFI_UNSUPPORTED);
 FreePool(Handles);
 UNIXNU_LOADER_BOOT_REQUEST Request;ZeroMem(&Request,sizeof Request);
 Request.Volume=Handle;Request.KernelPath=L"\\kernel.macho";
 Request.BootArgs=L"-v serial=3 debug=0x14e window-auto=0";
 PhoneLoaderEvent(10,EFI_SUCCESS,0);
 EFI_STATUS Status=Loader->Boot(Loader,&Request);
 PhoneLoaderEvent(11,Status,0);
 CpuDeadLoop();return EFI_ABORTED;
}
