// QEMU-only read-only fixture for the upstream UniXNU config reader.
// No BlockIo, persistent variables, host directories, or USB devices.
#include <Uefi.h>
#include <Protocol/SerialIo.h>
#include <Protocol/SimpleFileSystem.h>
#include <Guid/FileInfo.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>

#include "../../Sec/QemuLayout.h"
#ifdef PBAM_XNU_REPLAY
#define Macho ((CONST UINT8 *)0x61010000)
#define Adt ((CONST UINT8 *)0x61000004)
#define MACHO_BYTES 17757768
#define ADT_BYTES (*(CONST UINT32 *)0x61000000)
#ifdef PBAM_ROOT_REPLAY
#define CMD "debug=0x8 serial=3 -v cpus=1 rd=md0"
#else
#define CMD "debug=0x8 serial=3 -v cpus=1"
#endif
#else
#include "Diagnostic.inc"
#define MACHO_BYTES sizeof Macho
#define ADT_BYTES sizeof Adt
#define CMD "pbam00.diag=1"
#endif
STATIC CONST CHAR8 Config[] =
  "version = 1\n[boot]\ntimeout = 0\ndefault = \"pbam00-diag\"\n"
  "[[entry]]\nid = \"pbam00-diag\"\ntitle = \"PBAM00 QEMU Mach-O\"\n"
#ifdef PBAM_ROOT_REPLAY
  "initrd = \"root.img\"\n"
#endif
  "type = \"xnu\"\npath = \"kernel.macho\"\nargs = \"" CMD "\"\n";
