/**
 * @file wotest_factory.h
 * @brief WOTEST 工厂测试自动化模块
 * @version 1.0
 * @date 2026-04-09
 *
 * @copyright Copyright (c) 2026
 *
 * 功能概述：
 * - 实现静态测试和动态测试的自动化流程
 * - 状态机管理测试流程
 * - 10Hz 状态上报到串口屏幕
 * - 错误检测和立即停止机制
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "wotest.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * 常量定义
 * ============================================================================ */

/* 测试阶段定义 */
typedef enum {
    WOTEST_FACTORY_PHASE_IDLE = 0,          /* 空闲状态 */
    WOTEST_FACTORY_PHASE_STATIC_TEST,       /* 静态测试中 */
    WOTEST_FACTORY_PHASE_DYNAMIC_TEST_1,    /* 动态测试阶段1（ESC负载） */
    WOTEST_FACTORY_PHASE_DYNAMIC_TEST_2,    /* 动态测试阶段2（FC+舵机负载） */
    WOTEST_FACTORY_PHASE_COMPLETED,          /* 测试完成 */
    WOTEST_FACTORY_PHASE_ERROR,              /* 测试失败 */
} wotest_factory_phase_t;

/* 测试结果码 */
typedef enum {
    WOTEST_RESULT_IDLE            = 0x00,   /* 空闲/无测试 */
    WOTEST_RESULT_STATIC_PASS     = 0x01,   /* 静态测试通过 */
    WOTEST_RESULT_DYN1_PASS       = 0x02,   /* 动态阶段1（ESC）通过 */
    WOTEST_RESULT_DYN2_PASS       = 0x03,   /* 动态阶段2（FC/SER）通过 */
    WOTEST_RESULT_ALL_PASS        = 0x04,   /* 全部通过 */
    /* 静态测试失败码（0x10-0x15） */
    WOTEST_RESULT_STATIC_FAIL_FC_VOLTAGE    = 0x10,  /* 静态-飞控电压失败 */
    WOTEST_RESULT_STATIC_FAIL_FC_CURRENT    = 0x11,  /* 静态-飞控电流失败 */
    WOTEST_RESULT_STATIC_FAIL_SERVO_VOLTAGE = 0x12, /* 静态-舵机电压失败 */
    WOTEST_RESULT_STATIC_FAIL_SERVO_CURRENT = 0x13, /* 静态-舵机电流失败 */
    WOTEST_RESULT_STATIC_FAIL_TOTAL_VOLTAGE  = 0x14, /* 静态-总电压失败 */
    WOTEST_RESULT_STATIC_FAIL_TOTAL_CURRENT  = 0x15, /* 静态-总电流失败 */
    /* 动态阶段1失败码（0x20-0x21） */
    WOTEST_RESULT_DYN1_FAIL_TOTAL_VOLTAGE   = 0x20,  /* 动态阶段1-总电压失败 */
    WOTEST_RESULT_DYN1_FAIL_TOTAL_CURRENT   = 0x21,  /* 动态阶段1-总电流失败 */
    /* 动态阶段2失败码（0x30-0x33） */
    WOTEST_RESULT_DYN2_FAIL_FC_VOLTAGE     = 0x30,  /* 动态阶段2-飞控电压失败 */
    WOTEST_RESULT_DYN2_FAIL_FC_CURRENT     = 0x31,  /* 动态阶段2-飞控电流失败 */
    WOTEST_RESULT_DYN2_FAIL_SERVO_VOLTAGE  = 0x32,  /* 动态阶段2-舵机电压失败 */
    WOTEST_RESULT_DYN2_FAIL_SERVO_CURRENT  = 0x33,  /* 动态阶段2-舵机电流失败 */
    /* 初始化失败错误码（优先级从高到低，数字越小优先级越高） */
    WOTEST_RESULT_INIT_FAIL_CH9434         = 0xE0,  /* CH9434 初始化失败 */
    WOTEST_RESULT_INIT_FAIL_FZ235_SERVO   = 0xE1,  /* FZ235 舵机初始化失败 */
    WOTEST_RESULT_INIT_FAIL_FZ235_FC      = 0xE2,  /* FZ235 飞控初始化失败 */
    WOTEST_RESULT_INIT_FAIL_FZ235_ESC     = 0xE3,  /* FZ235 ESC 初始化失败 */
    WOTEST_RESULT_INIT_FAIL_ADS1115       = 0xE4,  /* ADS1115 初始化失败 */
    WOTEST_RESULT_INIT_FAIL_MULTI         = 0xEF,  /* 多个初始化失败（详见错误列表） */
} wotest_factory_result_t;

