#!/bin/bash

# 非释放版本
DEV_VERSION=1

# 对应在 sdkconfig_defaults 文件夹中的文件名的字段（对应 6 个字节的固件类型）
FW_NAME=ESPEVB

# 对应在 sdkconfig_defaults 文件夹中的文件名的字段（芯片型号）
CHIP_NAME=esp32c3

# 对应在 sdkconfig_defaults 文件夹中的文件名的字段（产品标识）
ADDITIONAL=_ledstrip

# 文件名识别版本号（需要与实际版本严格对应）
FW_VERSION_MAIN=6
FW_VERSION_MINOR=1
FW_VERSION_BUILD=0

. .sub-release.sh