STATIC UINTN Position, Length;
STATIC CONST UINT8 *Data;
STATIC CONST CHAR16 *Name;
STATIC EFI_STATUS EFIAPI Close (EFI_FILE_PROTOCOL *This) { return EFI_SUCCESS; }
STATIC EFI_STATUS EFIAPI Info (EFI_FILE_PROTOCOL *This, EFI_GUID *Type, UINTN *Size, VOID *Buffer) {
  UINTN Need = SIZE_OF_EFI_FILE_INFO + StrSize (Name);
  if (!CompareGuid (Type, &gEfiFileInfoGuid)) return EFI_UNSUPPORTED;
  if (*Size < Need || !Buffer) { *Size = Need; return EFI_BUFFER_TOO_SMALL; }
  EFI_FILE_INFO *F = ZeroMem (Buffer, Need);
  *Size = F->Size = Need;
  F->FileSize = F->PhysicalSize = Length;
  F->Attribute = EFI_FILE_READ_ONLY;
  CopyMem (F->FileName, Name, StrSize (Name));
  return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI Read (EFI_FILE_PROTOCOL *This, UINTN *Size, VOID *Buffer) {
  *Size = MIN (*Size, Length - Position);
  CopyMem (Buffer, Data + Position, *Size);
  Position += *Size;
  return EFI_SUCCESS;
}
STATIC EFI_FILE_PROTOCOL File = { .Revision = EFI_FILE_PROTOCOL_REVISION, .Read = Read, .Close = Close, .GetInfo = Info };
STATIC EFI_STATUS EFIAPI Open (EFI_FILE_PROTOCOL *This, EFI_FILE_PROTOCOL **Out, CHAR16 *Path, UINT64 Mode, UINT64 Attributes) {
  if (Mode != EFI_FILE_MODE_READ) return EFI_WRITE_PROTECTED;
  if (!StrCmp (Path, L"\\EFI\\UniXNU\\unixnu.toml")) {
    Data = (CONST UINT8 *)Config; Length = sizeof Config - 1; Name = L"unixnu.toml";
  } else if (!StrCmp (Path, L"\\EFI\\UniXNU\\kernel.macho")) {
#ifdef PBAM_WIDE_8792
#if defined(PBAM_ROOT_REPLAY) || MACHO_BYTES > 0x3fe0000
#error Invalid QEMU 8792 input layout
#endif
    // Final page is reserved for the host/firmware layout check.
    if (*(volatile CONST UINT32 *)0x64fffffc != 0x52393738) return EFI_DEVICE_ERROR;
#endif
    Data = Macho; Length = MACHO_BYTES; Name = L"kernel.macho";
#ifdef PBAM_WIDE_8792
    // Optional host-only file allocation stress. Original Mach-O bytes are unchanged.
    if (*(volatile CONST UINT32 *)0x64fffff8 == 0x50414438) {
      if (Length > 0x3800000 || Macho[0x37fffff] != 0x5a) return EFI_BAD_BUFFER_SIZE;
      Length = 0x3800000;
    }
#endif
  } else if (!StrCmp (Path, L"\\EFI\\UniXNU\\kernel.macho.adt")) {
    Data = Adt; Length = ADT_BYTES; if (Length > 65532) return EFI_BAD_BUFFER_SIZE; Name = L"kernel.macho.adt";
#ifdef PBAM_WIDE_8792
  } else if (!StrCmp (Path, L"\\EFI\\UniXNU\\kernel.macho.trustcache")) {
    Data = (CONST UINT8 *)0x64ff0000; Length = 65504; Name = L"kernel.macho.trustcache";
#endif
#ifdef PBAM_ROOT_REPLAY
  } else if (!StrCmp (Path, L"\\EFI\\UniXNU\\root.img")) {
    Data = (CONST UINT8 *)0x62400000; Length = SIZE_4MB; Name = L"root.img";
#endif
  } else return EFI_NOT_FOUND;
  Position = 0;
  *Out = &File;
  return EFI_SUCCESS;
}
STATIC EFI_FILE_PROTOCOL Root = { .Revision = EFI_FILE_PROTOCOL_REVISION, .Open = Open, .Close = Close };
STATIC EFI_STATUS EFIAPI Volume (EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *This, EFI_FILE_PROTOCOL **Out) {
  *Out = &Root;
  return EFI_SUCCESS;
}
STATIC EFI_SIMPLE_FILE_SYSTEM_PROTOCOL Fs = { EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_REVISION, Volume };
STATIC EFI_STATUS EFIAPI Write (EFI_SERIAL_IO_PROTOCOL *This, UINTN *Size, VOID *Data) {
  for (UINTN I = 0; I < *Size; ++I) *(volatile UINT32 *)0x09000000 = ((UINT8 *)Data)[I];
  return EFI_SUCCESS;
}
STATIC EFI_SERIAL_IO_PROTOCOL Serial = { .Revision = EFI_SERIAL_IO_PROTOCOL_REVISION, .Write = Write };
EFI_STATUS InstallFixture (EFI_BOOT_SERVICES *Bs) {
  EFI_HANDLE Handle = NULL;
  return Bs->InstallMultipleProtocolInterfaces (&Handle, &gEfiSimpleFileSystemProtocolGuid, &Fs,
                                                &gEfiSerialIoProtocolGuid, &Serial, NULL);
}

// This zero-timeout QEMU fixture only supports stopping its EL1 virtual
// timer at ExitBootServices. It cannot deliver ticks or act as a watchdog.
#include <Protocol/Timer.h>
STATIC EFI_TIMER_NOTIFY Tick;
STATIC EFI_STATUS EFIAPI Register (EFI_TIMER_ARCH_PROTOCOL *This, EFI_TIMER_NOTIFY Notify) {
  if (Notify && Tick) return EFI_ALREADY_STARTED;
  if (!Notify && !Tick) return EFI_INVALID_PARAMETER;
  Tick = Notify;
  return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI Period (EFI_TIMER_ARCH_PROTOCOL *This, UINT64 Value) {
  if (Value) return EFI_UNSUPPORTED;
  __asm__ volatile ("msr cntv_ctl_el0, xzr\n isb" ::: "memory");
  return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI GetPeriod (EFI_TIMER_ARCH_PROTOCOL *This, UINT64 *Value) {
  if (!Value) return EFI_INVALID_PARAMETER;
  *Value = 0;
  return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI Soft (EFI_TIMER_ARCH_PROTOCOL *This) { return EFI_UNSUPPORTED; }
STATIC EFI_TIMER_ARCH_PROTOCOL Timer = { Register, Period, GetPeriod, Soft };
EFI_STATUS InstallExitTimer (EFI_BOOT_SERVICES *Bs) {
  EFI_HANDLE Handle = NULL;
  return Bs->InstallMultipleProtocolInterfaces (&Handle, &gEfiTimerArchProtocolGuid, &Timer, NULL);
}
