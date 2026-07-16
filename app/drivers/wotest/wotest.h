/**
 * @file wotest.h
 * @brief WOTEST 工厂测试模块 - 飞控电源板测试工装
 * @version 1.0
 * @date 2026-04-01
 *
 * @copyright Copyright (c) 2026
 *
 * 功能概述：
 * - 通过 FZ235 电子负载测量舵机供电和飞控供电的电压、电流
 * - 通过 ADS1115 ADC 测量总供电的电压、电流
 * - 使用二阶巴特沃斯低通滤波器对数据进行处理
 * - 通过串口屏幕显示测试状态和参数设置界面
 * - 实现测试状态管理和通过/失败判定逻辑
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "wotest_key.h"

#define CURRENT_COMPENSATION 0.73f   /* 电流补偿值 (A)，根据实际测量调整 */
/* 前向声明，打破 wotest_factory.h 的循环依赖 */
typedef struct wotest_factory_state_s wotest_factory_state_t;
#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * 常量定义
 * ============================================================================ */

/* FZ235 设备独立启用开关（可分别控制舵机、飞控、ESC FZ235） */
#ifndef WOTEST_ENABLE_FZ235_SERVO
#define WOTEST_ENABLE_FZ235_SERVO    1    /* 舵机供电 FZ235，默认启用 */
#endif

#ifndef WOTEST_ENABLE_FZ235_FC
#define WOTEST_ENABLE_FZ235_FC       1    /* 飞控供电 FZ235，默认启用 */
#endif

#ifndef WOTEST_ENABLE_FZ235_ESC
#define WOTEST_ENABLE_FZ235_ESC     1    /* ESC 负载 FZ235，默认启用 */
#endif

/* 设备 ID（按 demand: ESC=UART1, SERVO=UART2, FC=UART3） */
#define WOTEST_FZ235_ESC_ID      2    /* ESC (FZ235 #2, UART1) */
#define WOTEST_FZ235_SERVO_ID    0    /* 舵机供电 (FZ235 #0, UART2) */
#define WOTEST_FZ235_FC_ID       1    /* 飞控供电 (FZ235 #1, UART3) */
#define WOTEST_ADS1115_ID          0       /* ADS1115 设备 ID */

/* 错误码定义 */
#define WOTEST_OK                  0
#define WOTEST_ERR_INVALID_PARAM   -1
#define WOTEST_ERR_NOT_INIT        -2
#define WOTEST_ERR_NO_DEVICE       -3
#define WOTEST_ERR_COMM_FAIL       -4
#define WOTEST_ERR_NO_MEMORY       -5

/* 默认参考值 静态*/
#define WOTEST_DEFAULT_SERVO_VOLTAGE_REF   5.2f   /* 舵机参考电压 (V) */
#define WOTEST_DEFAULT_SERVO_CURRENT_REF   0.0f    /* 舵机参考电流 (A) */
#define WOTEST_DEFAULT_FC_VOLTAGE_REF      5.0f    /* 飞控参考电压 (V) */
#define WOTEST_DEFAULT_FC_CURRENT_REF      0.0f    /* 飞控参考电流 (A) */
#define WOTEST_DEFAULT_TOTAL_VOLTAGE_REF   18.8f   /* 总参考电压 (V) */
#define WOTEST_DEFAULT_TOTAL_CURRENT_REF   0.8f    /* 总参考电流 (A) */

/* 默认参考值 动态*/
#define WOTEST_DYNAMIC_DEFAULT_SERVO_VOLTAGE_REF   5.0f   /* 舵机参考电压 (V) */
#define WOTEST_DYNAMIC_DEFAULT_SERVO_CURRENT_REF   1.0f    /* 舵机参考电流 (A) */
#define WOTEST_DYNAMIC_DEFAULT_FC_VOLTAGE_REF      4.8f    /* 飞控参考电压 (V) */
#define WOTEST_DYNAMIC_DEFAULT_FC_CURRENT_REF      1.0f    /* 飞控参考电流 (A) */
#define WOTEST_DYNAMIC_DEFAULT_TOTAL_VOLTAGE_REF   18.8f   /* 总参考电压 (V) */
#define WOTEST_DYNAMIC_DEFAULT_TOTAL_CURRENT_REF   0.8f    /* 总参考电流 (A) */

