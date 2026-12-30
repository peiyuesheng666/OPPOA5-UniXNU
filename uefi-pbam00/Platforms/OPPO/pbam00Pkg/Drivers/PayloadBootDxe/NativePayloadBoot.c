/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Explicit native DEBUG coordinator. No model entry points or fabricated
 * protocols. Real original FV drivers -> FAT -> configured upstream Boot().
 * The current 32MiB arena/partial ADT do NOT qualify this for phone deployment.
 * No guard changes, extra RAM ownership claim, EBS shortcut or return-as-XNU.
 */
#if !defined(PBAM_NATIVE_PAYLOAD_BOOT) || defined(MDEPKG_NDEBUG)
#error Explicit native DEBUG payload profile only
#endif
#include <PiDxe.h>
#include <Library/DxeServicesLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/Timer.h>
#include <Internal.h> /* pinned UniXNULib, no local ABI copy */
#include "../../Sec/BoardLayout.h"
#include "../../Sec/DebugJournalDescriptor.h"
#include "NativePayloadBootJournal.h"

STATIC BOOLEAN mAttempted;
STATIC CONST EFI_GUID mDrivers[] = {
 {0xcd3bafb6,0x50fb,0x4fe8,{0x8e,0x4e,0xab,0x74,0xd2,0xc1,0xa6,0x00}}, /* English */
 {0x6b38f7b4,0xad98,0x40e9,{0x90,0x93,0xac,0xa2,0xb5,0xa2,0x53,0xc4}}, /* DiskIo */
 {0x961578fe,0xb6b7,0x44c3,{0xaf,0x35,0x6b,0xc7,0x05,0xcd,0x2b,0x1f}}, /* FAT */
 {0x75ca63ad,0xfbae,0x4a06,{0x92,0xa0,0xf9,0x37,0xc6,0x71,0x25,0x1d}}, /* historical FDT RAMdisk */
 {0x1b64af87,0x8415,0x4b57,{0x9b,0x16,0x68,0x0d,0x70,0x91,0x3b,0x9f}} /* DarwinBoot */
};
STATIC EFI_STATUS LoadOriginal(EFI_HANDLE Parent,CONST EFI_GUID *Guid) {
 VOID *Buffer=NULL;UINTN Bytes=0;EFI_HANDLE Handle=NULL;
 EFI_STATUS Status=GetSectionFromAnyFv((EFI_GUID *)Guid,EFI_SECTION_PE32,0,&Buffer,&Bytes);
 if(EFI_ERROR(Status))return Status;
 Status=gBS->LoadImage(FALSE,Parent,NULL,Buffer,Bytes,&Handle);FreePool(Buffer);
 if(EFI_ERROR(Status)){
  if(Status==EFI_SECURITY_VIOLATION && Handle)gBS->UnloadImage(Handle);
  return Status;
 }
 return gBS->StartImage(Handle,NULL,NULL);
}
STATIC EFI_STATUS Record(UINTN Slot,unsigned Nonce,unsigned Tag,unsigned Phase,
                         EFI_STATUS Status,unsigned Detail) {
 unsigned Data[5]={Phase,(unsigned)Status,(unsigned)(Status>>32),Detail,0};
 if(!native_payload_emit((volatile unsigned *)Slot,4096,Data,Tag,Nonce))return EFI_DEVICE_ERROR;
 return Status;
}
/* Explicit orchestration rather than pretending BDS already exists. Keep
 * original DXE/UEFI dependencies and original loader policy; never call driver
 * entry points directly or create a fake architecture/controller protocol.
 */
