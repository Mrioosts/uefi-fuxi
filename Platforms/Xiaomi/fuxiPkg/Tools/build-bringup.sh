#!/usr/bin/env bash
set -eo pipefail
cd "$(dirname "$0")/../../../.."
export WORKSPACE="$PWD"
export EDK_TOOLS_PATH="$PWD/Mu_Basecore/BaseTools"
export PACKAGES_PATH="$PWD/Platforms/Xiaomi:$PWD/Common/Mu:$PWD/Common/Mu_OEM_Sample:$PWD/Mu_Basecore:$PWD/Silicon/Qualcomm:$PWD/Silicon/Silicium"
export PATH="/usr/lib/llvm-18/bin:$PATH"
export PYTHON_COMMAND=python3
export PATH="$EDK_TOOLS_PATH/Source/C/bin:$EDK_TOOLS_PATH/BinWrappers/PosixLike:$PATH"
export PYTHONPATH="$EDK_TOOLS_PATH/Source/Python${PYTHONPATH:+:$PYTHONPATH}"
mkdir -p Conf
for name in target tools_def build_rule; do
  if [[ ! -f Conf/$name.txt ]]; then cp "$EDK_TOOLS_PATH/Conf/$name.template" "Conf/$name.txt"; fi
done
mode=0
dest=Build/fuxiBringup
pack_args=()
if [[ $# == 2 && $1 == --sec-entry ]]; then
  mode=1
  dest=Build/fuxiSecEntry
  pack_args=(--usb-r2 "$2")
elif [[ $# == 2 && $1 == --sec-c-entry ]]; then
  mode=2
  dest=Build/fuxiSecCEntry
  pack_args=(--usb-r2 "$2" --c-entry-map "$dest/RELEASE_CLANGPDB/AARCH64/SiliciumPkg/Sec/Sec/OUTPUT/Sec.dll.map")
elif [[ $# == 2 && $1 == --sec-main ]]; then
  mode=3
  dest=Build/fuxiSecMain
  pack_args=(--usb-r2 "$2" --sec-main-map "$dest/RELEASE_CLANGPDB/AARCH64/SiliciumPkg/Sec/Sec/OUTPUT/Sec.dll.map")
elif [[ $# == 2 && $1 == --platform-return ]]; then
  mode=4
  dest=Build/fuxiPlatformReturn
  pack_args=(--usb-r2 "$2" --platform-return-map "$dest/RELEASE_CLANGPDB/AARCH64/SiliciumPkg/Sec/Sec/OUTPUT/Sec.dll.map")
elif [[ $# == 2 && $1 == --hob-seconds && ( $2 == 3 || $2 == 15 ) ]]; then
  mode=5
  dest=Build/fuxiHob
  pack_args=(--hob-seconds "$2")
elif [[ $# == 2 && $1 == --shell ]]; then
  mode=6
  dest=Build/fuxiShell
  pack_args=(--shell-r2 "$2")
elif [[ $# != 0 ]]; then
  echo "usage: build-bringup.sh [--sec-entry|--sec-c-entry|--sec-main|--platform-return /absolute/path/to/r2.img] | --hob-seconds 3|15" >&2
  exit 2
fi
read -r base size blocks < <(python3 -c 'import tomllib; c=tomllib.load(open("Resources/Configs/fuxi.toml","rb"))["uefi_fd"]; print(hex(c["base"]),hex(c["size"]),hex(c["size"]//4096))')
build -p Platforms/Xiaomi/fuxiPkg/fuxi.dsc -a AARCH64 -b RELEASE -t CLANGPDB -n 8 \
  -D FUXI_BRINGUP=1 -D FUXI_SEC_CHECKPOINT="$mode" -D FD_BASE="$base" -D FD_SIZE="$size" \
  -D FD_BLOCKS="$blocks" -D ENABLE_SECUREBOOT=0 -D DEVICE_MODEL=0 -D MEMORY_PROTECTION=TRUE -D SHIP_MODE=FALSE
python3 Platforms/Xiaomi/fuxiPkg/Tools/pack_fd.py "$dest/RELEASE_CLANGPDB/FV/SILICIUM_UEFI.fd" "$dest/fuxi.img" "${pack_args[@]}"
