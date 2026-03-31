/**
 * @file filter_shell.h
 * @brief 滤波器 Shell 命令头文件
 * @version 1.0
 * @date 2026-03-31
 */

#ifndef _FILTER_SHELL_H_
#define _FILTER_SHELL_H_

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 注册滤波器 Shell 命令
 */
void filter_shell_register(void);

/**
 * @brief 注销滤波器 Shell 命令
 */
void filter_shell_unregister(void);

#ifdef __cplusplus
}
#endif

#endif /* _FILTER_SHELL_H_ */