/* 默认负载电流 */
#define WOTEST_DEFAULT_SERVO_LOAD_CURRENT  1.0f    /* 舵机负载电流 (A) */
#define WOTEST_DEFAULT_FC_LOAD_CURRENT     1.0f    /* 飞控负载电流 (A) */
#define WOTEST_DEFAULT_ESC_LOAD_CURRENT   1.0f    /* ESC 负载电流 (A) */

/* 容差设置 */
#define WOTEST_VOLTAGE_TOLERANCE_ABS       0.5f    /* 电压容差 ±0.5V */
#define WOTEST_CURRENT_TOLERANCE_PCT       0.5f    /* 电流容差 ±10% */

/* 滤波器参数 */
#define WOTEST_FILTER_CUTOFF_FREQ          10.0f   /* 截止频率 (Hz) */
#define WOTEST_FILTER_SAMPLE_RATE          50.0f   /* 采样率 (Hz) */

/* 硬件转换系数（待实测校准） */
#define WOTEST_VOLTAGE_DIVIDER_RATIO_R0    82
#define WOTEST_VOLTAGE_DIVIDER_RATIO_R1    10

// #define WOTEST_VOLTAGE_DIVIDER_RATIO       (WOTEST_VOLTAGE_DIVIDER_RATIO_R0+WOTEST_VOLTAGE_DIVIDER_RATIO_R1)/WOTEST_VOLTAGE_DIVIDER_RATIO_R1   /* 分压比 */
#define WOTEST_VOLTAGE_DIVIDER_RATIO       11.05    // APM电压增益
#define WOTEST_CURRENT_SENSE_GAIN          51.0f   // APM电流增益

#define WOTEST_INIT_TIMEOUT_MS              12000   /* 初始化超时时间 (ms) */
// mini APM 数据        
/*
    未开负载    
        V   17.22
        C   0.40
    开负载 1A
        V   16.96
        C   1.21
    开负载 1.5A
        V   16.87
        C   1.60
    开负载 2A
        V   16.78
        C   2.00
    
*/
/* ============================================================================
 * 数据结构
 * ============================================================================ */

/**
 * @brief 测试项枚举
 */
typedef enum {
    WOTEST_ITEM_FC_VOLTAGE = 0,            /* 飞控电压 */
    WOTEST_ITEM_FC_CURRENT,            /* 飞控电流 */
    WOTEST_ITEM_SERVO_VOLTAGE,          /* 舵机电压 */
    WOTEST_ITEM_SERVO_CURRENT,         /* 舵机电流 */
    WOTEST_ITEM_TOTAL_VOLTAGE,         /* 总电压 */
    WOTEST_ITEM_TOTAL_CURRENT,         /* 总电流 */
    WOTEST_ITEM_COUNT
} wotest_item_t;

/**
 * @brief 测试项状态
 */
typedef struct {
    float reference;         /* 参考值 */
    float measured;          /* 实测值（滤波后） */
    float tolerance;         /* 容差 */
    bool passed;             /* 是否通过 */
} wotest_item_state_t;

/**
 * @brief WOTEST 全局状态
 */
typedef struct {
    wotest_item_state_t items[WOTEST_ITEM_COUNT];
    bool all_passed;         /* 总状态 */
    bool load_enabled;       /* 负载开关状态 */
    bool is_initialized;     /* 初始化标志 */
} wotest_state_t;

/**
 * @brief 校准系数
 */
typedef struct {
    float voltage_divider_ratio;   /* 分压比 */
    float current_sense_gain;      /* 电流增益 */
} wotest_calib_t;

/* ============================================================================
 * API 接口
 * ============================================================================ */

/**
 * @brief 初始化 WOTEST 模块
 * @return 0=成功, <0=失败
 *
 * 初始化流程：
 * 1. 初始化 FZ235 管理器
 * 2. 注册舵机供电 FZ235 (UART0, TX=9, RX=10)
 * 3. 注册飞控供电 FZ235 (UART1, TX=11, RX=12)
 * 4. 设置 FZ235 回调
 * 5. 初始化 ADS1115 管理器
 * 6. 注册 ADS1115 (I2C0, ADDR=0x48, SDA=6, SCL=7)
 * 7. 初始化滤波器
 * 8. 初始化默认参考值和容差
 * 9. 启动 ADS1115 轮询线程 (50Hz)
 * 10. 初始化串口屏幕
 * 11. 启动 FZ235 数据上传
 */
