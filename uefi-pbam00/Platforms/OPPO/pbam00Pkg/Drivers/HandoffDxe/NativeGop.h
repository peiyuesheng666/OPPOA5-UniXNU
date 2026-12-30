#pragma once
/* Debug native BGRX32 framebuffer GOP. Direct real framebuffer, NOT a shadow.
 * Hardware format was requested by same-boot guarded BootShim; descriptor and
 * identity mappings are required. Publication is NOT latch/visible scanout proof.
 * Write-only Blt subset: Fill/BufferToVideo. VideoToBuffer/VideoToVideo explicitly
 * return EFI_UNSUPPORTED because pixel readback is prohibited for this project.
 * DarwinBoot consumes actual FrameBufferBase/stride without Blt read operations.
 */
#ifndef PBAM_NATIVE_SCANOUT32
#error Native GOP requires explicit native32 debug profile
#endif
#include <Protocol/GraphicsOutput.h>
#include "../../Sec/SplashHandoff.h"
STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL mNativeGop;
STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE mNativeGopMode;
STATIC EFI_GRAPHICS_OUTPUT_MODE_INFORMATION mNativeGopInfo;
STATIC EFI_BOOT_SERVICES *mNativeGopBs;
STATIC BOOLEAN mNativeGopAttempted;
__attribute__((noinline)) STATIC BOOLEAN NativeGopMapped(VOID) {
 UINT64 El,Control,Par;
 __asm__ volatile("mrs %0, CurrentEL":"=r"(El)::"memory");
 if(El!=4)return FALSE;
 __asm__ volatile("mrs %0, sctlr_el1":"=r"(Control)::"memory");
 if((Control&0x1005)!=0x1005)return FALSE;
 for(UINTN Page=PBAM_SPLASH_BASE;Page<PBAM_SPLASH_BASE+PBAM_SPLASH_MAP_BYTES;Page+=EFI_PAGE_SIZE) {
  __asm__ volatile("at s1e1w, %1\n isb\n mrs %0, par_el1":"=r"(Par):"r"(Page):"memory");
  if((Par&1) || (Par&0x0000fffffffff000ULL)!=Page || (Par>>56)!=0)return FALSE;
 }
 return TRUE;
}
STATIC EFI_STATUS EFIAPI NativeGopQuery(EFI_GRAPHICS_OUTPUT_PROTOCOL *This,UINT32 Mode,
 UINTN *Size,EFI_GRAPHICS_OUTPUT_MODE_INFORMATION **Info) {
 if(This!=&mNativeGop || !Size || !Info)return EFI_INVALID_PARAMETER;
 *Size=0;*Info=NULL;
 if(Mode!=0)return EFI_INVALID_PARAMETER;
 EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Copy=NULL;
 EFI_STATUS Status=mNativeGopBs->AllocatePool(EfiBootServicesData,sizeof(*Copy),(VOID **)&Copy);
 if(EFI_ERROR(Status))return Status;
 CopyMem(Copy,&mNativeGopInfo,sizeof(*Copy));*Info=Copy;*Size=sizeof(*Copy);return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI NativeGopBlt(EFI_GRAPHICS_OUTPUT_PROTOCOL *This,EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Buffer,
 EFI_GRAPHICS_OUTPUT_BLT_OPERATION Op,UINTN Sx,UINTN Sy,UINTN Dx,UINTN Dy,
 UINTN Width,UINTN Height,UINTN Delta) {
 if(This!=&mNativeGop || Op>=EfiGraphicsOutputBltOperationMax)return EFI_INVALID_PARAMETER;
 if(Op==EfiBltVideoToBltBuffer || Op==EfiBltVideoToVideo)return EFI_UNSUPPORTED;
 if(!Buffer || !Width || !Height || Dx>=720 || Dy>=1520 || Width>720-Dx || Height>1520-Dy)
  return EFI_INVALID_PARAMETER;
 if(Op!=EfiBltVideoFill && Op!=EfiBltBufferToVideo)return EFI_INVALID_PARAMETER;
 if(Op==EfiBltBufferToVideo) {
  if(Sx>MAX_UINTN/4-Width)return EFI_INVALID_PARAMETER;
  if(!Delta)Delta=Width*4;
  if(Delta%4 || Delta<(Sx+Width)*4 || Sy>MAX_UINTN-Height)return EFI_INVALID_PARAMETER;
  if(Sy+Height-1>MAX_UINTN/Delta)return EFI_INVALID_PARAMETER;
  UINTN Last=(Sy+Height-1)*Delta;
  if(Last>MAX_UINTN-(Sx+Width)*4 || (UINTN)Buffer>MAX_UINTN-Last-(Sx+Width)*4)return EFI_INVALID_PARAMETER;
 }
 if(!NativeGopMapped())return EFI_DEVICE_ERROR;
 for(UINTN Y=0;Y<Height;Y++)for(UINTN X=0;X<Width;X++) {
  CONST EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Source=Buffer;
  if(Op==EfiBltBufferToVideo)Source=(CONST VOID *)((UINTN)Buffer+(Sy+Y)*Delta+(Sx+X)*4);
  UINT32 Word=Source->Blue | ((UINT32)Source->Green<<8) | ((UINT32)Source->Red<<16);
  UINTN Address=PBAM_SPLASH_BASE+(Dy+Y)*PBAM_SPLASH_STRIDE+(Dx+X)*4;
  *(volatile UINT32 *)Address=Word;
 }
 __asm__ volatile("dsb sy":::"memory");return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI NativeGopSet(EFI_GRAPHICS_OUTPUT_PROTOCOL *This,UINT32 Mode) {
 if(This!=&mNativeGop)return EFI_INVALID_PARAMETER;
 if(Mode!=0)return EFI_UNSUPPORTED;
 EFI_GRAPHICS_OUTPUT_BLT_PIXEL Black={0,0,0,0};
 return NativeGopBlt(This,&Black,EfiBltVideoFill,0,0,0,0,720,1520,0);
}
__attribute__((noinline)) STATIC EFI_STATUS NativeGopConfigure(EFI_BOOT_SERVICES *Bs,CONST PbamSplashPlan *Plan) {
 if(!Bs || !Plan || Plan->base!=PBAM_SPLASH_BASE || Plan->bytes!=PBAM_SPLASH_BYTES ||
  Plan->mapped_bytes!=PBAM_SPLASH_MAP_BYTES || Plan->stride!=PBAM_SPLASH_STRIDE ||
  Plan->width!=720 || Plan->height!=1520)return EFI_INVALID_PARAMETER;
 mNativeGopInfo.Version=0;mNativeGopInfo.HorizontalResolution=720;mNativeGopInfo.VerticalResolution=1520;
 mNativeGopInfo.PixelFormat=PixelBlueGreenRedReserved8BitPerColor;
 ZeroMem(&mNativeGopInfo.PixelInformation,sizeof(mNativeGopInfo.PixelInformation));
 mNativeGopInfo.PixelsPerScanLine=720;
 mNativeGopMode.MaxMode=1;mNativeGopMode.Mode=0;mNativeGopMode.Info=&mNativeGopInfo;
 mNativeGopMode.SizeOfInfo=sizeof(mNativeGopInfo);mNativeGopMode.FrameBufferBase=Plan->base;
 mNativeGopMode.FrameBufferSize=Plan->bytes;
 mNativeGop.QueryMode=NativeGopQuery;mNativeGop.SetMode=NativeGopSet;mNativeGop.Blt=NativeGopBlt;
 mNativeGop.Mode=&mNativeGopMode;mNativeGopBs=Bs;
 return EFI_SUCCESS;
}
__attribute__((noinline)) STATIC EFI_STATUS DxeNativeGop(EFI_HANDLE Image,EFI_BOOT_SERVICES *Bs) {
 if(mNativeGopAttempted)return EFI_ALREADY_STARTED;
 mNativeGopAttempted=TRUE;
 volatile unsigned *Log=(volatile unsigned *)(UINTN)BOARD_LOG;
 PbamSplashPlan Splash;
 if(!PbamSplashRead(Log,EFI_PAGE_SIZE/sizeof(unsigned),Log[18],Log[19],&Splash) ||
  !NativeGopMapped())return EFI_DEVICE_ERROR;
 EFI_STATUS Status=NativeGopConfigure(Bs,&Splash);
 if(EFI_ERROR(Status))return Status;
 Status=Bs->InstallProtocolInterface(&Image,&gEfiGraphicsOutputProtocolGuid,EFI_NATIVE_INTERFACE,&mNativeGop);
 if(EFI_ERROR(Status))return Status;
 EFI_GRAPHICS_OUTPUT_PROTOCOL *Published=NULL;
 Status=Bs->HandleProtocol(Image,&gEfiGraphicsOutputProtocolGuid,(VOID **)&Published);
 if(EFI_ERROR(Status) || Published!=&mNativeGop)return EFI_DEVICE_ERROR;
 return EFI_SUCCESS;
}
