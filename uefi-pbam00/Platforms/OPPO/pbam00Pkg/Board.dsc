[Defines]
  PLATFORM_NAME = PbamProbe
  PLATFORM_GUID = 9ef1187f-31dd-4b02-8db1-8e20ca140516
  PLATFORM_VERSION = 0.1
  DSC_SPECIFICATION = 0x0001001B
  OUTPUT_DIRECTORY = Build/PbamBoard
  SUPPORTED_ARCHITECTURES = AARCH64
  BUILD_TARGETS = DEBUG|RELEASE
  SKUID_IDENTIFIER = DEFAULT
!ifdef $(PBAM_BOARD_SEC)
  FLASH_DEFINITION = Platforms/OPPO/pbam00Pkg/BoardSec.fdf
!endif

!include MdePkg/MdeLibs.dsc.inc
[LibraryClasses]
!ifdef $(PBAM_BOARD_SEC)
  HobLib|EmbeddedPkg/Library/PrePiHobLib/PrePiHobLib.inf
  PrePiHobListPointerLib|ArmPlatformPkg/Library/PrePiHobListPointerLib/PrePiHobListPointerLib.inf
  ArmLib|MdePkg/Library/ArmLib/ArmBaseLib.inf
  PeCoffLib|MdePkg/Library/BasePeCoffLib/BasePeCoffLib.inf
  PeCoffExtraActionLib|MdePkg/Library/BasePeCoffExtraActionLibNull/BasePeCoffExtraActionLibNull.inf
!endif
  UefiApplicationEntryPoint|MdePkg/Library/UefiApplicationEntryPoint/UefiApplicationEntryPoint.inf
  UefiBootServicesTableLib|MdePkg/Library/UefiBootServicesTableLib/UefiBootServicesTableLib.inf
  DebugLib|MdePkg/Library/BaseDebugLibNull/BaseDebugLibNull.inf
  BaseLib|MdePkg/Library/BaseLib/BaseLib.inf
  BaseMemoryLib|MdePkg/Library/BaseMemoryLib/BaseMemoryLib.inf
  PcdLib|MdePkg/Library/BasePcdLibNull/BasePcdLibNull.inf
  PrintLib|MdePkg/Library/BasePrintLib/BasePrintLib.inf

[Components]
!ifdef $(PBAM_UPSTREAM_TEXT_PROBE)
  Platforms/OPPO/pbam00Pkg/Applications/PbamProbe/UpstreamTextProbe.inf
!else
  Platforms/OPPO/pbam00Pkg/Applications/PbamProbe/PbamProbe.inf
!endif
!ifdef $(PBAM_BOARD_SEC)
  Platforms/OPPO/pbam00Pkg/Sec/BoardSec.inf
!endif
!ifdef $(PBAM_BOARD_SEC)
  MdeModulePkg/Core/Dxe/DxeMain.inf
  ArmPkg/Drivers/CpuDxe/CpuDxe.inf
  MdeModulePkg/Core/RuntimeDxe/RuntimeDxe.inf
!ifdef $(PBAM_DARWIN_STAGE)
  UniXNUPkg/Application/UniXNU/UniXNU.inf
!ifdef $(PBAM_XNU8792_ABI)
  DarwinBootPkg/Driver/DarwinBoot.inf {
    <BuildOptions>
      GCC:*_*_AARCH64_CC_FLAGS = -include $(WORKSPACE)/Platforms/OPPO/pbam00Pkg/Drivers/HandoffDxe/Xnu8792BootArgs.h
  }
!else
  DarwinBootPkg/Driver/DarwinBoot.inf
!endif
!endif
!ifdef $(PBAM_DARWIN_STAGE)
  Platforms/OPPO/pbam00Pkg/Drivers/HandoffDxe/BoardDarwinDxe.inf
!else
  Platforms/OPPO/pbam00Pkg/Drivers/HandoffDxe/BoardDxe.inf
!endif
[LibraryClasses]
  CacheMaintenanceLib|ArmPkg/Library/ArmCacheMaintenanceLib/ArmCacheMaintenanceLib.inf
  SerialPortLib|MdePkg/Library/BaseSerialPortLibNull/BaseSerialPortLibNull.inf
  TimerLib|MdePkg/Library/BaseTimerLibNullTemplate/BaseTimerLibNullTemplate.inf
  UefiDecompressLib|MdePkg/Library/BaseUefiDecompressLib/BaseUefiDecompressLib.inf
  PerformanceLib|MdePkg/Library/BasePerformanceLibNull/BasePerformanceLibNull.inf
  UefiLib|MdePkg/Library/UefiLib/UefiLib.inf
  UefiRuntimeServicesTableLib|MdePkg/Library/UefiRuntimeServicesTableLib/UefiRuntimeServicesTableLib.inf
  DevicePathLib|MdePkg/Library/UefiDevicePathLib/UefiDevicePathLib.inf
  DxeCoreEntryPoint|MdePkg/Library/DxeCoreEntryPoint/DxeCoreEntryPoint.inf
  UefiDriverEntryPoint|MdePkg/Library/UefiDriverEntryPoint/UefiDriverEntryPoint.inf
  PeCoffGetEntryPointLib|MdePkg/Library/BasePeCoffGetEntryPointLib/BasePeCoffGetEntryPointLib.inf
  ReportStatusCodeLib|MdePkg/Library/BaseReportStatusCodeLibNull/BaseReportStatusCodeLibNull.inf
  DxeServicesLib|MdePkg/Library/DxeServicesLib/DxeServicesLib.inf
  DxeServicesTableLib|MdePkg/Library/DxeServicesTableLib/DxeServicesTableLib.inf
  DebugAgentLib|MdeModulePkg/Library/DebugAgentLibNull/DebugAgentLibNull.inf
  CpuExceptionHandlerLib|MdeModulePkg/Library/CpuExceptionHandlerLibNull/CpuExceptionHandlerLibNull.inf
  ImagePropertiesRecordLib|MdeModulePkg/Library/ImagePropertiesRecordLib/ImagePropertiesRecordLib.inf
  DxeMemoryProtectionHobLib|MdeModulePkg/Library/MemoryProtectionHobLib/DxeMemoryProtectionHobLib.inf
  ExtractGuidedSectionLib|MdePkg/Library/DxeExtractGuidedSectionLib/DxeExtractGuidedSectionLib.inf
