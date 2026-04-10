/**
 * @file wotest_factory.c
 * @brief WOTEST 工厂测试自动化模块实现
 * @version 1.0
 * @date 2026-04-09
 */

#include "wotest_factory.h"
#include "wotest.h"
#include "uart_screen/uart_screen.h"
#include "config/app_config.h"
#include "os/os.h"
#include "sys_log.h"
#include <math.h>
#include <string.h>

#define SYS_LOG_DOMAIN "wotest_factory"

/* ============================================================================
 * 私有变量
 * ============================================================================ */

/* 工厂测试状态 */
static wotest_factory_state_t s_factory_state = {
    .phase = WOTEST_FACTORY_PHASE_IDLE,
    .static_pass_count = 0,
    .dynamic_pass_count = 0,
    .current_item = 0,
    .item_start_time = 0,
    .send_count = 0,
    .load_was_enabled = false,
    .last_error_code = 0,
    .sample_count = 0,
    .item_passed = false,
};

/* 工厂测试配置 */
static wotest_factory_config_t s_factory_config = {
    .voltage_tolerance = 0.5f,        /* 电压容差 ±0.5V */
    .current_tolerance_pct = 0.1f,    /* 电流容差 ±10% */
};

/* 初始化标志 */
static bool s_factory_initialized = false;

/* 待发送的状态码 */
static uint8_t s_pending_result_code = 0;

/* ============================================================================
 * 私有函数
 * ============================================================================ */

/**
 * @brief 复位工厂测试状态
 */
static void _reset_state(void)
{
    s_factory_state.phase = WOTEST_FACTORY_PHASE_IDLE;
    s_factory_state.static_pass_count = 0;
    s_factory_state.dynamic_pass_count = 0;
    s_factory_state.current_item = 0;
    s_factory_state.item_start_time = 0;
    s_factory_state.send_count = 0;
    s_factory_state.last_error_code = 0;
    s_factory_state.sample_count = 0;
    s_factory_state.item_passed = false;
    s_pending_result_code = 0;

    SYS_LOG_INF("Factory test state reset");
}

/**
 * @brief 检查当前项是否在容差范围内
 * @param measured 实测值
 * @param reference 参考值
 * @param is_current 是否为电流项
 * @return true=通过, false=失败
 */
static bool _check_tolerance(float measured, float reference, bool is_current)
{
    float tolerance;
    if (is_current) {
        tolerance = reference * s_factory_config.current_tolerance_pct;
    } else {
        tolerance = s_factory_config.voltage_tolerance;
    }

    float diff = fabsf(measured - reference);
    return diff <= tolerance;
}

/**
 * @brief 获取指定测试项的实测值
 * @param item 测试项
 * @return 实测值
 */
static float _get_measured_value(wotest_test_item_t item)
{
    const wotest_state_t *state = wotest_get_state();
    if (!state) {
        return 0.0f;
    }

    switch (item) {
        case WOTEST_TEST_ITEM_FC_VOLTAGE:
            return state->items[WOTEST_ITEM_FC_VOLTAGE].measured;
        case WOTEST_TEST_ITEM_FC_CURRENT:
            return state->items[WOTEST_ITEM_FC_CURRENT].measured;
        case WOTEST_TEST_ITEM_SERVO_VOLTAGE:
            return state->items[WOTEST_ITEM_SERVO_VOLTAGE].measured;
        case WOTEST_TEST_ITEM_SERVO_CURRENT:
            return state->items[WOTEST_ITEM_SERVO_CURRENT].measured;
        case WOTEST_TEST_ITEM_TOTAL_VOLTAGE:
            return state->items[WOTEST_ITEM_TOTAL_VOLTAGE].measured;
        case WOTEST_TEST_ITEM_TOTAL_CURRENT:
            return state->items[WOTEST_ITEM_TOTAL_CURRENT].measured;
        default:
            return 0.0f;
    }
}

/**
 * @brief 检查测试项是否为电流项
 * @param item 测试项
 * @return true=电流项, false=电压项
 */
static bool _is_current_item(wotest_test_item_t item)
{
    return (item == WOTEST_TEST_ITEM_FC_CURRENT ||
            item == WOTEST_TEST_ITEM_SERVO_CURRENT ||
            item == WOTEST_TEST_ITEM_TOTAL_CURRENT);
}

