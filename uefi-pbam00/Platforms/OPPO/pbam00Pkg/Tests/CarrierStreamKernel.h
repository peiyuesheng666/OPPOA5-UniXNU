// SPDX-License-Identifier: BSD-2-Clause-Patent
// Local DEBUG experiment; included after the bounded stream header parser.
#if !defined(PBAM_STREAM_KERNEL_EXPERIMENT) || defined(MDEPKG_NDEBUG)
#error Explicit DEBUG streaming-kernel experiment required
#endif

#define PBAM_STREAM_CHUNK       SIZE_64KB
#define PBAM_STREAM_HEADER_MAX  SIZE_128KB

STATIC
EFI_STATUS
__attribute__((noinline))
PbamStreamReadExact (EFI_FILE_PROTOCOL *File, VOID *Buffer, UINTN Bytes)
{
  EFI_STATUS Status;
  UINTN Done;
  UINTN Asked;
  UINTN Actual;

  Done = 0;
  while (Done < Bytes) {
    Asked = MIN (Bytes - Done, PBAM_STREAM_CHUNK);
    Actual = Asked;
    Status = File->Read (File, &Actual, (UINT8 *)Buffer + Done);
    if (EFI_ERROR (Status)) { return Status; }
    if ((Actual == 0) || (Actual > Asked)) { return EFI_DEVICE_ERROR; }
    Done += Actual;
  }
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
__attribute__((noinline))
PbamOpenStreamKernel (
  EFI_FILE_PROTOCOL *Root,
  CONST CHAR16 *Path,
  EFI_FILE_PROTOCOL **OutFile,
  UINTN *FileBytes,
  KERNEL *Kernel
  )
{
  EFI_STATUS Status;
  EFI_FILE_PROTOCOL *File;
  EFI_FILE_INFO *Info;
  UINTN InfoBytes;
  UINTN InfoCapacity;
  UINTN HeaderBytes;
  UINT8 Prefix[32];
  UINT8 *Header;

  File = NULL;
  Info = NULL;
  Header = NULL;
  *OutFile = NULL;
  *FileBytes = 0;
  ZeroMem (Kernel, sizeof (*Kernel));
  Status = Root->Open (Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (Status)) { return Status; }
  InfoBytes = 0;
  Status = File->GetInfo (File, &gEfiFileInfoGuid, &InfoBytes, NULL);
  if ((Status != EFI_BUFFER_TOO_SMALL) || (InfoBytes < SIZE_OF_EFI_FILE_INFO) ||
      (InfoBytes > SIZE_64KB)) { Status = EFI_LOAD_ERROR; goto Done; }
  InfoCapacity = InfoBytes;
  Info = AllocatePool (InfoCapacity);
  if (Info == NULL) { Status = EFI_OUT_OF_RESOURCES; goto Done; }
  Status = File->GetInfo (File, &gEfiFileInfoGuid, &InfoBytes, Info);
  if (EFI_ERROR (Status)) { goto Done; }
  if ((InfoBytes < SIZE_OF_EFI_FILE_INFO) || (InfoBytes > InfoCapacity) ||
      (Info->Size < SIZE_OF_EFI_FILE_INFO) || (Info->Size > InfoBytes) ||
      ((Info->Attribute & EFI_FILE_DIRECTORY) != 0) ||
      (Info->FileSize < sizeof (Prefix)) || (Info->FileSize > KERNEL_LIMIT)) {
    Status = EFI_LOAD_ERROR;
    goto Done;
  }
  *FileBytes = (UINTN)Info->FileSize;
  FreePool (Info);
  Info = NULL;
  Status = PbamStreamReadExact (File, Prefix, sizeof (Prefix));
  if (EFI_ERROR (Status)) { goto Done; }
  // Deliberately scoped to a standalone MH_EXECUTE. Collections need a
  // separate indexed-header implementation; never accept them incompletely.
  if ((U32 (Prefix) != 0xfeedfacf) || (U32 (Prefix + 12) != 2)) {
    Status = EFI_UNSUPPORTED;
    goto Done;
  }
  if ((U32 (Prefix + 20) > PBAM_STREAM_HEADER_MAX - sizeof (Prefix)) ||
      (U32 (Prefix + 20) > *FileBytes - sizeof (Prefix))) {
    Status = EFI_LOAD_ERROR;
    goto Done;
  }
  HeaderBytes = sizeof (Prefix) + U32 (Prefix + 20);
  Header = AllocatePool (HeaderBytes);
  if (Header == NULL) { Status = EFI_OUT_OF_RESOURCES; goto Done; }
  Status = File->SetPosition (File, 0);
  if (EFI_ERROR (Status)) { goto Done; }
  Status = PbamStreamReadExact (File, Header, HeaderBytes);
  if (EFI_ERROR (Status)) { goto Done; }
  if (CompareMem (Header, Prefix, sizeof (Prefix)) != 0) { Status = EFI_LOAD_ERROR; goto Done; }
  // Buffer bounds and logical file bounds MUST be distinct.
  Status = PbamParseStreamHeader (Header, HeaderBytes, *FileBytes, 0, Kernel);
  if (EFI_ERROR (Status)) { goto Done; }
  *OutFile = File;
  File = NULL;
Done:
  if (Header != NULL) { FreePool (Header); }
  if (Info != NULL) { FreePool (Info); }
  if (File != NULL) { File->Close (File); }
  if (EFI_ERROR (Status)) {
    *FileBytes = 0;
    ZeroMem (Kernel, sizeof (*Kernel));
  }
  return Status;
}

STATIC
EFI_STATUS
__attribute__((noinline))
PbamStreamKernelSegments (
  EFI_FILE_PROTOCOL *File,
  UINTN FileBytes,
  CONST KERNEL *Kernel,
  EFI_PHYSICAL_ADDRESS Address,
  UINTN DestinationBytes
  )
{
  EFI_STATUS Status;
  UINTN Index;
  UINT64 Delta;
  CONST SEGMENT *Segment;

  if ((Kernel->Count == 0) || (Kernel->Count > MAX_SEGMENTS) ||
      (Address > MAX_UINTN) || (DestinationBytes > MAX_UINTN - Address)) { return EFI_LOAD_ERROR; }
  // Check every extent before the first read/write, including later segments.
  for (Index = 0; Index < Kernel->Count; Index++) {
    Segment = &Kernel->Segments[Index];
    if (Segment->Address < Kernel->Base) { return EFI_LOAD_ERROR; }
    Delta = Segment->Address - Kernel->Base;
    if ((Delta > DestinationBytes) || (Segment->Size > DestinationBytes - Delta) ||
        (Segment->FileSize > Segment->Size) || (Segment->FileOffset > FileBytes) ||
        (Segment->FileSize > FileBytes - Segment->FileOffset)) { return EFI_LOAD_ERROR; }
  }
  for (Index = 0; Index < Kernel->Count; Index++) {
    Segment = &Kernel->Segments[Index];
    if (Segment->FileSize == 0) { continue; }
    Status = File->SetPosition (File, Segment->FileOffset);
    if (EFI_ERROR (Status)) { return Status; }
    Status = PbamStreamReadExact (File, (VOID *)(UINTN)(Address + Segment->Address - Kernel->Base),
                                  (UINTN)Segment->FileSize);
    if (EFI_ERROR (Status)) { return Status; }
  }
  return EFI_SUCCESS;
}