/* 初始化错误码最大数量 */
#define WOTEST_MAX_INIT_ERRORS  5

/* 测试项索引 */
typedef enum {
    WOTEST_TEST_ITEM_FC_VOLTAGE = 0,     /* 飞控电压 */
    WOTEST_TEST_ITEM_FC_CURRENT,         /* 飞控电流 */
    WOTEST_TEST_ITEM_SERVO_VOLTAGE,      /* 舵机电压 */
    WOTEST_TEST_ITEM_SERVO_CURRENT,      /* 舵机电流 */
    WOTEST_TEST_ITEM_TOTAL_VOLTAGE,      /* 总电压 */
    WOTEST_TEST_ITEM_TOTAL_CURRENT,      /* 总电流 */
    WOTEST_TEST_ITEM_COUNT
} wotest_test_item_t;

/* 时序参数 */
#define WOTEST_TEST_ITEM_DURATION_MS     2000    /* 单项测试持续时间 2秒 */
#define WOTEST_TEST_SAMPLE_PERIOD_MS     100     /* 采样周期 100ms (10Hz) */
#define WOTEST_TEST_LOAD_STABLE_MS       1200    /* 负载稳定等待时间 1.2秒 */
#define WOTEST_TEST_SAMPLES_PER_ITEM     (WOTEST_TEST_ITEM_DURATION_MS / WOTEST_TEST_SAMPLE_PERIOD_MS)  /* 20次采样 */

/* 通过率判定参数 - 允许错误次数（宏定义，可调整） */
#define WOTEST_TEST_ALLOW_FAIL_COUNT     4      /* 单次测试中允许的错误次数上限 */

/* ============================================================================
 * 数据结构
 * ============================================================================ */

/**
 * @brief 工厂测试状态
 */
typedef struct wotest_factory_state_s {
    wotest_factory_phase_t phase;       /* 当前测试阶段 */
    uint8_t static_pass_count;          /* 静态测试通过项数 (0-6) */
    uint8_t dynamic_pass_count;         /* 动态测试通过项数 (0-6) */
    uint8_t current_item;               /* 当前测试项索引 (0-5) */
    uint32_t item_start_time;           /* 当前项开始时间 (ms) */
    uint16_t send_count;                /* 发送计数器 */
    uint8_t sample_count;               /* 当前项采样计数（总采样次数） */
    uint8_t sample_pass_count;          /* 当前项采样通过次数（在容差范围内） */
    uint8_t sample_fail_count;          /* 当前项采样失败次数（超出容差） */
    bool item_passed;                   /* 当前项是否通过（已废弃，改用通过率） */
    uint8_t last_error_code;            /* 最后错误码 */
    /* 负载原始状态（测试结束后恢复） */
    bool esc_load_was_on;
    bool servo_load_was_on;
    bool fc_load_was_on;
} wotest_factory_state_t;

/**
 * @brief 工厂测试配置
 */
typedef struct {
    float static_reference[WOTEST_TEST_ITEM_COUNT];   /* 静态参考值 */
    float dynamic_reference[WOTEST_TEST_ITEM_COUNT];  /* 动态参考值 */
    float static_tolerance[WOTEST_TEST_ITEM_COUNT];    /* 静态容差值（每项独立） */
    float dynamic_tolerance[WOTEST_TEST_ITEM_COUNT];   /* 动态容差值（每项独立） */
    float esc_load_current;           /* ESC 负载电流 (A) */
} wotest_factory_config_t;

/* ============================================================================
 * API 接口
 * ============================================================================ */

/**
 * @brief 初始化工厂测试模块
 * @return 0=成功, <0=失败
 */
int wotest_factory_init(void);