/**
 * @brief 获取静态测试失败码
 * @param item 失败的测试项
 * @return 错误码
 */
static uint8_t _get_static_error_code(wotest_test_item_t item)
{
    return WOTEST_RESULT_STATIC_FAIL_FC_VOLTAGE + item;
}

/**
 * @brief 获取动态测试失败码
 * @param item 失败的测试项
 * @return 错误码
 */
static uint8_t _get_dynamic_error_code(wotest_test_item_t item)
{
    return WOTEST_RESULT_DYNAMIC_FAIL_FC_VOLTAGE + item;
}

/**
 * @brief 静态测试阶段处理
 * @return 需要发送的状态码，0表示无需发送
 */
static uint8_t _process_static_test(void)
{
    uint32_t now = os_get_sys_time();
    float measured = _get_measured_value(s_factory_state.current_item);
    float reference = s_factory_config.static_reference[s_factory_state.current_item];
    bool is_current = _is_current_item(s_factory_state.current_item);

    /* 检查是否在容差范围内 */ // 跳过静态舵机飞控的电流检测
    if (!_check_tolerance(measured, reference, is_current) && (s_factory_state.current_item != WOTEST_ITEM_FC_CURRENT && s_factory_state.current_item != WOTEST_ITEM_SERVO_CURRENT)) {
        /* 当前采样点失败，标记该项失败 */
        s_factory_state.item_passed = false;
    }

    s_factory_state.sample_count++;
    s_factory_state.send_count++;

    /* 发送测试进度状态 (10Hz) */
    uart_screen_send_test_status(1,  /* phase=1 静态测试 */
                                   s_factory_state.static_pass_count,
                                   s_factory_state.dynamic_pass_count,
                                   s_factory_state.current_item,
                                   s_factory_state.send_count);

    /* 检查是否完成2秒测试 */
    if (now - s_factory_state.item_start_time >= WOTEST_TEST_ITEM_DURATION_MS) {
        if (s_factory_state.item_passed) {
            /* 当前项通过 */
            s_factory_state.static_pass_count++;
            SYS_LOG_INF("Static test item %d passed (%.2f vs %.2f)",
                        s_factory_state.current_item, measured, reference);

            /* 移动到下一项 */
            s_factory_state.current_item++;
            if (s_factory_state.current_item >= WOTEST_TEST_ITEM_COUNT) {
                /* 静态测试全部完成，准备进入动态测试 */
                s_factory_state.phase = WOTEST_FACTORY_PHASE_DYNAMIC_TEST;
                s_factory_state.current_item = 0;
                s_factory_state.item_start_time = now + WOTEST_TEST_LOAD_STABLE_MS;
                s_factory_state.sample_count = 0;
                s_factory_state.item_passed = true;

                SYS_LOG_INF("Static test all passed, entering dynamic test phase");

                /* 开启负载 */
                wotest_load_on();

                /* 发送状态：静态测试全部完成 */
                uart_screen_send_test_status(1,  /* phase=1 静态测试完成 */
                                               WOTEST_TEST_ITEM_COUNT,  /* 全部通过 */
                                               0,
                                               0,  /* 当前项重置为0 */
                                               s_factory_state.send_count);

                return WOTEST_RESULT_STATIC_PASS;
            } else {
                /* 开始下一项测试 */
                s_factory_state.item_start_time = now;
                s_factory_state.sample_count = 0;
                s_factory_state.item_passed = true;
            }
        } else {
            /* 当前项失败，结束测试 */
            uint8_t error_code = _get_static_error_code(s_factory_state.current_item);

            SYS_LOG_WRN("Static test item %d failed (%.2f vs %.2f), error code: 0x%02X",
                        s_factory_state.current_item, measured, reference, error_code);

            /* 关闭负载 */
            wotest_load_off();
            wotest_load_stop();
            /* 发送状态：静态测试失败 测试结束*/
            uart_screen_send_test_status(3,  
                                           s_factory_state.static_pass_count,
                                           0,  /* 动态通过数 */
                                           s_factory_state.current_item,
                                           s_factory_state.send_count);

            /* 保存错误码到外部变量 */
            s_pending_result_code = error_code;

            /* 重置状态为空闲，准备下次测试 */
            _reset_state();

            return error_code;
        }
    }

    return 0;
}

