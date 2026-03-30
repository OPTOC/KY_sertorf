/**
 * @file fz235_shell.h
 * @brief FZ235 电子负载设备 Shell 命令
 * @version 1.0
 * @date 2026-03-30
 *
 * @copyright Copyright (c) 2026
 *
 */

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 注册 FZ235 Shell 命令
 * 在系统启动时调用一次
 */
void fz235_shell_register(void);

/**
 * @brief 注销 FZ235 Shell 命令
 */
void fz235_shell_unregister(void);

#ifdef __cplusplus
}
#endif
