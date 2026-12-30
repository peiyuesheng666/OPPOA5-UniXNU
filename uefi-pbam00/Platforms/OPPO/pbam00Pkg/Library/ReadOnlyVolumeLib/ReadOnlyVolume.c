#include "ReadOnlyVolume.h"
#include <Guid/FileInfo.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/BaseLib.h>
#define RO_MAGIC 0x524f5031u
#define RO_MAX_ENTRIES 8u
#define RO_MAX_OPEN 16u
#define RO_MAX_PATH 255u
struct PBAM_RO_VOLUME {
  UINT32 Magic;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL Fs;
  PBAM_RO_ENTRY Entries[RO_MAX_ENTRIES];
  UINTN Count, Open;
  EFI_BOOT_SERVICES *Services;
  EFI_HANDLE Handle;
};
typedef struct {
  EFI_FILE_PROTOCOL File;
  PBAM_RO_VOLUME *Volume;
  CONST PBAM_RO_ENTRY *Entry; /* NULL means root. */
  UINT64 Offset;
} RO_FILE;
#define FILE_FROM(p) ((RO_FILE *)(p))
#define VOL_FROM(p) ((PBAM_RO_VOLUME *)((UINT8 *)(p)-OFFSET_OF(PBAM_RO_VOLUME,Fs)))
/* Reject dot components, empty components, forward slashes and excessive paths.
 * Exact matching is intentional: no implicit aliases or case folding. */
