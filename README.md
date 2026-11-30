# uefi-fuxi

小米 13 标准版（fuxi，SM8550）的 UniXNU UEFI 移植，基于 uefi-sheng。以下记录对应 12 GB 真机、原厂 ABL、HyperOS `OS3.0.310.0.WMCCNXM` 和 iPhone 17 标准版的 `24A446` profile。启动方式是 `fastboot boot`，镜像加载到 RAM，保留当前 Android 槽位。

目前还不能完整启动，请勿随意尝试！！！

## 在 WSL 打包

以下命令在 Ubuntu 24.04 的 Bash 中执行。将 `UniXNU`、`UniXNU-fuxi`、`uefi-fuxi` 和本地输入目录 `fuxi-shell-inputs` 放在 `~/unixnu/` 下。构建使用 Python 3.11+、LLVM 18、`dtc`、`fdtput` 和已编译的 Mu BaseTools。UniXNU 工作树需要已准备好的 V57AP OS profile 和 SM8550 feed。

在**全新检出**的固件仓库中初始化子模块。专用构建脚本直接运行 EDK II，实测工作树使用以下六个补丁。已打过补丁的工作树可跳过这一步。

```bash
cd ~/unixnu/uefi-fuxi
git submodule update --init --recursive
for p in AsmMacroLib Auth-Service Boot-Manager Timer Usb-Bus Fuxi-Dxe-Diagnostics; do
    git -C Mu_Basecore apply "../Resources/MuPatches/$p.patch" || break
done
```

仓库内的 [DarwinBoot 打包器](Platforms/Xiaomi/fuxiPkg/Tools/build-darwinboot.py) 可以直接生成基线预检镜像。先把 `FUXI_LAB` 设为本地真机实验目录的 WSL 绝对路径（目录下有 `work/` 和 `outputs/`），把 `FUXI_CHIP_ID` 设为本机已有的十六进制设备标识种子。基线内核、USB 回报探针和 ABL 参考 DTB 都是外部输入。打包器校验内核和参考树摘要。

```bash
cd ~/unixnu/uefi-fuxi
mkdir -p Build
python3 Platforms/Xiaomi/fuxiPkg/Tools/build-darwinboot.py \
  --core ../UniXNU --device ../UniXNU-fuxi \
  --kernel "${FUXI_LAB:?请先设置实验目录}/outputs/fuxi-24A446-baseline/kernel.macho" \
  --approved-fdt ../fuxi-shell-inputs/abl-fdt-OS3.0.310.0.WMCCNXM.dtb \
  --reporter "$FUXI_LAB/outputs/build-r2/fuxi-precopy.img" \
  --chip-id "${FUXI_CHIP_ID:?请使用本机已有的十六进制种子}" \
  --probe-verified-boot --dest "$PWD/Build/fuxi-310-baseline"
```

产物为 `Build/fuxi-310-baseline/preflight.img` 和同名 JSON 清单。打包器从设备仓库的 `dts/fuxi.dts` 生成 Apple 设备树；`--approved-fdt` 指定 ABL 实机交接参考树，供 UEFI 在每次启动时核对物理内存布局。

## 复现 .310 的真机测试

下面这条路径使用实验工作区里额外保存的脚本、先前的预检镜像和已预链接的诊断内核。它们独立于这个 Git 仓库。两个打包脚本都会核对最终镜像的内核、设备树和校验值。第一个使用完整的当前 DTS；第二个只在测试副本中去掉 `pmgr` 的 `reg`，保留名称和 `compatible`。原厂内核将该 `reg` 指向的 `0x82000000` 列为 RAM。

```bash
cd "${FUXI_LAB:?请先设置实验目录}"
python3 work/pack-310-preflight.py
python3 work/pack-310-no-reg.py
```

手机从 Android 开始，已解锁 BL、授权 USB 调试。以下命令使用 Windows 侧可访问 USB 的 Python（装有 PyUSB 和 libusb-package）及 platform-tools。在 WSL 设置 `USBPY` 为该 Windows 虚拟环境中 `Scripts/python.exe` 的 WSL 路径。本地 `run.py` 已配置这台手机的序列号和 Windows ADB/Fastboot 路径；换机时需核对这两项。它会检查产品名、执行临时启动、采集 USB 回报，并等待 Android 恢复。

```bash
cd "$FUXI_LAB"
RUNNER=$(wslpath -w "$PWD/work/darwin-entry/run.py")
STAMP=$(date +%Y%m%d-%H%M%S)
FULL=$(wslpath -w "$PWD/outputs/fuxi-310-darwin-preflight")
DIAG=$(wslpath -w "$PWD/outputs/fuxi-310-pmgr-no-reg")
REPORTS="$PWD/outputs/fuxi-darwin-handoff"

# 完整 DTS，停在 ExitBootServices 前
"${USBPY:?请设置 Windows USB Python 的 WSL 路径}" "$RUNNER" "full-$STAMP" preflight unused "$FULL"
cat "$REPORTS/full-$STAMP/uefi-return.txt"
```