int wotest_init(void);

/**
 * @brief 反初始化 WOTEST 模块
 */
void wotest_deinit(void);

int wotest_load_start(void);
int wotest_load_stop(void);
/**
 * @brief 开启负载
 * @return 0=成功, <0=失败
 */
int wotest_load_on(void);

/**
 * @brief 关闭负载
 * @return 0=成功, <0=失败
 */
int wotest_load_off(void);

/**
 * @brief 设置舵机负载电流
 * @param current 电流值 (A)
 * @return 0=成功, <0=失败
 */
int wotest_set_servo_load_current(float current);

/**
 * @brief 设置飞控负载电流
 * @param current 电流值 (A)
 * @return 0=成功, <0=失败
 */
int wotest_set_fc_load_current(float current);

/**
 * @brief 设置参考值
 * @param item 测试项
 * @param value 参考值
 * @return 0=成功, <0=失败
 */
int wotest_set_reference(wotest_item_t item, float value);

/**
 * @brief 获取当前状态
 * @return 状态结构指针
 */
const wotest_state_t* wotest_get_state(void);

/**
 * @brief 更新测试状态（手动触发）
 */
void wotest_update(void);

/**
 * @brief 启动自动更新
 * @param interval_ms 更新间隔 (ms)
 * @return 0=成功, <0=失败
 */
int wotest_start_auto_update(uint32_t interval_ms);

/**
 * @brief 停止自动更新
 */
void wotest_stop_auto_update(void);

/**
 * @brief 设置校准系数
 * @param voltage_ratio 分压比
 * @param current_gain 电流增益
 */
void wotest_set_calibration(float voltage_ratio, float current_gain);

/**
 * @brief 获取校准系数
 * @param calib 校准系数输出
 */
void wotest_get_calibration(wotest_calib_t *calib);

/**
 * @brief 检查模块是否已初始化
 * @return true=已初始化, false=未初始化
 */
bool wotest_is_initialized(void);

/**
 * @brief 检查初始化是否完全成功（用于开启工厂测试模式）
 * @return true=初始化成功，可开启工厂测试模式, false=初始化未完成或失败
 */
bool wotest_init_completed(void);

/**
 * @brief 发送静态参考值到屏幕
 */
void wotest_send_static_reference(void);

/**
 * @brief 发送动态参考值到屏幕
 */
void wotest_send_dynamic_reference(void);

/**
 * @brief 开启 ESC 负载（启动数据上传 + 开启负载）
 * @return 0=成功, <0=失败
 */
int wotest_esc_load_on(void);

/**
 * @brief 关闭 ESC 负载
 * @return 0=成功, <0=失败
 */
int wotest_esc_load_off(void);

/**
 * @brief 设置 ESC 负载电流
 * @param current 电流值 (A)
 * @return 0=成功, <0=失败
 */
int wotest_set_esc_load_current(float current);

/**
 * @brief 启动 ESC 设备（开启数据上传）
 * @return 0=成功, <0=失败
 */
int wotest_load_esc_start(void);

/**
 * @brief 停止 ESC 设备（关闭数据上传）
 * @return 0=成功, <0=失败
 */
int wotest_load_esc_stop(void);

/* ============================================================================
 * 工厂测试 API (引用 wotest_factory.h)
 * ============================================================================ */

#include "wotest_factory.h"

/**
 * @brief 启动工厂测试
 * @return 0=成功启动, <0=失败
 */
int wotest_factory_start(void);

/**
 * @brief 停止工厂测试
 * @param close_load 是否关闭负载
 */
void wotest_factory_stop(bool close_load);

/**
 * @brief 获取工厂测试状态
 * @return 工厂测试状态指针
 */
const struct wotest_factory_state_s* wotest_factory_get_state(void);


#ifdef __cplusplus
}
#endif
