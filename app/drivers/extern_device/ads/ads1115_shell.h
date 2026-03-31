/**
 * @file ads1115_shell.h
 * @brief ADS1115 Shell 命令头文件
 * @version 1.0
 * @date 2026-03-31
 *
 * Shell命令结构:
 * ads1115 <sub-command> [arguments...]
 */

#ifndef _ADS1115_SHELL_H_
#define _ADS1115_SHELL_H_

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 注册 ADS1115 Shell 命令
 * @note 通常在系统初始化时调用
 */
void ads1115_shell_register(void);

/**
 * @brief 注销 ADS1115 Shell 命令
 */
void ads1115_shell_unregister(void);

#ifdef __cplusplus
}
#endif

#endif /* _ADS1115_SHELL_H_ */