/**
 * @brief 反初始化工厂测试模块
 */
void wotest_factory_deinit(void);

/**
 * @brief 启动工厂测试
 * @return 0=成功启动, <0=失败
 *
 * 功能：
 * - 清除上一次测试缓存
 * - 复位所有测试状态
 * - 进入静态测试阶段
 */
int wotest_factory_start(void);

/**
 * @brief 停止工厂测试
 * @param close_load 是否关闭负载
 */
void wotest_factory_stop(bool close_load);

/**
 * @brief 更新工厂测试状态（10Hz调用）
 * @return 需要发送的状态码，0表示无需发送
 *
 * 此函数需要在10Hz的定时器或线程中调用，用于执行状态机逻辑
 * 返回非零值时，应将返回值作为测试结果码发送到串口屏幕
 */
uint8_t wotest_factory_update(void);

/**
 * @brief 获取工厂测试状态
 * @return 工厂测试状态结构体指针
 */
const wotest_factory_state_t* wotest_factory_get_state(void);

/**
 * @brief 获取工厂测试配置
 * @return 工厂测试配置结构体指针
 */
wotest_factory_config_t* wotest_factory_get_config(void);

/**
 * @brief 设置静态参考值
 * @param item 测试项
 * @param value 参考值
 * @return 0=成功, <0=失败
 */
int wotest_factory_set_static_reference(wotest_test_item_t item, float value);

/**
 * @brief 设置动态参考值
 * @param item 测试项
 * @param value 参考值
 * @return 0=成功, <0=失败
 */
int wotest_factory_set_dynamic_reference(wotest_test_item_t item, float value);

/**
 * @brief 批量设置静态参考值
 * @param values 6个参考值数组
 * @return 0=成功, <0=失败
 */
int wotest_factory_set_static_references(const float values[6]);

/**
 * @brief 批量设置动态参考值
 * @param values 6个参考值数组
 * @return 0=成功, <0=失败
 */
int wotest_factory_set_dynamic_references(const float values[6]);

/**
 * @brief 批量设置静态容差值
 * @param values 6个容差值数组
 * @return 0=成功, <0=失败
 */
int wotest_factory_set_static_tolerance(const float values[6]);

/**
 * @brief 批量设置动态容差值
 * @param values 6个容差值数组
 * @return 0=成功, <0=失败
 */
int wotest_factory_set_dynamic_tolerance(const float values[6]);

/**
 * @brief 检查是否正在进行工厂测试
 * @return true=测试中, false=空闲
 */
bool wotest_factory_is_running(void);

/**
 * @brief 获取测试阶段字符串描述
 * @param phase 测试阶段
 * @return 字符串描述
 */
const char* wotest_factory_phase_to_string(wotest_factory_phase_t phase);

/**
 * @brief 获取测试结果字符串描述
 * @param result 测试结果码
 * @return 字符串描述
 */
const char* wotest_factory_result_to_string(uint8_t result);

/**
 * @brief 设置 ESC 负载电流
 * @param current 电流值 (A)
 * @return 0=成功, <0=失败
 */
int wotest_factory_set_esc_load_current(float current);

/**
 * @brief 获取 ESC 负载电流
 * @return ESC 负载电流值 (A)
 */
float wotest_factory_get_esc_load_current(void);

/**
 * @brief 设置初始化失败错误码（累计所有失败模块）
 * @param error_code 错误码
 */
void wotest_factory_set_init_error(uint8_t error_code);

/**
 * @brief 获取累计的初始化错误数量
 * @return 错误数量
 */
uint8_t wotest_factory_get_init_error_count(void);

/**
 * @brief 检查是否存在初始化错误
 * @return true=有错误, false=无错误
 */
bool wotest_factory_has_init_errors(void);

/**
 * @brief 获取错误列表（按优先级排序）
 * @param errors 输出错误码数组
 * @param max_len 数组最大长度
 * @return 实际错误数量
 */
uint8_t wotest_factory_get_init_errors(uint8_t *errors, uint8_t max_len);

/**
 * @brief 清除所有初始化错误
 */
void wotest_factory_clear_init_errors(void);

#ifdef __cplusplus
}
#endif
