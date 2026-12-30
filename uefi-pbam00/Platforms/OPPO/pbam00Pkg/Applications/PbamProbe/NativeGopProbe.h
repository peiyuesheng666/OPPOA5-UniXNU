#pragma once
/* Explicit native DEBUG EFI application test. Uses the published real GOP,
 * never a raw framebuffer pointer or read operation. Success is only Blt
 * return status, NOT independent scanout evidence. No SetMode/clear/rollback. */
#include <Protocol/GraphicsOutput.h>
__attribute__((noinline)) STATIC EFI_STATUS PbamProbeNativeGop(EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop) {
 if(!Gop || !Gop->Blt || !Gop->Mode || !Gop->Mode->Info)return EFI_NOT_READY;
 EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE *Mode=Gop->Mode;
 EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Info=Mode->Info;
 if(Mode->MaxMode!=1 || Mode->Mode!=0 || Mode->SizeOfInfo!=sizeof(*Info) ||
    Mode->FrameBufferBase!=0x90001000ULL || Mode->FrameBufferSize!=4377600 ||
    Info->Version || Info->HorizontalResolution!=720 || Info->VerticalResolution!=1520 ||
    Info->PixelsPerScanLine!=720 || Info->PixelFormat!=PixelBlueGreenRedReserved8BitPerColor ||
    Info->PixelInformation.RedMask || Info->PixelInformation.GreenMask ||
    Info->PixelInformation.BlueMask || Info->PixelInformation.ReservedMask)return EFI_UNSUPPORTED;
 /* Distinct from Shim RGB/U: yellow outer frame plus cyan/magenta/white
  * horizontal bars below U. BGRX8 colors, exact bounded rectangles. */
 static CONST UINTN Rects[][4]={{32,32,656,16},{32,1472,656,16},{32,48,16,1424},{672,48,16,1424},
                              {96,1008,528,64},{96,1104,528,64},{96,1200,528,64}};
 static CONST EFI_GRAPHICS_OUTPUT_BLT_PIXEL Colors[]={{0,255,255,0},{255,255,0,0},
                                                   {255,0,255,0},{255,255,255,0}};
 for(UINTN I=0;I<sizeof(Rects)/sizeof(Rects[0]);I++) {
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Pixel=Colors[I<4?0:I-3];
  EFI_STATUS Status=Gop->Blt(Gop,&Pixel,EfiBltVideoFill,0,0,Rects[I][0],Rects[I][1],Rects[I][2],Rects[I][3],0);
  if(EFI_ERROR(Status))return Status;
 }
 return EFI_SUCCESS;
}