/**
 * @brief 动态测试阶段处理
 * @return 需要发送的状态码，0表示无需发送
 */
static uint8_t _process_dynamic_test(void)
{
    uint32_t now = os_get_sys_time();

    /* 等待负载稳定 */
    if (s_factory_state.item_start_time > now) {
        s_factory_state.send_count++;
        /* 发送测试进度状态 - 负载稳定中 */
        uart_screen_send_test_status(2,  /* phase=2 动态测试 */
                                       s_factory_state.static_pass_count,
                                       s_factory_state.dynamic_pass_count,
                                       s_factory_state.current_item,
                                       s_factory_state.send_count);
        return 0;
    }

    float measured = _get_measured_value(s_factory_state.current_item);
    float reference = s_factory_config.dynamic_reference[s_factory_state.current_item];
    bool is_current = _is_current_item(s_factory_state.current_item);

    /* 检查是否在容差范围内 */
    if (!_check_tolerance(measured, reference, is_current)) {
        /* 当前采样点失败，标记该项失败 */
        s_factory_state.item_passed = false;
    }

    s_factory_state.sample_count++;
    s_factory_state.send_count++;

    /* 发送测试进度状态 (10Hz) */
    uart_screen_send_test_status(2,  /* phase=2 动态测试 */
                                   s_factory_state.static_pass_count,
                                   s_factory_state.dynamic_pass_count,
                                   s_factory_state.current_item,
                                   s_factory_state.send_count);

    /* 检查是否完成2秒测试 */
    if ((now - (s_factory_state.item_start_time - WOTEST_TEST_LOAD_STABLE_MS)) >= WOTEST_TEST_ITEM_DURATION_MS) {
        if (s_factory_state.item_passed) {
            /* 当前项通过 */
            s_factory_state.dynamic_pass_count++;
            SYS_LOG_INF("Dynamic test item %d passed (%.2f vs %.2f)",
                        s_factory_state.current_item, measured, reference);

            /* 移动到下一项 */
            s_factory_state.current_item++;
            if (s_factory_state.current_item >= WOTEST_TEST_ITEM_COUNT) {
                /* 动态测试全部完成，测试结束 */

                SYS_LOG_INF("Dynamic test all passed, factory test completed");

                /* 关闭负载 */
                wotest_load_off();
                wotest_load_stop();
                /* 发送状态：全部测试完成 */
                uart_screen_send_test_status(3,  /* phase=3 完成 */
                                               WOTEST_TEST_ITEM_COUNT,
                                               WOTEST_TEST_ITEM_COUNT,
                                               0,  /* 当前项重置为0 */
                                               s_factory_state.send_count);

                /* 保存成功结果码 */
                s_pending_result_code = WOTEST_RESULT_ALL_PASS;

                /* 重置状态为空闲，准备下次测试 */
                _reset_state();

                return WOTEST_RESULT_ALL_PASS;
            } else {
                /* 开始下一项测试 */
                s_factory_state.item_start_time = now + WOTEST_TEST_LOAD_STABLE_MS;
                s_factory_state.sample_count = 0;
                s_factory_state.item_passed = true;
            }
        } else {
            /* 当前项失败，结束测试 */
            uint8_t error_code = _get_dynamic_error_code(s_factory_state.current_item);

            SYS_LOG_WRN("Dynamic test item %d failed (%.2f vs %.2f), error code: 0x%02X",
                        s_factory_state.current_item, measured, reference, error_code);

            /* 关闭负载 */
            wotest_load_off();
            wotest_load_stop();
            /* 发送状态：动态测试失败 测试结束*/
            uart_screen_send_test_status(3,  
                                           WOTEST_TEST_ITEM_COUNT,  /* 静态全部通过 */
                                           s_factory_state.dynamic_pass_count,
                                           s_factory_state.current_item,
                                           s_factory_state.send_count);

            /* 保存错误码到外部变量 */
            s_pending_result_code = error_code;

            /* 重置状态为空闲，准备下次测试 */
            _reset_state();

            return error_code;
        }
    }

    return 0;
}

/* ============================================================================
 * 公共接口实现
 * ============================================================================ */

