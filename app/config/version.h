#pragma once

/* MCU 平台 */
#define DEVICE_TYPE CONFIG_IDF_TARGET

/* 固件版本号 */
#if (CONFIG_PRODUCT_ID_DEV)

#define PRODUCT_ID "SB-DEV"

#define BOARD_CONFIG_DATA_VER 0x0101        /* 对应 cfg_board_t::version */
#define APP_CONFIG_DATA_VER 0               /* 对应 cfg_app_t::version */

#define FW_VERSION_MAIN 0
#define FW_VERSION_MINOR 0
#define FW_VERSION_BUILD 1

#elif (CONFIG_PRODUCT_ID_SBDEMO)

#define PRODUCT_ID "SBDEMO"

#define BOARD_CONFIG_DATA_VER 0x0101        /* 对应 cfg_board_t::version */
#define APP_CONFIG_DATA_VER 0               /* 对应 cfg_app_t::version */

#define FW_VERSION_MAIN 1
#define FW_VERSION_MINOR 0
#define FW_VERSION_BUILD 0

#elif (CONFIG_PRODUCT_ID_ATCATN)

#define PRODUCT_ID "ATCATN"

#define BOARD_CONFIG_DATA_VER 0x0101        /* 对应 cfg_board_t::version */
#define APP_CONFIG_DATA_VER 0               /* 对应 cfg_app_t::version */

#define FW_VERSION_MAIN 1
#define FW_VERSION_MINOR 0
#define FW_VERSION_BUILD 1


#elif (CONFIG_PRODUCT_ID_SERTRF)

#define PRODUCT_ID "SERTRF"

#define BOARD_CONFIG_DATA_VER 0x0101        /* 对应 cfg_board_t::version */
#define APP_CONFIG_DATA_VER 0               /* 对应 cfg_app_t::version */

#define FW_VERSION_MAIN 1
#define FW_VERSION_MINOR 0
#define FW_VERSION_BUILD 1

#elif (CONFIG_PRODUCT_ID_EXTESE)

#define PRODUCT_ID "EXTESE"

#define BOARD_CONFIG_DATA_VER 0x0100        /* 对应 cfg_board_t::version */
#define APP_CONFIG_DATA_VER 0               /* 对应 cfg_app_t::version */

#define FW_VERSION_MAIN 1
#define FW_VERSION_MINOR 0
#define FW_VERSION_BUILD 0

#elif (CONFIG_PRODUCT_ID_WOTEST)

#define PRODUCT_ID "WOTEST"

#define BOARD_CONFIG_DATA_VER 0x0100        /* 对应 cfg_board_t::version */
#define APP_CONFIG_DATA_VER 0               /* 对应 cfg_app_t::version */

#define FW_VERSION_MAIN 1
#define FW_VERSION_MINOR 0
#define FW_VERSION_BUILD 0

#else
#error 未定义配置
#endif

#include "./version_build.h"
