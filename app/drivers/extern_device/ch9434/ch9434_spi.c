/**
 * @file ch9434_spi.c
 * @brief CH9434M SPI 底层通信实现 (占位文件)
 * @version 1.0
 * @date 2026-05-14
 *
 * SPI 底层通信功能已整合到 ch9434.c 中。
 * 本文件保留以保持源码文件结构兼容性。
 *
 * 所有 SPI 相关功能 (设备管理器、寄存器读写、SPI 传输、时钟初始化等)
 * 均在 ch9434.c 中实现。
 */

#include "ch9434_priv.h"
#include "ch9434.h"
#include "sys_log.h"

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
#undef SYS_LOG_DOMAIN
#define SYS_LOG_DOMAIN "CH9434_SPI"