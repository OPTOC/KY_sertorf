/**
 * @file uart_screen.h
 * @brief 串口屏幕驱动 - 用于 WOTEST 测试工装
 * @version 1.0
 * @date 2026-04-01
 *
 * @copyright Copyright (c) 2026
 *
 * 通信协议：
 * 帧结构: [HEAD(0x5A)][CMD][LEN][DATA][CRC][TAIL(0xA5)]
 * 多字节数据使用大端模式
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * 常量定义
 * ============================================================================ */

/* 串口配置 */
#define UART_SCREEN_UART_NUM        2
#define UART_SCREEN_BAUDRATE        115200
#define UART_SCREEN_TX_PIN          9
#define UART_SCREEN_RX_PIN          10
#define UART_SCREEN_BUFFER_SIZE     512
#define UART_SCREEN_FRAME_MS        10

/* 帧定义 */
#define UART_SCREEN_FRAME_HEAD      0x5A
#define UART_SCREEN_FRAME_TAIL      0xA5
#define UART_SCREEN_MAX_DATA_LEN    12

/* MCU -> 屏幕 命令 */
#define UART_SCREEN_CMD_REPORT_DATA         0x01    /* 上报6个测量值 */
#define UART_SCREEN_CMD_REPORT_STATUS       0x02    /* 上报6项状态 */
#define UART_SCREEN_CMD_REPORT_TOTAL        0x03    /* 上报总状态 */
#define UART_SCREEN_CMD_REPORT_STATIC_REF   0x04    /* 发送静态参考值 */
#define UART_SCREEN_CMD_REPORT_DYNAMIC_REF  0x05    /* 发送动态参考值 */
#define UART_SCREEN_CMD_TEST_STATUS         0x50    /* 测试状态上报 */
#define UART_SCREEN_CMD_TEST_RESULT         0x51    /* 测试结果上报 */
#define UART_SCREEN_CMD_KEY_TRIGGER_MODE    0x52    /* 按键触发工厂测试模式状态通知 */
#define UART_SCREEN_CMD_KEY_RELEASE         0x53    /* 按键松开通知 */

/* 屏幕 -> MCU 命令 */
#define UART_SCREEN_CMD_SET_LOAD            0x11    /* 设置负载电流 */
#define UART_SCREEN_CMD_LOAD_CTRL           0x12    /* 负载开关控制 */
#define UART_SCREEN_CMD_REQ_DATA            0x20    /* 请求测量数据 */
#define UART_SCREEN_CMD_FACTORY_START       0x30    /* 启动工厂测试 */
#define UART_SCREEN_CMD_SET_DYNAMIC_REF     0x31    /* 设置动态参考值 */
#define UART_SCREEN_CMD_GET_TEST_STATUS     0x32    /* 获取测试状态 */
#define UART_SCREEN_CMD_SET_STATIC_REF      0x33    /* 设置静态参考值 */
#define UART_SCREEN_CMD_REQ_STATIC_REF      0x34    /* 获取静态参考值 */
#define UART_SCREEN_CMD_REQ_DYNAMIC_REF     0x35    /* 获取动态参考值 */
#define UART_SCREEN_CMD_FACTORY_START_KEY    0x36    /* 按键触发启动工厂测试（等效按键按下启动） */
#define UART_SCREEN_CMD_SET_STATIC_TOL      0x37    /* 设置静态容差值 */
#define UART_SCREEN_CMD_SET_DYNAMIC_TOL      0x38    /* 设置动态容差值 */
#define UART_SCREEN_CMD_REQ_STATIC_TOL       0x39    /* 获取静态容差值 */
#define UART_SCREEN_CMD_REQ_DYNAMIC_TOL      0x3A    /* 获取动态容差值 */

/* 错误码定义 */
#define UART_SCREEN_OK              0
#define UART_SCREEN_ERR_INIT        -1
#define UART_SCREEN_ERR_NOT_INIT    -2
#define UART_SCREEN_ERR_PARAM       -3
#define UART_SCREEN_ERR_COMM        -4

/* ============================================================================
 * 数据结构
 * ============================================================================ */

/**
 * @brief 测量数据结构（用于上报）
 */
typedef struct {
    float fc_voltage;       /* 飞控电压 (V) */
    float fc_current;       /* 飞控电流 (A) */
    float servo_voltage;    /* 舵机电压 (V) */
    float servo_current;    /* 舵机电流 (A) */
    float total_voltage;    /* 总电压 (V) */
    float total_current;    /* 总电流 (A) */
} uart_screen_data_t;

