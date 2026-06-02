#!/bin/bash

# 对应在 sdkconfig_defaults 文件夹中的文件名的字段（对应 6 个字节的固件类型）
FW_NAME=EXTESE

# 对应在 sdkconfig_defaults 文件夹中的文件名的字段（芯片型号）
CHIP_NAME=esp32s3

# 对应在 sdkconfig_defaults 文件夹中的文件名的字段（产品标识）
ADDITIONAL=

# 对应固件名称
FIRMWARE_NAME="CoreWing_Extender_SE"
# 文件名识别版本号（需要与实际版本严格对应）
FW_VERSION_MAIN=1
FW_VERSION_MINOR=0
FW_VERSION_BUILD=0

. .sub-release.sh
