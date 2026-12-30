/* QEMU-only observer: real Boot Services + drivers; no fake protocol methods. */
#include <Uefi.h>
#include "Internal.h"
#include <Library/UefiBootServicesTableLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DxeServicesLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/DiskIo.h>
#include <Protocol/SimpleFileSystem.h>
#define MODEL_LOG 0x200e0000ULL
typedef struct {UINT64 magic,status,block_count,fs_count,bytes;UINT8 text[256];UINT64 load_status[3],start_status[3],connect_status,diskio_count;UINT64 config_entries,config_volume,config_default;CHAR8 config_error[160];CHAR16 config_title[64],config_source[64];} PROBE_RESULT;
STATIC volatile PROBE_RESULT Result;
STATIC EFI_HANDLE ParentImage;
STATIC EFI_GUID DriverGuids[]={
 {0xcd3bafb6,0x50fb,0x4fe8,{0x8e,0x4e,0xab,0x74,0xd2,0xc1,0xa6,0x00}},
 {0x6b38f7b4,0xad98,0x40e9,{0x90,0x93,0xac,0xa2,0xb5,0xa2,0x53,0xc4}},
 {0x961578fe,0xb6b7,0x44c3,{0xaf,0x35,0x6b,0xc7,0x05,0xcd,0x2b,0x1f}}
};
EFI_STATUS EFIAPI PayloadProbeRun(VOID) {
  Result.magic=0x5042414d46535431ULL;Result.status=EFI_NOT_STARTED;
  // Model caller explicitly loads the original UEFI Fat driver via standard
  // Boot Services. It does not alter Fat's absent DEPEX or invent arch protocols.
  for(UINTN i=0;i<3;i++) {
    VOID *image=NULL;UINTN image_bytes=0;EFI_HANDLE loaded=NULL;
    EFI_STATUS driverstatus=GetSectionFromAnyFv(&DriverGuids[i],EFI_SECTION_PE32,0,&image,&image_bytes);
    Result.load_status[i]=driverstatus;
    if(!EFI_ERROR(driverstatus)) {
      driverstatus=gBS->LoadImage(FALSE,ParentImage,NULL,image,image_bytes,&loaded);
      Result.load_status[i]=driverstatus;FreePool(image);
      if(!EFI_ERROR(driverstatus))driverstatus=gBS->StartImage(loaded,NULL,NULL);
    }
    Result.start_status[i]=driverstatus;
    if(EFI_ERROR(driverstatus)){Result.status=driverstatus;return driverstatus;}
  }
  EFI_HANDLE *handles=NULL;UINTN count=0;
  EFI_STATUS status=gBS->LocateHandleBuffer(ByProtocol,&gEfiBlockIoProtocolGuid,NULL,&count,&handles);
  Result.block_count=count;
  if(EFI_ERROR(status)){Result.status=status;return status;}
  for(UINTN i=0;i<count;i++)Result.connect_status=gBS->ConnectController(handles[i],NULL,NULL,TRUE);
  FreePool(handles);handles=NULL;count=0;
  status=gBS->LocateHandleBuffer(ByProtocol,&gEfiDiskIoProtocolGuid,NULL,&count,&handles);
  Result.diskio_count=count;if(!EFI_ERROR(status))FreePool(handles);handles=NULL;count=0;
  status=gBS->LocateHandleBuffer(ByProtocol,&gEfiSimpleFileSystemProtocolGuid,NULL,&count,&handles);
  Result.fs_count=count;
  if(EFI_ERROR(status)){Result.status=status;return status;}
  for(UINTN i=0;i<count;i++) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs;EFI_FILE_PROTOCOL *root=NULL,*file=NULL;
    status=gBS->HandleProtocol(handles[i],&gEfiSimpleFileSystemProtocolGuid,(VOID **)&fs);
    if(EFI_ERROR(status))continue;
    status=fs->OpenVolume(fs,&root);if(EFI_ERROR(status))continue;
    status=root->Open(root,&file,L"\\EFI\\UniXNU\\unixnu.toml",EFI_FILE_MODE_READ,0);
    if(!EFI_ERROR(status)) {
      UINTN bytes=sizeof(Result.text);status=file->Read(file,&bytes,(VOID *)Result.text);
      Result.bytes=bytes;file->Close(file);
    }
    root->Close(root);if(!EFI_ERROR(status))break;
  }
  FreePool(handles);
  if(!EFI_ERROR(status)) {
    UNIXNU_CONFIG config;
    UniXNUConfigLoad(ParentImage,&config);
    Result.config_entries=config.EntryCount;Result.config_volume=(UINTN)config.Volume;Result.config_default=config.DefaultIndex;
    CopyMem((VOID *)Result.config_error,config.Error,sizeof config.Error);
    if(config.Title)StrnCpyS((CHAR16 *)Result.config_title,64,config.Title,63);
    if(config.SourceLabel)StrnCpyS((CHAR16 *)Result.config_source,64,config.SourceLabel,63);
    if(config.Error[0] || !config.Volume || config.EntryCount!=1 ||
       !config.Title || !config.Title[0] ||
       !config.Entries[0].Id || AsciiStrCmp(config.Entries[0].Id,"exit"))status=EFI_COMPROMISED_DATA;
  }
  Result.status=status;return status;
}
EFI_STATUS EFIAPI PayloadProbeEntry(EFI_HANDLE ImageHandle,EFI_SYSTEM_TABLE *SystemTable) {
  ParentImage=ImageHandle;
  *(volatile UINT64 *)(UINTN)(MODEL_LOG+0x100)=(UINTN)PayloadProbeRun;
  *(volatile UINT64 *)(UINTN)(MODEL_LOG+0x108)=(UINTN)&Result;
  return EFI_SUCCESS;
}