EFI_STATUS EFIAPI PbamNativePayloadBoot(EFI_HANDLE Parent,EFI_SYSTEM_TABLE *St) {
 if(mAttempted || !Parent || !St || St->BootServices!=gBS)return EFI_UNSUPPORTED;
 mAttempted=TRUE;
 CONST volatile unsigned *Log=(CONST VOID *)(UINTN)BOARD_LOG;unsigned long long Location=0;
 if(!journal_descriptor(Log,SEC_FV_BASE,SEC_TOP,&Location))return EFI_NOT_READY;
 UINT64 Par;__asm__ volatile("at s1e1w,%1\n isb\n mrs %0,par_el1":"=r"(Par):"r"(Location):"memory");
 if((Par&1) || (Par&0x0000fffffffff000ULL)!=Location || (Par>>56) ||
    !native_payload_ready((CONST volatile unsigned *)(UINTN)Location,4096,Log[6]))return EFI_NOT_READY;
 UINTN Slot=(UINTN)Location;unsigned Nonce=Log[6];
 EFI_TIMER_ARCH_PROTOCOL *Timer=NULL;
 EFI_STATUS Status=gBS->LocateProtocol(&gEfiTimerArchProtocolGuid,NULL,(VOID **)&Timer);
 UINT64 Period=0;
 if(EFI_ERROR(Status) || !Timer || EFI_ERROR(Timer->GetTimerPeriod(Timer,&Period)) || Period!=10000)
  return Record(Slot,Nonce,PBAM_PAYLOAD_FAIL,1,EFI_NOT_READY,0);
 Status=Record(Slot,Nonce,PBAM_PAYLOAD_PRE,1,EFI_SUCCESS,5);
 if(EFI_ERROR(Status))return Status;
 for(UINTN I=0;I<ARRAY_SIZE(mDrivers);I++) {
  /* These two DXE drivers may have naturally dispatched before us; do not
   * install a duplicate RAMdisk or loader when their real protocol exists.
   */
  VOID *Existing=NULL;
  if(I==3 && !EFI_ERROR(gBS->LocateProtocol(&gEfiBlockIoProtocolGuid,NULL,&Existing)))continue;
  if(I==4 && !EFI_ERROR(gBS->LocateProtocol(&gUniXNULoaderProtocolGuid,NULL,&Existing)))continue;
  Status=LoadOriginal(Parent,&mDrivers[I]);
  if(EFI_ERROR(Status))return Record(Slot,Nonce,PBAM_PAYLOAD_FAIL,2,Status,(unsigned)I);
 }
 EFI_HANDLE *Handles=NULL;UINTN Count=0;
 Status=gBS->LocateHandleBuffer(ByProtocol,&gEfiBlockIoProtocolGuid,NULL,&Count,&Handles);
 if(EFI_ERROR(Status) || !Count)return Record(Slot,Nonce,PBAM_PAYLOAD_FAIL,3,EFI_NOT_FOUND,0);
 for(UINTN I=0;I<Count;I++){
  EFI_STATUS Connected=gBS->ConnectController(Handles[I],NULL,NULL,TRUE);
  if(EFI_ERROR(Connected) && Connected!=EFI_ALREADY_STARTED){
   FreePool(Handles);return Record(Slot,Nonce,PBAM_PAYLOAD_FAIL,3,Connected,(unsigned)I);
  }
 }
 FreePool(Handles);
 UNIXNU_CONFIG Config;UniXNUConfigLoad(Parent,&Config);
 if(Config.Error[0] || !Config.Volume || Config.EntryCount!=1 || Config.DefaultIndex ||
    !Config.Entries || !Config.Entries[0].Id || AsciiStrCmp(Config.Entries[0].Id,"native8792") ||
    Config.Entries[0].Type!=UniXNUEntryXnu || !Config.Entries[0].Path ||
    StrCmp(Config.Entries[0].Path,L"\\kernel.macho") || Config.Entries[0].Dtb || Config.Entries[0].Initrd)
  return Record(Slot,Nonce,PBAM_PAYLOAD_FAIL,4,EFI_COMPROMISED_DATA,0);
 UNIXNU_LOADER_PROTOCOL *Loader=NULL;
 Status=gBS->LocateProtocol(&gUniXNULoaderProtocolGuid,NULL,(VOID **)&Loader);
 if(EFI_ERROR(Status) || !Loader || Loader->Revision!=UNIXNU_LOADER_REVISION || !Loader->Boot)
  return Record(Slot,Nonce,PBAM_PAYLOAD_FAIL,4,EFI_UNSUPPORTED,0);
 Status=Record(Slot,Nonce,PBAM_PAYLOAD_FILESYSTEM,4,EFI_SUCCESS,(unsigned)Count);
 if(EFI_ERROR(Status))return Status;
 /* Actual original config/entry executor invokes the original loader. It may
  * return OOR with current32MiB, and the ADT is incomplete. No success marker
  * after a hypothetical kernel entry, no substitute EBS diagnostic here.
  */
 Status=UniXNUBootEntry(Parent,&Config,&Config.Entries[0]);
 if(!EFI_ERROR(Status))Status=EFI_DEVICE_ERROR; /* returning is not XNU success */
 return Record(Slot,Nonce,PBAM_PAYLOAD_BOOT_RETURN,5,Status,0);
}
