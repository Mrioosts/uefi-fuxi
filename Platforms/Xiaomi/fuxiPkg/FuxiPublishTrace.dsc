##
#  Copyright (c) 2011 - 2022, ARM Limited. All rights reserved.
#  Copyright (c) 2014, Linaro Limited. All rights reserved.
#  Copyright (c) 2015 - 2020, Intel Corporation. All rights reserved.
#  Copyright (c) 2018, Bingxing Wang. All rights reserved.
#  Copyright (c) Microsoft Corporation.
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

################################################################################
#
# Defines Section - statements that will be processed to create a Makefile.
#
################################################################################
[Defines]
  PLATFORM_NAME                  = fuxi
  PLATFORM_GUID                  = BB05AB26-ECCC-4523-8577-94E28E73D757
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010005
!if $(FUXI_SEC_CHECKPOINT) == 6
  OUTPUT_DIRECTORY               = Build/fuxiPublishTrace
!elseif $(FUXI_SEC_CHECKPOINT) == 5
  OUTPUT_DIRECTORY               = Build/fuxiHob
!elseif $(FUXI_SEC_CHECKPOINT) == 4
  OUTPUT_DIRECTORY               = Build/fuxiPlatformReturn
!elseif $(FUXI_SEC_CHECKPOINT) == 3
  OUTPUT_DIRECTORY               = Build/fuxiSecMain
!elseif $(FUXI_SEC_CHECKPOINT) == 2
  OUTPUT_DIRECTORY               = Build/fuxiSecCEntry
!elseif $(FUXI_SEC_CHECKPOINT) == 1
  OUTPUT_DIRECTORY               = Build/fuxiSecEntry
!elseif $(FUXI_BRINGUP) == 1
  OUTPUT_DIRECTORY               = Build/fuxiBringup
!else
  OUTPUT_DIRECTORY               = Build/fuxiPkg
!endif
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = RELEASE|DEBUG
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = fuxiPkg/FuxiPublishTrace.fdf
  USE_CUSTOM_DISPLAY_DRIVER      = 1

  #
  # 0 = SM8550-AB
  # 1 = SM8550-AC
  #
  SOC_TYPE                       = 0

!include KailuaPkg/KailuaPkg.dsc.inc

[PcdsFixedAtBuild]
  #
  # DDR Memory
  #
  gArmTokenSpaceGuid.PcdSystemMemoryBase|0x80000000

  #
  # UEFI Stack
  #
!if $(FUXI_SEC_CHECKPOINT) == 2 OR $(FUXI_SEC_CHECKPOINT) == 3 OR $(FUXI_SEC_CHECKPOINT) == 4 OR $(FUXI_SEC_CHECKPOINT) == 5 OR $(FUXI_SEC_CHECKPOINT) == 6
  # The diagnostic Image physically backs this stack with 256 KiB.
  gArmPlatformTokenSpaceGuid.PcdCPUCoresStackBase|0xA8304000
!else
  gArmPlatformTokenSpaceGuid.PcdCPUCoresStackBase|0xA760D000
!endif
  gArmPlatformTokenSpaceGuid.PcdCPUCorePrimaryStackSize|0x40000

  #
  # SMBIOS
  #
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemManufacturer|"Xiaomi"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemModel|"13"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailModel|"fuxi"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailSku|"13_fuxi"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemBoardModel|"13"

  #
  # Simple Frame Buffer
  #
!if $(FUXI_BRINGUP) != 1
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferWidth|$(FUXI_GOP_WIDTH)
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferHeight|$(FUXI_GOP_HEIGHT)
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferColorDepth|$(FUXI_GOP_BPP)
!endif

  #
  # Platform PEI
  #
  gQcomPkgTokenSpaceGuid.PcdPlatformType|"LA"

[LibraryClasses]
  #
  # Memory Libraries
  #
  FdtLib|MdePkg/Library/BaseFdtLib/BaseFdtLib.inf
  MemoryMapLib|fuxiPkg/Library/PublishTraceMemoryMapLib/MemoryMapLib.inf

  #
  # QCOM Libraries
  #
  ConfigurationMapLib|fuxiPkg/Library/ConfigurationMapLib/ConfigurationMapLib.inf

!if $(FUXI_BRINGUP) == 1
[LibraryClasses.common.SEC]
  DebugLib|MdePkg/Library/BaseDebugLibSerialPort/BaseDebugLibSerialPort.inf
!endif

!if $(FUXI_SEC_CHECKPOINT) == 1
[BuildOptions.common.EDKII.SEC]
  *_CLANGPDB_AARCH64_PP_FLAGS = -DFUXI_SEC_CHECKPOINT
!elseif $(FUXI_SEC_CHECKPOINT) == 2
[BuildOptions.common.EDKII.SEC]
  *_CLANGPDB_AARCH64_CC_FLAGS = -DFUXI_SEC_C_ENTRY
!elseif $(FUXI_SEC_CHECKPOINT) == 3
[BuildOptions.common.EDKII.SEC]
  *_CLANGPDB_AARCH64_CC_FLAGS = -DFUXI_SEC_MAIN
!elseif $(FUXI_SEC_CHECKPOINT) == 4
[BuildOptions.common.EDKII.SEC]
  *_CLANGPDB_AARCH64_CC_FLAGS = -DFUXI_PLATFORM_RETURN
!elseif $(FUXI_SEC_CHECKPOINT) == 5
[BuildOptions.common.EDKII.SEC]
  *_CLANGPDB_AARCH64_CC_FLAGS = -DFUXI_HOB_CHECK
!endif

!if $(FUXI_SEC_CHECKPOINT) == 6
[BuildOptions]
  *_CLANGPDB_AARCH64_CC_FLAGS = -DFUXI_SHELL_EXPORT
[PcdsFixedAtBuild]
  gArmTokenSpaceGuid.PcdArmArchTimerHypIntrNum|28
  gQcomPkgTokenSpaceGuid.PcdBuildXblHobs|FALSE
!endif

[Components]
  fuxiPkg/Drivers/FuxiPublishTrace/FuxiPublishTrace.inf
!if $(FUXI_SEC_CHECKPOINT) == 6
  fuxiPkg/Drivers/FuxiShell/FuxiShell.inf
!endif
  #
  # ACPI Tables
  #
  #fuxi/AcpiTables.inf
