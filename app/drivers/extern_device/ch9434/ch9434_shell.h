/**
 * @file ch9434_shell.h
 * @brief CH9434M Shell 命令头文件
 * @version 1.0
 * @date 2026-05-14
 */

#pragma once

#include "ch9434.h"

/**
 * @brief 注册 CH9434 Shell 命令
 */
void ch9434_shell_register(void);

/**
 * @brief 注销 CH9434 Shell 命令
 */
void ch9434_shell_unregister(void);