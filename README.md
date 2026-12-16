# uefi-fuxi

小米 13（`fuxi`，SM8550）的 UniXNU UEFI 固件仓库，基于 Project Silicium、Project Mu 与 [uefi-sheng](https://github.com/UniXNU/uefi-sheng)。

> **注意**：本项目当前处于早期 bring-up 阶段，尚未完整启动用户态。请仅使用 `fastboot boot` 临时从 RAM 启动，切勿刷写设备分区。

## 平台与模块

固件平台位于 [Platforms/Xiaomi/fuxiPkg/](Platforms/Xiaomi/fuxiPkg/)，镜像与地址配置位于 [Resources/Configs/fuxi.toml](Resources/Configs/fuxi.toml)：

- **固件地址与镜像格式**：`FD_BASE = 0xA8001000`、`FD_SIZE = 0x300000`（避开 `0xA7000000` 处的 Android `ramoops`），Android boot header v4，原地启动 shim（[InPlace.S](Platforms/Xiaomi/fuxiPkg/Tools/InPlace.S)）。
- **显示输出**：默认 `FUXI_VENDOR_HW = 0`、`USE_CUSTOM_DISPLAY_DRIVER = 0`，不依赖闭源厂商 DXE，由 `SimpleFbDxe` 接管 ABL 留下的 `1080×2400×32` 帧缓冲（`Display Reserved` `0xB8000000`）。
- **内存窗口**：[MemoryMapLib.c](Platforms/Xiaomi/fuxiPkg/Library/MemoryMapLib/MemoryMapLib.c) 保留原厂保留区，并开放高位 1 GiB 连续 DRAM（`0x900000000`，大小 `0x40200000`）供 DarwinBoot / XNU 使用。
- **按键输入**：[FuxiKeyInputDxe](Platforms/Xiaomi/fuxiPkg/Drivers/FuxiKeyInputDxe/FuxiKeyInputDxe.c) 在默认的 `FUXI_VENDOR_HW = 0` 构建下直接经 SPMI PMIC 仲裁器读取电源/音量键并注册 `SimpleTextIn`：音量＋ = 上、音量－ = 下、电源 = 回车，使启动菜单可用物理按键操作（原厂 `ButtonsDxe` 依赖闭源 PMIC 栈，默认构建不含）。
- **已集成的 UniXNU 模块**：
  - `UniXNUPkg/Application/UniXNU/UniXNU.inf`
  - `UniXNUPkg/Driver/UniXNUDxe/UniXNUDxe.inf`
  - `DarwinBootPkg/Driver/DarwinBoot.inf`
  - `UniXNUPkg/Driver/UniXNURamDiskDxe/UniXNURamDiskDxe.inf`
  - `fuxiPkg/Drivers/FuxiPayloadRamDiskDxe/FuxiPayloadRamDiskDxe.inf`（挂载紧随 FD 之后位于 `0xA8301000` 的 FAT payload 卷，适配小米 13 ABL 保留 `vendor_boot` ramdisk 的行为）
  - `DiskIoDxe`、`PartitionDxe`、`EnhancedFatDxe`

## 依赖与快速构建

不需要任何私有外部目录或环境变量，所有源码均来自以下三个仓库（放到同一目录并带 `--recurse-submodules` 克隆）：

```bash
mkdir -p ~/unixnu && cd ~/unixnu
git clone --recurse-submodules https://github.com/Mrioosts/UniXNU.git
git clone --recurse-submodules https://github.com/Mrioosts/UniXNU-fuxi.git
git clone --recurse-submodules https://github.com/Mrioosts/uefi-fuxi.git
```

主机依赖（Ubuntu 24.04 / WSL2）：

```bash
sudo apt update
sudo apt install -y git python3 make build-essential uuid-dev \
  clang-18 lld-18 llvm-18 device-tree-compiler mtools
```

`Mu_Basecore` 保持干净，所需 5 个补丁（`AsmMacroLib`、`Auth-Service`、`Boot-Manager`、`Timer`、`Usb-Bus`）已在 `UniXNU-fuxi/board.toml` 中声明，由 `./unixnu build firmware` 在构建前自动应用、构建后自动还原。

在 `UniXNU` 主仓库中构建固件卷：

```bash
cd ~/unixnu/UniXNU
./unixnu defconfig fuxi_defconfig -D ../UniXNU-fuxi
./unixnu fetch -D ../UniXNU-fuxi

# Linux 下指定 LLVM 18 工具链目录（macOS 可省略 CLANG_BIN）
CLANG_BIN=/usr/lib/llvm-18/bin ./unixnu build firmware \
  -D ../UniXNU-fuxi \
  --uefi ../uefi-fuxi \
  --edk2 ../uefi-fuxi/Mu_Basecore \
  --local-module refer:edk2=../uefi-fuxi/Mu_Basecore \
  --target DEBUG
```

固件输出位于 `../uefi-fuxi/Build/fuxiPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd`。

完整的内核获取/构建、payload 组装与 `boot.img` 打包启动步骤见 [UniXNU-fuxi/README.md](../UniXNU-fuxi/README.md)（或直接运行 `./unixnu build payload` 与 `./unixnu bootimg`）。

## 文档与记录

- [UniXNU UEFI 固件集成](https://unixnu.com/zh/porting/uefi-firmware)
- [UniXNU 构建与启动](https://unixnu.com/zh/building)
- [UniXNU Bring-up 顺序](https://unixnu.com/zh/porting/bring-up)
- [UniXNU 调试与绿条诊断](https://unixnu.com/zh/guide/debugging#green-bar)
- 固件输入、硬件观测与验证记录维护在 `UniXNU-fuxi/porting.toml`。

## 致谢

- [UniXNU](https://github.com/UniXNU/UniXNU) 与 [uefi-sheng](https://github.com/UniXNU/uefi-sheng)
- [Microsoft](https://github.com/microsoft/) — [Project Mu](https://microsoft.github.io/mu/)
- [WOA-Project](https://github.com/WOA-Project/) — [mu_andromeda_platforms](https://github.com/WOA-Project/mu_andromeda_platforms/)
- [Project Aloha](https://github.com/Project-Aloha/) — [mu_aloha_platforms](https://github.com/Project-Aloha/mu_aloha_platforms/)
- [Open Surface RT](https://openrt.gitbook.io/open-surfacert/)
- [sonic011gamer](https://github.com/sonic011gamer/) 与 [halal-beef](https://github.com/halal-beef/)

## 许可证

除 `GPLDrivers`、`GPLApplications`、`GPLLibrary` 目录使用 `GPLv2` 或更高版本外，其余代码使用 BSD-2-Clause 许可证，见 [LICENSE](LICENSE)。