int wotest_factory_init(void)
{
    if (s_factory_initialized) {
        SYS_LOG_WRN("Factory test module already initialized");
        return 0;
    }

    /* 从 NVS 加载参考值 */
    for (int i = 0; i < WOTEST_TEST_ITEM_COUNT; i++) {
        s_factory_config.static_reference[i] = g_cfg_app->wotest_reference.reference[i];
        s_factory_config.dynamic_reference[i] = g_cfg_app->wotest_reference.dynamic_reference[i];
    }

    _reset_state();
    s_factory_initialized = true;

    SYS_LOG_INF("Factory test module initialized");
    SYS_LOG_INF("Static references: [%.2f, %.2f, %.2f, %.2f, %.2f, %.2f]",
                s_factory_config.static_reference[0],
                s_factory_config.static_reference[1],
                s_factory_config.static_reference[2],
                s_factory_config.static_reference[3],
                s_factory_config.static_reference[4],
                s_factory_config.static_reference[5]);
    SYS_LOG_INF("Dynamic references: [%.2f, %.2f, %.2f, %.2f, %.2f, %.2f]",
                s_factory_config.dynamic_reference[0],
                s_factory_config.dynamic_reference[1],
                s_factory_config.dynamic_reference[2],
                s_factory_config.dynamic_reference[3],
                s_factory_config.dynamic_reference[4],
                s_factory_config.dynamic_reference[5]);

    return 0;
}

void wotest_factory_deinit(void)
{
    if (s_factory_initialized) {
        wotest_factory_stop(true);
        s_factory_initialized = false;
        SYS_LOG_INF("Factory test module deinitialized");
    }
}

int wotest_factory_start(void)
{
    if (!s_factory_initialized) {
        SYS_LOG_ERR("Factory test module not initialized");
        return -1;
    }

    if (s_factory_state.phase != WOTEST_FACTORY_PHASE_IDLE) {
        SYS_LOG_WRN("Factory test already running");
        return -1;
    }

    /* 清除缓存，复位状态 */
    _reset_state();

    /* 记录当前负载状态 */
    const wotest_state_t *wotest_state = wotest_get_state();
    s_factory_state.load_was_enabled = wotest_state ? wotest_state->load_enabled : false;

    /* 确保负载关闭（静态测试需要） */
    if (s_factory_state.load_was_enabled) {
        wotest_load_off();
        os_thread_sleep(100); /* 等待负载关闭稳定 */
    }

    /* 进入静态测试阶段 */
    s_factory_state.phase = WOTEST_FACTORY_PHASE_STATIC_TEST;
    s_factory_state.item_start_time = os_get_sys_time();
    s_factory_state.item_passed = true;
    s_factory_state.sample_count = 0;

    SYS_LOG_INF("Factory test started - Static test phase");
    return 0;
}

void wotest_factory_stop(bool close_load)
{
    if (s_factory_state.phase == WOTEST_FACTORY_PHASE_IDLE) {
        return;
    }

    /* 恢复负载状态 */
    if (close_load) {
        wotest_load_off();
    } else if (s_factory_state.load_was_enabled) {
        wotest_load_on();
    }

    /* 复位状态 */
    _reset_state();

    SYS_LOG_INF("Factory test stopped");
}

uint8_t wotest_factory_update(void)
{
    if (!s_factory_initialized) {
        return 0;
    }

    /* 如果有待发送的结果码，优先返回 */
    if (s_pending_result_code != 0) {
        uint8_t code = s_pending_result_code;
        s_pending_result_code = 0;
        return code;
    }

    switch (s_factory_state.phase) {
        case WOTEST_FACTORY_PHASE_STATIC_TEST:
            return _process_static_test();

        case WOTEST_FACTORY_PHASE_DYNAMIC_TEST:
            return _process_dynamic_test();

        case WOTEST_FACTORY_PHASE_COMPLETED:
        case WOTEST_FACTORY_PHASE_ERROR:
        case WOTEST_FACTORY_PHASE_IDLE:
        default:
            break;
    }

    return 0;
}

const wotest_factory_state_t* wotest_factory_get_state(void)
{
    return &s_factory_state;
}

wotest_factory_config_t* wotest_factory_get_config(void)
{
    return &s_factory_config;
}