[LibraryClasses.common.UEFI_APPLICATION]
!ifdef $(PBAM_DARWIN_STAGE)
  UniXNULib|UniXNUPkg/Library/UniXNULib/UniXNULib.inf
!endif
  FdtLib|MdePkg/Library/BaseFdtLib/BaseFdtLib.inf
  MemoryAllocationLib|MdePkg/Library/UefiMemoryAllocationLib/UefiMemoryAllocationLib.inf
[LibraryClasses.common.SEC]
  ArmMmuLib|UefiCpuPkg/Library/ArmMmuLib/ArmMmuBaseLib.inf
  PrePiLib|EmbeddedPkg/Library/PrePiLib/PrePiLib.inf
  MemoryAllocationLib|EmbeddedPkg/Library/PrePiMemoryAllocationLib/PrePiMemoryAllocationLib.inf
  ExtractGuidedSectionLib|EmbeddedPkg/Library/PrePiExtractGuidedSectionLib/PrePiExtractGuidedSectionLib.inf
[LibraryClasses.common.DXE_CORE]
  HobLib|MdePkg/Library/DxeCoreHobLib/DxeCoreHobLib.inf
  MemoryAllocationLib|MdeModulePkg/Library/DxeCoreMemoryAllocationLib/DxeCoreMemoryAllocationLib.inf
[LibraryClasses.common.DXE_DRIVER, LibraryClasses.common.UEFI_DRIVER, LibraryClasses.common.DXE_RUNTIME_DRIVER]
  ArmMmuLib|UefiCpuPkg/Library/ArmMmuLib/ArmMmuBaseLib.inf
  HobLib|MdePkg/Library/DxeHobLib/DxeHobLib.inf
  MemoryAllocationLib|MdePkg/Library/UefiMemoryAllocationLib/UefiMemoryAllocationLib.inf
!endif

!ifdef $(PBAM_SEC_PSTORE)
[BuildOptions]
  GCC:*_*_AARCH64_CC_FLAGS = -DPBAM_SEC_PSTORE
!endif

!ifdef $(PBAM_PSTORE_JOURNAL)
[BuildOptions]
  GCC:DEBUG_*_AARCH64_CC_FLAGS = -DPBAM_PSTORE_JOURNAL
!endif

!ifdef $(PBAM_DARWIN_JOURNAL)
[BuildOptions]
  GCC:DEBUG_*_AARCH64_CC_FLAGS = -DPBAM_DARWIN_JOURNAL
!endif

!ifdef $(PBAM_RECLAIM_SLOT0)
[BuildOptions]
  GCC:DEBUG_*_AARCH64_CC_FLAGS = -DPBAM_RECLAIM_SLOT0
!endif

!ifdef $(PBAM_SPLASH_MARKER_JOURNAL)
[BuildOptions]
  GCC:DEBUG_*_AARCH64_CC_FLAGS = -DPBAM_SPLASH_MARKER_JOURNAL -DPBAM_MDP_CONTEXT_JOURNAL
!endif
!ifdef $(PBAM_MDP_SMMU_JOURNAL)
[BuildOptions]
  GCC:DEBUG_*_AARCH64_CC_FLAGS = -DPBAM_MDP_SMMU_JOURNAL
!endif

!ifdef $(PBAM_DISPLAY_JOURNAL)
[BuildOptions]
  GCC:DEBUG_*_AARCH64_CC_FLAGS = -DPBAM_DISPLAY_JOURNAL
!endif

!ifdef $(PBAM_SPLASH_HANDOFF)
[BuildOptions]
  GCC:DEBUG_*_AARCH64_CC_FLAGS = -DPBAM_SPLASH_HANDOFF
!endif

!ifdef $(PBAM_NATIVE_SCANOUT32)
[BuildOptions]
  GCC:DEBUG_*_AARCH64_CC_FLAGS = -DPBAM_NATIVE_SCANOUT32
!endif

!ifdef $(PBAM_UPSTREAM_TEXT_PROBE)
[BuildOptions]
  GCC:DEBUG_*_AARCH64_CC_FLAGS = -DPBAM_UPSTREAM_TEXT_PROBE
!endif