/**
 * @brief 参考值数据结构（用于上报参考值）
 */
typedef struct {
    int16_t fc_voltage;       /* 飞控电压参考值 (V, ×100) */
    int16_t fc_current;       /* 飞控电流参考值 (A, ×100) */
    int16_t servo_voltage;    /* 舵机电压参考值 (V, ×100) */
    int16_t servo_current;    /* 舵机电流参考值 (A, ×100) */
    int16_t total_voltage;    /* 总电压参考值 (V, ×100) */
    int16_t total_current;    /* 总电流参考值 (A, ×100) */
} uart_screen_reference_t;

/**
 * @brief 屏幕命令回调函数类型
 * @param cmd 命令字节
 * @param data 数据缓冲区
 * @param len 数据长度
 */
typedef void (*uart_screen_cmd_callback_t)(uint8_t cmd, const uint8_t *data, uint8_t len);

/* ============================================================================
 * API 接口
 * ============================================================================ */

/**
 * @brief 初始化串口屏幕
 * @return 0=成功, <0=失败
 */
int uart_screen_init(void);

/**
 * @brief 反初始化串口屏幕
 */
void uart_screen_deinit(void);

/**
 * @brief 发送测量数据到屏幕
 * @param data 测量数据
 * @return 0=成功, <0=失败
 */
int uart_screen_send_data(const uart_screen_data_t *data);

/**
 * @brief 发送状态到屏幕
 * @param status 6项状态数组 (1=通过, 0=失败)
 * @return 0=成功, <0=失败
 */
int uart_screen_send_status(const uint8_t status[6]);

/**
 * @brief 发送总状态到屏幕
 * @param passed 总状态 (1=通过, 0=失败)
 * @return 0=成功, <0=失败
 */
int uart_screen_send_total_status(bool passed);

/**
 * @brief 发送参考值到屏幕
 * @param reference 参考值数据
 * @return 0=成功, <0=失败
 */
int uart_screen_send_reference(const uart_screen_reference_t *reference);

/**
 * @brief 设置命令回调函数
 * @param callback 回调函数
 */
void uart_screen_set_callback(uart_screen_cmd_callback_t callback);

/**
 * @brief 处理接收数据（在接收线程中调用）
 * @param data 接收数据缓冲区
 * @param len 数据长度
 */
void uart_screen_process_rx(const uint8_t *data, uint32_t len);

void uart_screen_rx();
/**
 * @brief 检查串口屏幕是否已初始化
 * @return true=已初始化, false=未初始化
 */
bool uart_screen_is_initialized(void);

/**
 * @brief 发送测试结果到屏幕
 * @param result_code 测试结果码
 * @return 0=成功, <0=失败
 */
int uart_screen_send_test_result(uint8_t result_code);

/**
 * @brief 发送测试状态到屏幕
 * @param phase 测试阶段 (0=空闲, 1=静态, 2=动态, 3=完成)
 * @param static_passed 静态通过项数
 * @param dynamic_passed 动态通过项数
 * @param current_item 当前测试项
 * @param send_count 发送计数
 * @return 0=成功, <0=失败
 */
int uart_screen_send_test_status(uint8_t phase, uint8_t static_passed,
                                   uint8_t dynamic_passed, uint8_t current_item,
                                   uint16_t send_count);

/**
 * @brief 发送动态参考值到屏幕
 * @param reference 动态参考值数据
 * @return 0=成功, <0=失败
 */
int uart_screen_send_dynamic_reference(const uart_screen_reference_t *reference);

/**
 * @brief 发送按键触发工厂测试模式状态到屏幕
 * @param enabled 模式是否启用
 * @return 0=成功, <0=失败
 */
int uart_screen_send_key_trigger_mode(bool enabled);

/**
 * @brief 发送静态容差值到屏幕
 * @param tolerance 容差值数组（×100，电压用V，电流用百分比）
 * @return 0=成功, <0=失败
 */
int uart_screen_send_static_tolerance(const int16_t tolerance[6]);

/**
 * @brief 发送动态容差值到屏幕
 * @param tolerance 容差值数组（×100，电压用V，电流用百分比）
 * @return 0=成功, <0=失败
 */
int uart_screen_send_dynamic_tolerance(const int16_t tolerance[6]);

/**
 * @brief 发送按键松开通知到屏幕
 * @return 0=成功, <0=失败
 */
int uart_screen_send_key_release(void);

#ifdef __cplusplus
}
#endif