预检成功的 USB 日志应包含 `gate=0`、`pa=0x900004000`、`owned=0x40000000` 和 `dry-run before ExitBootServices`。Fastboot 的 `Booting OKAY` 只表示 ABL 接受了启动请求。要让 DarwinBoot 交接给 XNU，使用诊断包自身的预检回报：

```bash
"$USBPY" "$RUNNER" "diag-pre-$STAMP" preflight unused "$DIAG" &&
grep -Fq 'dry-run before ExitBootServices' "$REPORTS/diag-pre-$STAMP/uefi-return.txt" &&
"$USBPY" "$RUNNER" "diag-xnu-$STAMP" boot \
  "$(wslpath -w "$REPORTS/diag-pre-$STAMP")" "$DIAG"
```

每轮的 `result.json` 位于 `outputs/fuxi-darwin-handoff/<运行名称>/`。普通 `boot` 模式下的黑屏、耗时或 Android 重启，单独都不能定位 panic。此前在无 `reg` 配置上使用成对的 XNU 观测镜像确认了 AMFI 等待返回 `NULL`，约 29.96 秒后触发 `AMFI: No PMGR?`。完整 DTS 的真机记录止于 DarwinBoot 预检。[设备仓库的验证记录](https://github.com/Mrioosts/UniXNU-fuxi/blob/main/evidence/fuxi-310-window-and-pmgr.json)

## 上游 uefi-sheng 说明

UEFI platform integration for the Xiaomi Pad 6S Pro (sheng, SM8550), using
Project Silicium and Project Mu.

The platform supplies memory reservations, board peripherals, display
handoff, and the firmware volume. UniXNU supplies the boot application and
DarwinBoot loader. UniXNU-sm8550-common supplies shared XNU platform support.

- [Firmware integration](https://unixnu.com/porting/uefi-firmware)
- [sheng device support](https://unixnu.com/devices/sheng)
- [Build instructions](Building.md)
- [Platform details](Platforms/Xiaomi/shengPkg/PORTING.md)
- [Platform status](Status.md)

## Payload firmware

Build through `./unixnu build firmware --uefi ../uefi-sheng` from UniXNU.
The DSC and FDF include `UniXNURamDiskDxe`, DiskIoDxe and FAT support so the
boot-image payload appears as a filesystem. `UniXNURamDiskDxe` is a shared
module in UniXNU's `package/`, and uses the Mu-Silicium FDT handoff.
`ShengBootMemoryDxe` supplies the board's memory expansion policy.
See [required firmware integration](https://unixnu.com/porting/uefi-firmware#required-integration).

## Credits

[Microsoft](https://github.com/microsoft/) for their [Project Mu](https://microsoft.github.io/mu/) which Powers this Project. <br>
[WOA-Project](https://github.com/WOA-Project/) for their [mu_andromeda_platforms](https://github.com/WOA-Project/mu_andromeda_platforms/) which is used as Base for this Project. <br>
[Project Aloha](https://github.com/Project-Aloha/) for their [mu_aloha_platforms](https://github.com/Project-Aloha/mu_aloha_platforms/) which is used as Reference for some SoCs. <br>
[Open Surface RT](https://openrt.gitbook.io/open-surfacert/) for their Help on Tegra Related Stuff.

[sonic011gamer](https://github.com/sonic011gamer/) and [halal-beef](https://github.com/halal-beef/) for their Amazing Work on Exynos Related Stuff.

## License

All code except drivers in `GPLDrivers` & `GPLApplications` & `GPLLibrary` directories are licensed under BSD-2-Clause. <br />
GPL Drivers are licensed under `GPLv2` or later license.

## Device porting record

The firmware section of [sheng's porting record](https://unixnu.com/devices/sheng#firmware)
records handoff inputs, development findings, evidence and completion criteria.
Update `UniXNU-sheng/porting.toml` when firmware work changes those inputs or
results. Maintainers and agents use the [same workflow](https://unixnu.com/porting/records).

## Local build inputs

Save device paths and boot arguments in `unixnu.local.toml` in the UniXNU
checkout. See the [configuration reference](https://unixnu.com/reference/configuration#local-build-inputs).
Then use `./unixnu kernel`, `./unixnu firmware`, `./unixnu payload`, and
`./unixnu bootimg`. Argument changes require rebuilding the payload and boot
image. See [boot arguments](https://unixnu.com/xnu/boot-arguments#apply-arguments)
and [green-bar diagnosis](https://unixnu.com/guide/debugging#green-bar).
