#pragma once

/* MCU 平台 */
#define DEVICE_TYPE CONFIG_IDF_TARGET

/* 固件版本号 */
#if (CONFIG_PRODUCT_ID_DEV)

#define PRODUCT_ID "SB-DEV"

#define BOARD_CONFIG_DATA_VER 0x0101        /* 对应 cfg_board_t::version */
#define APP_CONFIG_DATA_VER 0               /* 对应 cfg_app_t::version */
#define LEDSTRIP_CONFIG_DATA_VER 0x00000001 /* 对应 cfg_led_strip_t ::version */

#define FW_VERSION_MAIN 0
#define FW_VERSION_MINOR 0
#define FW_VERSION_BUILD 1

#elif (CONFIG_PRODUCT_ID_SBLED1)

#define PRODUCT_ID "SBLED1"

#define BOARD_CONFIG_DATA_VER 0x0101        /* 对应 cfg_board_t::version */
#define APP_CONFIG_DATA_VER 0               /* 对应 cfg_app_t::version */
#define LEDSTRIP_CONFIG_DATA_VER 0x00000001 /* 对应 cfg_led_strip_t ::version */

#define FW_VERSION_MAIN 6
#define FW_VERSION_MINOR 1
#define FW_VERSION_BUILD 2

#else
#error 未定义配置
#endif

#include "./version_build.h"