STATIC BOOLEAN ValidPath(CONST CHAR16 *Path) {
  if (!Path || Path[0]!='\\') return FALSE;
  UINTN Begin=1;
  for (UINTN I=1;I<=RO_MAX_PATH;I++) {
    CHAR16 C=Path[I];
    if (C=='/' || C<0x20) { if (C!=0) return FALSE; }
    if (C=='\\' || !C) {
      UINTN N=I-Begin;
      if (!N || (N==1 && Path[Begin]=='.') ||
          (N==2 && Path[Begin]=='.' && Path[Begin+1]=='.')) return FALSE;
      if (!C) return TRUE;
      Begin=I+1;
    }
  }
  return FALSE;
}
STATIC EFI_STATUS NewHandle(PBAM_RO_VOLUME *,CONST PBAM_RO_ENTRY *,EFI_FILE_PROTOCOL **);
STATIC EFI_STATUS EFIAPI RoOpen(EFI_FILE_PROTOCOL *This,EFI_FILE_PROTOCOL **New,
                                CHAR16 *Path,UINT64 Mode,UINT64 Attributes) {
  if (!This || !New || !Path) return EFI_INVALID_PARAMETER;
  *New=NULL;
  if (Mode!=EFI_FILE_MODE_READ || Attributes) return EFI_WRITE_PROTECTED;
  RO_FILE *F=FILE_FROM(This);
  if (!F->Volume || F->Volume->Magic!=RO_MAGIC) return EFI_INVALID_PARAMETER;
  if (F->Entry) return EFI_UNSUPPORTED;
  if (!ValidPath(Path)) return EFI_NOT_FOUND;
  for (UINTN I=0;I<F->Volume->Count;I++)
    if (!StrCmp(Path,F->Volume->Entries[I].Path))
      return NewHandle(F->Volume,&F->Volume->Entries[I],New);
  return EFI_NOT_FOUND;
}
STATIC EFI_STATUS EFIAPI RoClose(EFI_FILE_PROTOCOL *This) {
  if (!This) return EFI_INVALID_PARAMETER;
  RO_FILE *F=FILE_FROM(This);
  if (!F->Volume || F->Volume->Magic!=RO_MAGIC || !F->Volume->Open) return EFI_INVALID_PARAMETER;
  --F->Volume->Open;F->Volume=NULL;FreePool(F);return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI RoDelete(EFI_FILE_PROTOCOL *This) {
  EFI_STATUS Status=RoClose(This);
  return EFI_ERROR(Status)?Status:EFI_WARN_DELETE_FAILURE;
}
STATIC EFI_STATUS EFIAPI RoRead(EFI_FILE_PROTOCOL *This,UINTN *Size,VOID *Buffer) {
  if (!This || !Size || (*Size && !Buffer)) return EFI_INVALID_PARAMETER;
  RO_FILE *F=FILE_FROM(This);
  if (!F->Entry) { *Size=0;return EFI_UNSUPPORTED; }
  if (F->Offset>F->Entry->Size) { *Size=0;return EFI_DEVICE_ERROR; }
  UINTN Left=F->Entry->Size-(UINTN)F->Offset;
  if (*Size>Left) *Size=Left;
  if (*Size) CopyMem(Buffer,(CONST UINT8 *)F->Entry->Data+(UINTN)F->Offset,*Size);
  F->Offset+=*Size;return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI RoWrite(EFI_FILE_PROTOCOL *This,UINTN *Size,VOID *Buffer) {
  (VOID)This;(VOID)Buffer;if (Size) *Size=0;return EFI_WRITE_PROTECTED;
}
STATIC EFI_STATUS EFIAPI RoGetPosition(EFI_FILE_PROTOCOL *This,UINT64 *Position) {
  if (!This || !Position) return EFI_INVALID_PARAMETER;
  RO_FILE *F=FILE_FROM(This);if (!F->Entry) return EFI_UNSUPPORTED;
  *Position=F->Offset;return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI RoSetPosition(EFI_FILE_PROTOCOL *This,UINT64 Position) {
  if (!This) return EFI_INVALID_PARAMETER;
  RO_FILE *F=FILE_FROM(This);if (!F->Entry) return EFI_UNSUPPORTED;
  if (Position==MAX_UINT64) Position=F->Entry->Size;
  if (Position>F->Entry->Size) return EFI_INVALID_PARAMETER;
  F->Offset=Position;return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI RoGetInfo(EFI_FILE_PROTOCOL *This,EFI_GUID *Type,
                                    UINTN *Size,VOID *Buffer) {
  if (!This || !Type || !Size) return EFI_INVALID_PARAMETER;
  if (!CompareGuid(Type,&gEfiFileInfoGuid)) return EFI_UNSUPPORTED;
  RO_FILE *F=FILE_FROM(This);
  CONST CHAR16 *Name=F->Entry?F->Entry->Path:L"\\";
  if (F->Entry) for (CONST CHAR16 *P=Name;*P;P++) if (*P=='\\') Name=P+1;
  UINTN Need=OFFSET_OF(EFI_FILE_INFO,FileName)+StrSize(Name);
  if (*Size<Need) { *Size=Need;return EFI_BUFFER_TOO_SMALL; }
  if (!Buffer) return EFI_INVALID_PARAMETER;
  ZeroMem(Buffer,Need);EFI_FILE_INFO *Info=Buffer;
  Info->Size=Need;Info->FileSize=F->Entry?F->Entry->Size:0;
  Info->PhysicalSize=Info->FileSize;
  Info->Attribute=EFI_FILE_READ_ONLY|(F->Entry?0:EFI_FILE_DIRECTORY);
  CopyMem(Info->FileName,Name,StrSize(Name));*Size=Need;return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI RoSetInfo(EFI_FILE_PROTOCOL *This,EFI_GUID *Type,
                                    UINTN Size,VOID *Buffer) {
  (VOID)This;(VOID)Type;(VOID)Size;(VOID)Buffer;return EFI_WRITE_PROTECTED;
}
STATIC EFI_STATUS EFIAPI RoFlush(EFI_FILE_PROTOCOL *This) {
  return This?EFI_SUCCESS:EFI_INVALID_PARAMETER;
}
STATIC EFI_STATUS NewHandle(PBAM_RO_VOLUME *V,CONST PBAM_RO_ENTRY *E,EFI_FILE_PROTOCOL **Out) {
  if (!Out || V->Open>=RO_MAX_OPEN) return EFI_OUT_OF_RESOURCES;
  RO_FILE *F=AllocateZeroPool(sizeof(*F));if (!F) return EFI_OUT_OF_RESOURCES;
  F->Volume=V;F->Entry=E;F->File.Revision=EFI_FILE_PROTOCOL_REVISION;
  F->File.Open=RoOpen;F->File.Close=RoClose;F->File.Delete=RoDelete;
  F->File.Read=RoRead;F->File.Write=RoWrite;F->File.GetPosition=RoGetPosition;
  F->File.SetPosition=RoSetPosition;F->File.GetInfo=RoGetInfo;
  F->File.SetInfo=RoSetInfo;F->File.Flush=RoFlush;
  ++V->Open;*Out=&F->File;return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI RoOpenVolume(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *This,EFI_FILE_PROTOCOL **Root) {
  if (!This || !Root) return EFI_INVALID_PARAMETER;
  *Root=NULL;PBAM_RO_VOLUME *V=VOL_FROM(This);
  if (V->Magic!=RO_MAGIC) return EFI_INVALID_PARAMETER;
  return NewHandle(V,NULL,Root);
}
EFI_STATUS PbamRoCreate(CONST PBAM_RO_ENTRY *Entries,UINTN Count,PBAM_RO_VOLUME **Volume) {
  if (!Volume) return EFI_INVALID_PARAMETER;
  *Volume=NULL;
  if (!Entries || !Count || Count>RO_MAX_ENTRIES) return EFI_INVALID_PARAMETER;
  for (UINTN I=0;I<Count;I++) {
    if (!ValidPath(Entries[I].Path) || !Entries[I].Data || !Entries[I].Size ||
        Entries[I].Size>0x4000000) return EFI_INVALID_PARAMETER;
    for (UINTN J=0;J<I;J++) if (!StrCmp(Entries[I].Path,Entries[J].Path)) return EFI_INVALID_PARAMETER;
  }
  PBAM_RO_VOLUME *V=AllocateZeroPool(sizeof(*V));if (!V) return EFI_OUT_OF_RESOURCES;
  V->Magic=RO_MAGIC;V->Count=Count;CopyMem(V->Entries,Entries,Count*sizeof(*Entries));
  V->Fs.Revision=EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_REVISION;V->Fs.OpenVolume=RoOpenVolume;
  *Volume=V;return EFI_SUCCESS;
}
EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *PbamRoProtocol(PBAM_RO_VOLUME *Volume) {
  return Volume && Volume->Magic==RO_MAGIC?&Volume->Fs:NULL;
}
EFI_STATUS PbamRoDestroy(PBAM_RO_VOLUME *Volume) {
  if (!Volume || Volume->Magic!=RO_MAGIC) return EFI_INVALID_PARAMETER;
  if (Volume->Open || Volume->Handle) return EFI_ACCESS_DENIED;
  Volume->Magic=0;FreePool(Volume);return EFI_SUCCESS;
}

EFI_STATUS PbamRoInstall(PBAM_RO_VOLUME *Volume,EFI_BOOT_SERVICES *Services,EFI_HANDLE *Handle) {
  if (!Handle) return EFI_INVALID_PARAMETER;
  *Handle=NULL;
  if (!Volume || Volume->Magic!=RO_MAGIC || !Services ||
      !Services->InstallProtocolInterface || !Services->UninstallProtocolInterface)
    return EFI_INVALID_PARAMETER;
  if (Volume->Handle) return EFI_ALREADY_STARTED;
  EFI_HANDLE Owned=NULL;
  EFI_STATUS Status=Services->InstallProtocolInterface(&Owned,&gEfiSimpleFileSystemProtocolGuid,
                                                       EFI_NATIVE_INTERFACE,&Volume->Fs);
  if (EFI_ERROR(Status)) return Status;
  Volume->Services=Services;Volume->Handle=Owned;*Handle=Owned;
  return EFI_SUCCESS;
}
EFI_STATUS PbamRoUninstall(PBAM_RO_VOLUME *Volume) {
  if (!Volume || Volume->Magic!=RO_MAGIC) return EFI_INVALID_PARAMETER;
  if (!Volume->Handle) return EFI_NOT_STARTED;
  if (Volume->Open) return EFI_ACCESS_DENIED;
  EFI_STATUS Status=Volume->Services->UninstallProtocolInterface(Volume->Handle,
                           &gEfiSimpleFileSystemProtocolGuid,&Volume->Fs);
  if (EFI_ERROR(Status)) return Status;
  Volume->Handle=NULL;Volume->Services=NULL;return EFI_SUCCESS;
}

EFI_STATUS PbamRoVerifyFile(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs,CONST CHAR16 *Path,
                           CONST VOID *Expected,UINTN Size) {
  if (!Fs || !Path || !Expected || !Size || Size>SIZE_64MB) return EFI_INVALID_PARAMETER;
  EFI_FILE_PROTOCOL *Root=NULL,*File=NULL;
  EFI_FILE_INFO *Info=NULL;
  EFI_STATUS Status=Fs->OpenVolume(Fs,&Root);
  if (EFI_ERROR(Status)) return Status;
  Status=Root->Open(Root,&File,(CHAR16 *)Path,EFI_FILE_MODE_READ,0);
  if (EFI_ERROR(Status)) goto Done;
  UINTN N=0;
  Status=File->GetInfo(File,&gEfiFileInfoGuid,&N,NULL);
  if (Status!=EFI_BUFFER_TOO_SMALL || N<SIZE_OF_EFI_FILE_INFO || N>4096) {
    Status=EFI_COMPROMISED_DATA;goto Done;
  }
  Info=AllocateZeroPool(N);
  if (!Info) {Status=EFI_OUT_OF_RESOURCES;goto Done;}
  Status=File->GetInfo(File,&gEfiFileInfoGuid,&N,Info);
  if (EFI_ERROR(Status)) goto Done;
  if (Info->FileSize!=Size || (Info->Attribute&EFI_FILE_DIRECTORY)) {
    Status=EFI_COMPROMISED_DATA;goto Done;
  }
  UINT8 Buffer[4096];
  for (UINTN Offset=0;Offset<Size;) {
    N=Size-Offset;if (N>sizeof Buffer) N=sizeof Buffer;
    UINTN Requested=N;
    Status=File->Read(File,&N,Buffer);
    if (EFI_ERROR(Status)) goto Done;
    if (N!=Requested || CompareMem(Buffer,(CONST UINT8 *)Expected+Offset,N)) {
      Status=EFI_COMPROMISED_DATA;goto Done;
    }
    Offset+=N;
  }
  N=1;Status=File->Read(File,&N,Buffer);
  if (!EFI_ERROR(Status) && N) Status=EFI_COMPROMISED_DATA;
Done:
  if (Info) FreePool(Info);
  if (File) {EFI_STATUS Close=File->Close(File);if (!EFI_ERROR(Status)) Status=Close;}
  if (Root) {EFI_STATUS Close=Root->Close(Root);if (!EFI_ERROR(Status)) Status=Close;}
  return Status;
}
