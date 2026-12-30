#pragma once
/* Local DEBUG adapter around the pinned, UNMODIFIED UniXNULib Ui.c renderer.
 * Internal.h is a pinned internal API, NOT a new upstream firmware protocol.
 * Only a temporary LOCAL forwarding GOP observes status; it is not published.
 * No framebuffer read, SetMode, input, countdown, Boot(), or watchdog action.
 */
#ifndef PBAM_NATIVE_SCANOUT32
#error Upstream text probe requires guarded native BGRX32 profile
#endif
#include <Internal.h>

typedef struct {
  EFI_GRAPHICS_OUTPUT_PROTOCOL Proxy;
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Real;
  EFI_STATUS Error;
  UINTN Calls;
} PBAM_TEXT_FORWARDER;

/* Fixed original Ui.c portrait layout for this exact diagnostic config:
 * Fill, rule, title, accent, version, source, status0 fill/text, status1 fill/text.
 * Matching each write also detects a skipped AllocatePool failure in upstream
 * VOID rendering methods. This does not inspect destination pixels. */
STATIC CONST UINTN mTextWrites[][5] = {
  {EfiBltVideoFill,0,0,720,1520},
  {EfiBltVideoFill,60,1235,600,1},
  {EfiBltBufferToVideo,184,501,352,76},
  {EfiBltVideoFill,300,605,120,3},
  {EfiBltBufferToVideo,256,636,208,38},
  {EfiBltBufferToVideo,224,686,272,38},
  {EfiBltVideoFill,0,1273,720,100},
  {EfiBltBufferToVideo,216,1273,288,38},
  {EfiBltVideoFill,0,1373,720,100},
  {EfiBltBufferToVideo,240,1373,240,38}
};

STATIC EFI_STATUS EFIAPI PbamTextForwardBlt(
  EFI_GRAPHICS_OUTPUT_PROTOCOL *This, EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Buffer,
  EFI_GRAPHICS_OUTPUT_BLT_OPERATION Op, UINTN Sx, UINTN Sy, UINTN Dx, UINTN Dy,
  UINTN Width, UINTN Height, UINTN Delta
  ) {
  PBAM_TEXT_FORWARDER *F = (PBAM_TEXT_FORWARDER *)This;
  if (EFI_ERROR(F->Error)) return F->Error;
  if (F->Calls >= ARRAY_SIZE(mTextWrites) || !Buffer || Sx || Sy || Delta) {
    F->Error=EFI_INVALID_PARAMETER; return F->Error;
  }
  CONST UINTN *R=mTextWrites[F->Calls];
  if ((UINTN)Op!=R[0] || Dx!=R[1] || Dy!=R[2] || Width!=R[3] || Height!=R[4]) {
    F->Error=EFI_COMPROMISED_DATA; return F->Error;
  }
  F->Calls++;
  EFI_STATUS Status=F->Real->Blt(F->Real,Buffer,Op,Sx,Sy,Dx,Dy,Width,Height,Delta);
  if (EFI_ERROR(Status)) F->Error=Status;
  return Status;
}

__attribute__((noinline)) STATIC EFI_STATUS PbamProbeUpstreamText(
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop
  ) {
  if(!Gop || !Gop->Blt || !Gop->Mode || !Gop->Mode->Info)return EFI_NOT_READY;
  EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE *Mode=Gop->Mode;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Info=Mode->Info;
  if(Mode->MaxMode!=1 || Mode->Mode!=0 || Mode->SizeOfInfo!=sizeof(*Info) ||
     Mode->FrameBufferBase!=0x90001000ULL || Mode->FrameBufferSize!=4377600 ||
     Info->Version || Info->HorizontalResolution!=720 || Info->VerticalResolution!=1520 ||
     Info->PixelsPerScanLine!=720 || Info->PixelFormat!=PixelBlueGreenRedReserved8BitPerColor ||
     Info->PixelInformation.RedMask || Info->PixelInformation.GreenMask ||
     Info->PixelInformation.BlueMask || Info->PixelInformation.ReservedMask)return EFI_UNSUPPORTED;
  UNIXNU_CONFIG Config;
  UNIXNU_UI Ui;
  ZeroMem(&Config,sizeof Config);
  Config.Console=UniXNUConsoleGraphics;
  Config.Title=L"PBAM00 UEFI";
  Config.SourceLabel=L"UniXNU native GOP";
  Config.Scale=3;
  Config.Layout=UniXNULayoutPortrait;
  Config.Theme=UniXNUThemeDefault;
  Config.ShowLogo=FALSE;
  /* No menu entries and no UniXNUMenuRun: this cannot boot/reset by selection. */
  UniXNUUiInit(&Config,&Ui);
  if(Ui.Mode!=UniXNUUiGraphics || Ui.Gop!=Gop || Ui.Width!=720 || Ui.Height!=1520 ||
     Ui.Scale!=3 || !Ui.Portrait || Ui.Theme!=UniXNUThemeDefault || Ui.Margin!=60)
    return EFI_NOT_READY;
  PBAM_TEXT_FORWARDER Forward;
  ZeroMem(&Forward,sizeof Forward);
  Forward.Real=Gop;
  Forward.Proxy.Blt=PbamTextForwardBlt;
  Forward.Proxy.Mode=Gop->Mode;
  Ui.Gop=&Forward.Proxy;
  UniXNUUiDrawFrame(&Ui,&Config);
  if(EFI_ERROR(Forward.Error))return Forward.Error;
  UniXNUUiDrawStatus(&Ui,0,L"UEFI GOP TEXT TEST");
  if(EFI_ERROR(Forward.Error))return Forward.Error;
  UniXNUUiDrawStatus(&Ui,1,L"XNU NOT STARTED");
  if(EFI_ERROR(Forward.Error))return Forward.Error;
  return Forward.Calls==ARRAY_SIZE(mTextWrites) ? EFI_SUCCESS : EFI_OUT_OF_RESOURCES;
}
