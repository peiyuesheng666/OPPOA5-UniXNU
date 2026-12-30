/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Offline-only DEBUG observer, normal DXE services/protocols. No fake gBS.
 * Never selected for phone or release; checkpoint arguments are evidence only.
 */
#if !defined(PBAM_CARRIER_FAT_PROBE) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG offline FAT observer required
#endif
#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/DevicePath.h>
#include <Guid/FileInfo.h>
#ifdef PBAM_CARRIER_LOADER_PROBE
#include <Library/BaseMemoryLib.h>
#include <Protocol/UniXNULoader.h>
__attribute__((noinline)) EFI_STATUS PbamCarrierLoaderCall(UNIXNU_LOADER_PROTOCOL *Loader,CONST UNIXNU_LOADER_BOOT_REQUEST *Request){
 return Loader->Boot(Loader,Request);
}
#endif
__attribute__((noinline)) VOID PbamCarrierFatCheckpoint(UINTN Phase,EFI_STATUS Status,VOID *Data,UINTN Bytes){
 __asm__ volatile(""::"r"(Phase),"r"(Status),"r"(Data),"r"(Bytes):"memory");
}
__attribute__((noinline,noreturn)) VOID PbamCarrierFatStopped(UINTN Phase,EFI_STATUS Status){
 PbamCarrierFatCheckpoint(Phase,Status,NULL,0);CpuDeadLoop();__builtin_unreachable();
}
STATIC VOID Need(UINTN phase,EFI_STATUS status){if(EFI_ERROR(status))PbamCarrierFatStopped(phase,status);}
STATIC VOID ReadFile(EFI_FILE_PROTOCOL *root,CHAR16 *name,UINTN phase,VOID *buffer,UINTN capacity){
 EFI_FILE_PROTOCOL *file=NULL;Need(phase,root->Open(root,&file,name,EFI_FILE_MODE_READ,0));
 UINT8 info[sizeof(EFI_FILE_INFO)+512];UINTN n=sizeof info;
 Need(phase,file->GetInfo(file,&gEfiFileInfoGuid,&n,info));
 UINT64 size=((EFI_FILE_INFO *)info)->FileSize;
 if(!size || size>capacity)PbamCarrierFatStopped(phase,EFI_BAD_BUFFER_SIZE);
 n=(UINTN)size;Need(phase,file->Read(file,&n,buffer));
 if(n!=size)PbamCarrierFatStopped(phase,EFI_END_OF_FILE);
 PbamCarrierFatCheckpoint(phase,EFI_SUCCESS,buffer,n);Need(phase,file->Close(file));
}
EFI_STATUS EFIAPI CarrierFatProbeEntry(EFI_HANDLE ImageHandle,EFI_SYSTEM_TABLE *SystemTable){
 EFI_HANDLE *handles=NULL;UINTN count=0;
 Need(10,gBS->LocateHandleBuffer(ByProtocol,&gEfiBlockIoProtocolGuid,NULL,&count,&handles));
 if(count!=1)PbamCarrierFatStopped(10,EFI_UNSUPPORTED);
 EFI_HANDLE handle=handles[0];EFI_BLOCK_IO_PROTOCOL *block;
 Need(11,gBS->HandleProtocol(handle,&gEfiBlockIoProtocolGuid,(VOID **)&block));
 if(block->Media->BlockSize!=512 || block->Media->LastBlock!=32767 || !block->Media->ReadOnly)
  PbamCarrierFatStopped(11,EFI_COMPROMISED_DATA);
 VOID *buffer=AllocatePages(EFI_SIZE_TO_PAGES(SIZE_16MB));
 if(!buffer)PbamCarrierFatStopped(12,EFI_OUT_OF_RESOURCES);
 Need(13,block->ReadBlocks(block,block->Media->MediaId,0,SIZE_16MB,buffer));
 PbamCarrierFatCheckpoint(1,EFI_SUCCESS,buffer,SIZE_16MB);
#ifdef PBAM_CARRIER_LOADER_PROBE
 /* Release the 16 MiB raw-disk scratch buffer before ConnectController so
  * FAT allocations sit at the top of the arena rather than trapping a hole
  * beneath the freed scratch region. */
 FreePages(buffer,EFI_SIZE_TO_PAGES(SIZE_16MB));
 buffer=NULL;
#endif
 Need(14,gBS->ConnectController(handle,NULL,NULL,TRUE));
 EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs=NULL;EFI_FILE_PROTOCOL *root=NULL;
 Need(15,gBS->HandleProtocol(handle,&gEfiSimpleFileSystemProtocolGuid,(VOID **)&fs));
 Need(16,fs->OpenVolume(fs,&root));
#ifdef PBAM_CARRIER_LOADER_PROBE
 buffer=AllocatePages(EFI_SIZE_TO_PAGES(SIZE_16MB));
 if(!buffer)PbamCarrierFatStopped(16,EFI_OUT_OF_RESOURCES);
#endif
 ReadFile(root,L"\\EFI\\UniXNU\\unixnu.toml",2,buffer,SIZE_16MB);
 ReadFile(root,L"\\kernel.macho",3,buffer,SIZE_16MB);
 ReadFile(root,L"\\kernel.macho.adt",4,buffer,SIZE_16MB);
 Need(17,root->Close(root));FreePool(handles);
#ifdef PBAM_CARRIER_LOADER_PROBE
 /* Release only this observer's actual scratch allocation. Source reservations
  * and all firmware allocations retain their original ownership and types. */
 FreePages(buffer,EFI_SIZE_TO_PAGES(SIZE_16MB));
 UNIXNU_LOADER_PROTOCOL *loader=NULL;
 Need(18,gBS->LocateProtocol(&gUniXNULoaderProtocolGuid,NULL,(VOID **)&loader));
 if(loader->Revision!=UNIXNU_LOADER_REVISION || !loader->Boot)PbamCarrierFatStopped(18,EFI_UNSUPPORTED);
 UNIXNU_LOADER_BOOT_REQUEST request;ZeroMem(&request,sizeof request);
 request.Volume=handle;request.KernelPath=L"\\kernel.macho";
 request.BootArgs=L"-v serial=3 debug=0x14e";
 PbamCarrierFatCheckpoint(5,EFI_SUCCESS,&request,sizeof request);
 EFI_STATUS status=PbamCarrierLoaderCall(loader,&request);
 /* Boot returns only on failure. Preserve exact status; observer never
  * changes Boot's result and never continues into unmodelled drivers. */
 PbamCarrierFatCheckpoint(6,status,NULL,0);
 PbamCarrierFatStopped(110,status);
#else
 PbamCarrierFatStopped(100,EFI_SUCCESS);
#endif
}