int wotest_factory_set_static_reference(wotest_test_item_t item, float value)
{
    if (item >= WOTEST_TEST_ITEM_COUNT) {
        return -1;
    }
    s_factory_config.static_reference[item] = value;
    return 0;
}

int wotest_factory_set_dynamic_reference(wotest_test_item_t item, float value)
{
    if (item >= WOTEST_TEST_ITEM_COUNT) {
        return -1;
    }
    s_factory_config.dynamic_reference[item] = value;
    return 0;
}

int wotest_factory_set_static_references(const float values[6])
{
    if (!values) {
        return -1;
    }
    for (int i = 0; i < 6; i++) {
        s_factory_config.static_reference[i] = values[i];
    }
    return 0;
}

int wotest_factory_set_dynamic_references(const float values[6])
{
    if (!values) {
        return -1;
    }
    for (int i = 0; i < 6; i++) {
        s_factory_config.dynamic_reference[i] = values[i];
    }
    return 0;
}

bool wotest_factory_is_running(void)
{
    return (s_factory_state.phase == WOTEST_FACTORY_PHASE_STATIC_TEST ||
            s_factory_state.phase == WOTEST_FACTORY_PHASE_DYNAMIC_TEST);
}

const char* wotest_factory_phase_to_string(wotest_factory_phase_t phase)
{
    switch (phase) {
        case WOTEST_FACTORY_PHASE_IDLE:        return "IDLE";
        case WOTEST_FACTORY_PHASE_STATIC_TEST: return "STATIC_TEST";
        case WOTEST_FACTORY_PHASE_DYNAMIC_TEST:return "DYNAMIC_TEST";
        case WOTEST_FACTORY_PHASE_COMPLETED:   return "COMPLETED";
        case WOTEST_FACTORY_PHASE_ERROR:       return "ERROR";
        default:                                return "UNKNOWN";
    }
}

const char* wotest_factory_result_to_string(uint8_t result)
{
    switch (result) {
        case WOTEST_RESULT_IDLE:                      return "IDLE";
        case WOTEST_RESULT_STATIC_PASS:               return "STATIC_PASS";
        case WOTEST_RESULT_DYNAMIC_PASS:              return "DYNAMIC_PASS";
        case WOTEST_RESULT_ALL_PASS:                  return "ALL_PASS";
        case WOTEST_RESULT_STATIC_FAIL_FC_VOLTAGE:    return "STATIC_FAIL_FC_VOLTAGE";
        case WOTEST_RESULT_STATIC_FAIL_FC_CURRENT:    return "STATIC_FAIL_FC_CURRENT";
        case WOTEST_RESULT_STATIC_FAIL_SERVO_VOLTAGE: return "STATIC_FAIL_SERVO_VOLTAGE";
        case WOTEST_RESULT_STATIC_FAIL_SERVO_CURRENT: return "STATIC_FAIL_SERVO_CURRENT";
        case WOTEST_RESULT_STATIC_FAIL_TOTAL_VOLTAGE: return "STATIC_FAIL_TOTAL_VOLTAGE";
        case WOTEST_RESULT_STATIC_FAIL_TOTAL_CURRENT: return "STATIC_FAIL_TOTAL_CURRENT";
        case WOTEST_RESULT_DYNAMIC_FAIL_FC_VOLTAGE:   return "DYNAMIC_FAIL_FC_VOLTAGE";
        case WOTEST_RESULT_DYNAMIC_FAIL_FC_CURRENT:   return "DYNAMIC_FAIL_FC_CURRENT";
        case WOTEST_RESULT_DYNAMIC_FAIL_SERVO_VOLTAGE:return "DYNAMIC_FAIL_SERVO_VOLTAGE";
        case WOTEST_RESULT_DYNAMIC_FAIL_SERVO_CURRENT:return "DYNAMIC_FAIL_SERVO_CURRENT";
        case WOTEST_RESULT_DYNAMIC_FAIL_TOTAL_VOLTAGE:return "DYNAMIC_FAIL_TOTAL_VOLTAGE";
        case WOTEST_RESULT_DYNAMIC_FAIL_TOTAL_CURRENT:return "DYNAMIC_FAIL_TOTAL_CURRENT";
        default:                                      return "UNKNOWN";
    }
}
