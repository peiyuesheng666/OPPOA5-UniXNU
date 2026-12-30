/* Local experimental source producer. Never selected by the default profile. */
#include "FvPayload.h"
#include <Pi/PiFirmwareVolume.h>
#include <Pi/PiFirmwareFile.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Library/PrePiLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Guid/FdtHob.h>
#include <libfdt.h>
STATIC CONST EFI_GUID Carrier={0x6c499204,0x5862,0x486d,{0xb2,0x98,0xd7,0xc5,0x47,0x42,0x1c,0xd0}};
STATIC CONST EFI_GUID Ffs2={0x8c8ce578,0x8a3d,0x4f1c,{0x99,0x35,0x89,0x61,0x85,0xc3,0x2d,0xd3}};
STATIC CONST EFI_GUID Entry={0xdaee82e6,0x8090,0x4e72,{0xbf,0xb9,0x78,0xc1,0x3c,0xd4,0xe3,0x59}};
STATIC UINT32 Size24(CONST UINT8 *P) {return P[0]|((UINT32)P[1]<<8)|((UINT32)P[2]<<16);}
STATIC BOOLEAN Disjoint(UINT64 A,UINT64 N,UINT64 B,UINT64 M) {
  return N && M && A+N>A && B+M>B && (A+N<=B || B+M<=A);
}
STATIC BOOLEAN Contains(UINT64 A,UINT64 N,UINT64 B,UINT64 M) {
  return N && M && A+N>A && B+M>B && B>=A && B+M<=A+N;
}
__attribute__((noinline)) EFI_STATUS PbamFindFvPayload(CONST VOID *Buffer, UINTN Bytes, CONST VOID **Data, UINTN *Size) {
  if(!Data || !Size)return EFI_INVALID_PARAMETER;
  *Data=NULL;*Size=0;
  if(!Buffer || ((UINTN)Buffer&7) || Bytes<72 || Bytes>SIZE_1MB)return EFI_INVALID_PARAMETER;
  CONST UINT8 *Raw=Buffer;
  CONST EFI_FIRMWARE_VOLUME_HEADER *Fv=Buffer;
  if(Fv->Signature!=EFI_FVH_SIGNATURE || Fv->FvLength!=Bytes ||
    !CompareGuid(&Fv->FileSystemGuid,&Ffs2) || Fv->Revision!=2 || Fv->Reserved[0] ||
    !(Fv->Attributes&EFI_FVB2_ERASE_POLARITY) || Fv->ExtHeaderOffset ||
    Fv->HeaderLength<72 || Fv->HeaderLength>4096 || Fv->HeaderLength>Bytes ||
    (Fv->HeaderLength&1))return EFI_COMPROMISED_DATA;
  UINT16 Sum16=0;for(UINTN I=0;I<Fv->HeaderLength;I+=2)Sum16+=(UINT16)(Raw[I]|Raw[I+1]<<8);
  if(Sum16)return EFI_COMPROMISED_DATA;
  UINTN Block=56;UINT64 Total=0;
  for(;;Block+=8) {
    if(Block+8>Fv->HeaderLength)return EFI_COMPROMISED_DATA;
    UINT32 Count=ReadUnaligned32((CONST UINT32 *)(Raw+Block));
    UINT32 Unit=ReadUnaligned32((CONST UINT32 *)(Raw+Block+4));
    if(!Count && !Unit)break;
    if(!Count || !Unit || (UINT64)Count*Unit>Bytes-Total)return EFI_COMPROMISED_DATA;
    Total+=(UINT64)Count*Unit;
  }
  if(Total!=Bytes)return EFI_COMPROMISED_DATA;
  CONST VOID *Found=NULL;UINTN FoundSize=0;EFI_PEI_FILE_HANDLE Target=NULL;
  UINTN Pos=ALIGN_VALUE(Fv->HeaderLength,8),Matches=0;
  while(Pos<Bytes) {
    BOOLEAN Erased=TRUE;
    for(UINTN I=Pos;I<Bytes;I++)if(Raw[I]!=0xff){Erased=FALSE;break;}
    if(Erased)break;
    if(Bytes-Pos<24)return EFI_COMPROMISED_DATA;
    CONST UINT8 *H=Raw+Pos;UINT32 Length=Size24(H+20);
    if((H[19]&FFS_ATTRIB_LARGE_FILE) || Length<24 || Length==0xffffff || Length>Bytes-Pos)
      return EFI_COMPROMISED_DATA;
    UINT8 Sum=0;for(UINTN I=0;I<24;I++)Sum+=H[I];
    Sum-=(UINT8)(H[17]+H[23]);
    UINT8 State=(UINT8)~H[23],Highest=0x80;
    while(Highest && !(Highest&State))Highest>>=1;
    if(Sum || Highest!=EFI_FILE_DATA_VALID)return EFI_COMPROMISED_DATA;
    Sum=H[17];
    if(H[19]&FFS_ATTRIB_CHECKSUM) {
      for(UINTN I=24;I<Length;I++)Sum+=H[I];
      if(Sum)return EFI_COMPROMISED_DATA;
    } else if(Sum!=FFS_FIXED_CHECKSUM)return EFI_COMPROMISED_DATA;
    if(CompareGuid((CONST EFI_GUID *)H,&Carrier)) {
      if(++Matches!=1 || H[18]!=EFI_FV_FILETYPE_FREEFORM || !(H[19]&FFS_ATTRIB_FIXED) ||
         !(H[19]&FFS_ATTRIB_CHECKSUM))return EFI_COMPROMISED_DATA;
      Target=(VOID *)H;UINTN P=Pos+24,End=Pos+Length,Raws=0;
      while(P<End) {
        if(End-P<4)return EFI_COMPROMISED_DATA;
        UINT32 N=Size24(Raw+P);
        if(N<4 || N==0xffffff || N>End-P)return EFI_COMPROMISED_DATA;
        if(Raw[P+3]==EFI_SECTION_RAW) {
          if(++Raws!=1)return EFI_COMPROMISED_DATA;
          Found=Raw+P+4;FoundSize=N-4;
        } else if(Raw[P+3]!=EFI_SECTION_FREEFORM_SUBTYPE_GUID)return EFI_UNSUPPORTED;
        P=ALIGN_VALUE(P+N,4);
      }
      if(P!=ALIGN_VALUE(End,4) || Raws!=1 || !FoundSize || FoundSize>SIZE_256KB ||
        (((UINTN)Found|FoundSize)&EFI_PAGE_MASK))return EFI_COMPROMISED_DATA;
    }
    Pos=ALIGN_VALUE(Pos+Length,8);if(Pos>Bytes)return EFI_COMPROMISED_DATA;
  }
  if(Matches!=1)return EFI_NOT_FOUND;
  /* Original Mu PrePi consumer on the already bounded/validated stream. */
  EFI_PEI_FILE_HANDLE File=NULL;VOID *Section=NULL;
  EFI_STATUS Status=FfsFindFileByName(&Carrier,(VOID *)Buffer,&File);
  if(EFI_ERROR(Status) || File!=Target)return EFI_COMPROMISED_DATA;
  Status=FfsFindSectionData(EFI_SECTION_RAW,File,&Section);
  if(EFI_ERROR(Status) || Section!=Found)return EFI_COMPROMISED_DATA;
  *Data=Found;*Size=FoundSize;return EFI_SUCCESS;
}
__attribute__((noinline)) EFI_STATUS PbamStageFvPayload(CONST VOID *Fv, UINTN Bytes, VOID *Copy,
                             UINTN CopyBytes, PBAM_FV_PAYLOAD *Plan) {
  if(!Plan)return EFI_INVALID_PARAMETER;
  ZeroMem(Plan,sizeof *Plan);
  CONST VOID *Source;UINTN Size;
  EFI_STATUS Status=PbamFindFvPayload(Fv,Bytes,&Source,&Size);
  if(EFI_ERROR(Status))return Status;
  if(!Copy || ((UINTN)Copy&EFI_PAGE_MASK) || CopyBytes<40 || CopyBytes>SIZE_2MB ||
    fdt_check_full(Copy,CopyBytes) || fdt_totalsize(Copy)!=CopyBytes)return EFI_INVALID_PARAMETER;
  int Chosen=fdt_path_offset(Copy,"/chosen"),Widths[2];
  CONST CHAR8 *Names[]={"linux,initrd-start","linux,initrd-end"};
  if(Chosen<0)return EFI_NOT_FOUND;
  for(UINTN I=0;I<2;I++) {
    if(!fdt_getprop(Copy,Chosen,Names[I],&Widths[I]) || (Widths[I]!=4 && Widths[I]!=8))
      return EFI_UNSUPPORTED;
  }
  EFI_HOB_HANDOFF_INFO_TABLE *Hit=GetHobList();
  if(!Hit || ((UINTN)Hit&7) || Hit->Header.HobType!=EFI_HOB_TYPE_HANDOFF ||
    Hit->Header.HobLength!=sizeof *Hit || Hit->EfiMemoryBottom!=(UINTN)Hit ||
    Hit->EfiMemoryTop<=Hit->EfiMemoryBottom || Hit->EfiEndOfHobList<(UINTN)Hit+sizeof *Hit ||
    Hit->EfiEndOfHobList>Hit->EfiMemoryTop-sizeof(EFI_HOB_GENERIC_HEADER) ||
    Hit->EfiFreeMemoryBottom!=Hit->EfiEndOfHobList+sizeof(EFI_HOB_GENERIC_HEADER) ||
    Hit->EfiFreeMemoryTop>Hit->EfiMemoryTop || Hit->EfiFreeMemoryBottom>Hit->EfiFreeMemoryTop ||
    !Disjoint((UINTN)Fv,Bytes,Hit->EfiMemoryBottom,Hit->EfiMemoryTop-Hit->EfiMemoryBottom))
      return EFI_ACCESS_DENIED;
  /* Match the unchanged real PrePi allocator's runtime granularity exactly.
   * Preflight all pages + the allocation HOB + standard GUID HOB before calls. */
  UINTN Reserved=ALIGN_VALUE(Size,RUNTIME_PAGE_ALLOCATION_GRANULARITY);
  UINT64 Top=Hit->EfiFreeMemoryTop&~(UINT64)(RUNTIME_PAGE_ALLOCATION_GRANULARITY-1);
  if(Top<Reserved || Top-Reserved<Hit->EfiFreeMemoryBottom ||
    Top-Reserved-Hit->EfiFreeMemoryBottom<sizeof(EFI_HOB_MEMORY_ALLOCATION)+sizeof(EFI_HOB_GUID_TYPE)+sizeof(UINT64))
      return EFI_OUT_OF_RESOURCES;
  UINT64 Base=Top-Reserved,Tree=(UINTN)Copy;
  if(Base+Reserved>MAX_UINT32 || !Disjoint(Base,Reserved,Tree,CopyBytes))return EFI_ACCESS_DENIED;
  UINTN Arena=0,VolumeResource=0,Volume=0,TreeAllocation=0,TreeGuid=0;
  for(EFI_HOB_GENERIC_HEADER *H=(VOID *)Hit;;H=GET_NEXT_HOB(H)) {
    if((UINTN)H>Hit->EfiEndOfHobList || H->HobLength<sizeof *H || (H->HobLength&7))return EFI_COMPROMISED_DATA;
    if((UINTN)H==Hit->EfiEndOfHobList) {
      if(H->HobType!=EFI_HOB_TYPE_END_OF_HOB_LIST || H->HobLength!=sizeof *H)return EFI_COMPROMISED_DATA;
      break;
    }
    if(H->HobType==EFI_HOB_TYPE_END_OF_HOB_LIST || H->HobLength>Hit->EfiEndOfHobList-(UINTN)H ||
      (H->HobType==EFI_HOB_TYPE_HANDOFF && H!=(VOID *)Hit))return EFI_COMPROMISED_DATA;
    if(H->HobType==EFI_HOB_TYPE_RESOURCE_DESCRIPTOR) {
      EFI_HOB_RESOURCE_DESCRIPTOR *R=(VOID *)H;
      if(H->HobLength<sizeof *R || !R->ResourceLength || R->PhysicalStart+R->ResourceLength<=R->PhysicalStart)return EFI_COMPROMISED_DATA;
      if(R->ResourceType==EFI_RESOURCE_SYSTEM_MEMORY && R->PhysicalStart==Hit->EfiMemoryBottom &&
        R->ResourceLength==Hit->EfiMemoryTop-Hit->EfiMemoryBottom)Arena++;
      else if(!Disjoint(R->PhysicalStart,R->ResourceLength,Base,Reserved))return EFI_ACCESS_DENIED;
      if(R->ResourceType==EFI_RESOURCE_FIRMWARE_DEVICE && R->PhysicalStart==(UINTN)Fv && R->ResourceLength==Bytes)VolumeResource++;
    } else if(H->HobType==EFI_HOB_TYPE_MEMORY_ALLOCATION) {
      EFI_HOB_MEMORY_ALLOCATION *A=(VOID *)H;
      if(H->HobLength<sizeof *A)return EFI_COMPROMISED_DATA;
      UINT64 Address=A->AllocDescriptor.MemoryBaseAddress,Length=A->AllocDescriptor.MemoryLength;
      if(!Disjoint(Address,Length,Base,Reserved))return EFI_ACCESS_DENIED;
      if(Contains(Address,Length,Tree,CopyBytes) && Address>=Hit->EfiFreeMemoryTop &&
        (A->AllocDescriptor.MemoryType==EfiBootServicesData || A->AllocDescriptor.MemoryType==EfiReservedMemoryType))TreeAllocation++;
    } else if(H->HobType==EFI_HOB_TYPE_FV) {
      EFI_HOB_FIRMWARE_VOLUME *V=(VOID *)H;
      if(H->HobLength<sizeof *V)return EFI_COMPROMISED_DATA;
      if(V->BaseAddress==(UINTN)Fv && V->Length==Bytes)Volume++;
    } else if(H->HobType==EFI_HOB_TYPE_GUID_EXTENSION) {
      EFI_HOB_GUID_TYPE *G=(VOID *)H;
      if(H->HobLength<sizeof *G)return EFI_COMPROMISED_DATA;
      if(CompareGuid(&G->Name,&Entry))return EFI_ALREADY_STARTED;
      if(CompareGuid(&G->Name,&gFdtHobGuid)) {
        if(GET_GUID_HOB_DATA_SIZE(G)!=sizeof Tree || CompareMem(GET_GUID_HOB_DATA(G),&Tree,sizeof Tree))return EFI_COMPROMISED_DATA;
        TreeGuid++;
      }
    }
  }
  if(Arena!=1 || VolumeResource!=1 || Volume!=1 || TreeAllocation!=1 || TreeGuid!=1)return EFI_NOT_READY;
  VOID *Allocation=AllocateReservedPages(EFI_SIZE_TO_PAGES(Size));
  if((UINTN)Allocation!=Base)return EFI_DEVICE_ERROR; /* unexpected mutation: stop, no rollback claim */
  ZeroMem(Allocation,Reserved);CopyMem(Allocation,Source,Size);
  for(UINTN I=0;I<2;I++) {
    UINT64 Address=Base+(I?Size:0);fdt64_t Wide=cpu_to_fdt64(Address);fdt32_t Narrow=cpu_to_fdt32((UINT32)Address);
    if(fdt_setprop_inplace(Copy,Chosen,Names[I],Widths[I]==8?(VOID *)&Wide:(VOID *)&Narrow,Widths[I]))return EFI_DEVICE_ERROR;
  }
  if(!BuildGuidDataHob(&Entry,&Tree,sizeof Tree))return EFI_OUT_OF_RESOURCES;
  Plan->Source=(UINTN)Source;Plan->Bytes=Size;Plan->Allocation=Base;Plan->ReservedBytes=Reserved;Plan->Fdt=Tree;
  return EFI_SUCCESS;
}
