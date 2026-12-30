/* Model-only real-loader refusal test. No XNU execution claim. */
#define PayloadProbeEntry BasePayloadProbeEntry
#include "PayloadProbe.c"
#undef PayloadProbeEntry
#include <Protocol/UniXNULoader.h>
#include <Protocol/LoadedImage.h>
typedef struct {UINT64 magic,status,load,start,loader,boot,volume,call_marker;} BOOT_RESULT;
STATIC volatile BOOT_RESULT BootResult;
__attribute__((noinline)) EFI_STATUS EFIAPI NativeBootProbeCall(UNIXNU_LOADER_PROTOCOL *loader,const UNIXNU_LOADER_BOOT_REQUEST *request){return loader->Boot(loader,request);}
EFI_STATUS EFIAPI NativeBootProbeRun(VOID) {
 BootResult.magic=0x3154424d414250ULL;BootResult.status=EFI_NOT_STARTED;
 UNIXNU_LOADER_PROTOCOL *loader=NULL;EFI_STATUS status=gBS->LocateProtocol(&gUniXNULoaderProtocolGuid,NULL,(VOID **)&loader);
 if(status==EFI_NOT_FOUND){
  EFI_GUID guid={0x1b64af87,0x8415,0x4b57,{0x9b,0x16,0x68,0x0d,0x70,0x91,0x3b,0x9f}};
  VOID *image=NULL;UINTN size=0;EFI_HANDLE handle=NULL;
  status=GetSectionFromAnyFv(&guid,EFI_SECTION_PE32,0,&image,&size);BootResult.load=status;
  if(!EFI_ERROR(status)){status=gBS->LoadImage(FALSE,ParentImage,NULL,image,size,&handle);BootResult.load=status;FreePool(image);}
  if(!EFI_ERROR(status)){status=gBS->StartImage(handle,NULL,NULL);BootResult.start=status;}
  if(EFI_ERROR(status)){BootResult.status=status;return status;}
  status=gBS->LocateProtocol(&gUniXNULoaderProtocolGuid,NULL,(VOID **)&loader);
 }
 if(EFI_ERROR(status)){BootResult.status=status;return status;}
 UNIXNU_CONFIG config;UniXNUConfigLoad(ParentImage,&config);
 if(config.Error[0] || !config.Volume){BootResult.status=EFI_NOT_FOUND;return EFI_NOT_FOUND;}
 UNIXNU_LOADER_BOOT_REQUEST request={0};request.Volume=config.Volume;request.KernelPath=L"\\kernel.macho";
 BootResult.loader=(UINTN)loader;BootResult.boot=(UINTN)loader->Boot;BootResult.volume=(UINTN)request.Volume;
 BootResult.status=NativeBootProbeCall(loader,&request);return BootResult.status;
}
EFI_STATUS EFIAPI NativeBootProbeEntry(EFI_HANDLE ImageHandle,EFI_SYSTEM_TABLE *SystemTable){
 EFI_STATUS status=BasePayloadProbeEntry(ImageHandle,SystemTable);
 *(volatile UINT64 *)(UINTN)(MODEL_LOG+0x160)=(UINTN)NativeBootProbeRun;
 *(volatile UINT64 *)(UINTN)(MODEL_LOG+0x168)=(UINTN)&BootResult;
 *(volatile UINT64 *)(UINTN)(MODEL_LOG+0x170)=(UINTN)NativeBootProbeCall;
 return status;
}
