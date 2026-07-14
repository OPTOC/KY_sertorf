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
#include "fz235/fz235.h"
#include <math.h>
#include <string.h>

#define SYS_LOG_DOMAIN "wotest_factory"

/* 进度状态发送节流：poll线程10Hz调用，每2次才发1次（降为5Hz） */
#define FACTORY_SEND_STATUS(_phase, _static, _dynamic, _item, _progress) \
    do { if (s_status_send_tick++ % 2 == 0) uart_screen_send_test_status(_phase, _static, _dynamic, _item, _progress); } while (0)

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
    .sample_count = 0,
    .sample_pass_count = 0,
    .sample_fail_count = 0,
    .item_passed = false,
    .last_error_code = 0,
    .esc_load_was_on = false,
    .servo_load_was_on = false,
    .fc_load_was_on = false,
};

/* 工厂测试配置 */
static wotest_factory_config_t s_factory_config = {
    .static_tolerance = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f},
    .dynamic_tolerance = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f},
    .esc_load_current = 2.0f,
};

/* 初始化标志 */
static bool s_factory_initialized = false;

/* 待发送的状态码 */
static uint8_t s_pending_result_code = 0;

/* 初始化错误码数组（按优先级排序） */
static uint8_t s_init_errors[WOTEST_MAX_INIT_ERRORS] = {0};
static uint8_t s_init_error_count = 0;

/* 多错误码发送索引 */
static uint8_t s_init_error_send_index = 0;

/* 进度状态发送节流（5Hz，poll线程10Hz调用时每2次才发1次） */
static uint8_t s_status_send_tick = 0;

void wotest_factory_set_init_error(uint8_t error_code)
{
    /* 累计所有失败模块的错误码（去重） */
    for (uint8_t i = 0; i < s_init_error_count; i++) {
        if (s_init_errors[i] == error_code) {
            return;  /* 已存在，跳过 */
        }
    }
    if (s_init_error_count < WOTEST_MAX_INIT_ERRORS) {
        s_init_errors[s_init_error_count++] = error_code;
        SYS_LOG_WRN("Init error set: 0x%02X (total: %d)", error_code, s_init_error_count);
    }
}

/**
 * @brief 计算测试进度值（基于阶段、当前项和采样进度，稳定不累加）
 * @param phase 测试阶段
 * @param current_item 当前测试项索引
 * @param sample_count 当前项采样计数
 * @param static_passed 静态已通过项数
 * @param dynamic_passed 动态已通过项数
 * @return 进度值 (0~100)
 *
 * 进度计算规则（平滑百分比方式）：
 * - phase=1 (静态): 0% ~ 50%，每项约 8%，单项内平滑递增
 * - phase=2 (动态阶段1): 50% ~ 60%
 * - phase=3 (动态阶段2): 60% ~ 100%
 * - phase=4 (完成): 100%
 * - phase=5 (失败): 100%
 */
static uint16_t _calc_progress(wotest_factory_phase_t phase, uint8_t current_item,
                               uint8_t sample_count,
                               uint8_t static_passed, uint8_t dynamic_passed)
{
    /* 每项的采样次数 */
    const uint16_t samples_per_item = WOTEST_TEST_SAMPLES_PER_ITEM;

    switch (phase) {
        case WOTEST_FACTORY_PHASE_STATIC_TEST:
            /* 静态：0% ~ 50%，每项 8%，单项内采样进度 */
            return static_passed * 8 + (sample_count * 8) / samples_per_item;
        case WOTEST_FACTORY_PHASE_DYNAMIC_TEST_1:
            /* 动态阶段1：50% ~ 60%，2项，每项 5% */
            return 50 + dynamic_passed * 5 + (sample_count * 5) / samples_per_item;
        case WOTEST_FACTORY_PHASE_DYNAMIC_TEST_2:
            /* 动态阶段2：60% ~ 100%，4项，每项 10%
             * 注意：dynamic_passed 在阶段2中是当前阶段的通过项数（0~4）
             * 不能用累计值，需要用 current_item 代替 */
            return 60 + current_item * 10 + (sample_count * 10) / samples_per_item;
        case WOTEST_FACTORY_PHASE_COMPLETED:
            return 100;
        case WOTEST_FACTORY_PHASE_ERROR:
            return 100;
        default:
            return 0;
    }
}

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
    s_factory_state.sample_pass_count = 0;
    s_factory_state.sample_fail_count = 0;
    s_factory_state.item_passed = false;
    s_factory_state.esc_load_was_on = false;
    s_factory_state.servo_load_was_on = false;
    s_factory_state.fc_load_was_on = false;
    /* 注意：不清除初始化错误数组，初始化失败状态需要保持 */

    SYS_LOG_DBG("Factory test state reset");
}

/**
 * @brief 获取动态阶段1错误码
 * @param item 失败的测试项 (4=TOTAL_VOLTAGE, 5=TOTAL_CURRENT)
 * @return 错误码
 */
static uint8_t _get_dynamic_phase1_error_code(uint8_t item)
{
    return (item == WOTEST_TEST_ITEM_TOTAL_VOLTAGE)
        ? WOTEST_RESULT_DYN1_FAIL_TOTAL_VOLTAGE
        : WOTEST_RESULT_DYN1_FAIL_TOTAL_CURRENT;
}

/**
 * @brief 获取动态阶段2错误码
 * @param item 失败的测试项 (0-3)
 * @return 错误码
 */
static uint8_t _get_dynamic_phase2_error_code(uint8_t item)
{
    static const uint8_t codes[] = {
        WOTEST_RESULT_DYN2_FAIL_FC_VOLTAGE,
        WOTEST_RESULT_DYN2_FAIL_FC_CURRENT,
        WOTEST_RESULT_DYN2_FAIL_SERVO_VOLTAGE,
        WOTEST_RESULT_DYN2_FAIL_SERVO_CURRENT,
    };
    return codes[item];
}

/**
 * @brief 关闭所有负载
 */
static void _close_all_loads(void)
{
    extern fz235_device_t* fz235_manager_get_device(uint8_t id);
    fz235_device_t *esc = fz235_manager_get_device(WOTEST_FZ235_ESC_ID);
    fz235_device_t *servo = fz235_manager_get_device(WOTEST_FZ235_SERVO_ID);
    fz235_device_t *fc = fz235_manager_get_device(WOTEST_FZ235_FC_ID);
    if (esc) {
        fz235_load_off(esc);
        fz235_stop(esc);
    }
    if (servo) {
        fz235_load_off(servo);
        fz235_stop(servo);
    }
    if (fc) {
        fz235_load_off(fc);
        fz235_stop(fc);
    }
}

static void _open_loads(void)
{
    extern fz235_device_t* fz235_manager_get_device(uint8_t id);
    fz235_device_t *servo = fz235_manager_get_device(WOTEST_FZ235_SERVO_ID);
    fz235_device_t *fc = fz235_manager_get_device(WOTEST_FZ235_FC_ID);

    /* FC/SERVO 在 wotest_load_start() 时已开启 streaming，
     * 不需要重复发 "start"。这里只发 "on" 减少 SPI 争用。 */
    if (servo) {
        if (!fz235_is_uploading(servo)) {
            fz235_start(servo);
            os_thread_sleep(200);
        }
        fz235_load_on(servo);
        os_thread_sleep(200);
    }
    if (fc) {
        if (!fz235_is_uploading(fc)) {
            fz235_start(fc);
            os_thread_sleep(200);
        }
        fz235_load_on(fc);
        os_thread_sleep(200);
    }
}

/**
 * @brief 检查当前项是否在容差范围内
 * @param item 测试项索引
 * @param measured 实测值
 * @param reference 参考值
 * @param is_static 是否为静态测试（true=静态，false=动态）
 * @return true=通过, false=失败
 */
static bool _check_tolerance(wotest_test_item_t item, float measured, float reference, bool is_static)
{
    (void)is_static;  /* 静态/动态统一使用同一套容差规则 */

    /* 偶数项为电压（绝对容差 V），奇数项为电流（百分比容差） */
    float tolerance;
    if ((item & 0x01) == 0) {
        tolerance = WOTEST_VOLTAGE_TOLERANCE_ABS;
    } else {
        tolerance = fabsf(reference) * WOTEST_CURRENT_TOLERANCE_PCT;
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
 * @brief 检查测试项是否为总供电项（ADS1115 测量）
 * @param item 测试项
 * @return true=总供电项, false=其他
 */
static bool _is_total_item(wotest_test_item_t item)
{
    return (item == WOTEST_TEST_ITEM_TOTAL_VOLTAGE ||
            item == WOTEST_TEST_ITEM_TOTAL_CURRENT);
}

/**
 * @brief 获取静态测试失败码
 * @param item 失败的测试项
 * @return 错误码
 */
static uint8_t _get_static_error_code(wotest_test_item_t item)
{
    return (uint8_t)(WOTEST_RESULT_STATIC_FAIL_FC_VOLTAGE + item);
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

    /* 检查是否在容差范围内，累计通过/失败次数 */
    if (!_check_tolerance(s_factory_state.current_item, measured, reference, true)) {
        s_factory_state.sample_fail_count++;
    } else {
        s_factory_state.sample_pass_count++;
    }

    s_factory_state.sample_count++;

    /* 发送测试进度状态 (10Hz) */
    FACTORY_SEND_STATUS(1,  /* phase=1 静态测试 */
                                   s_factory_state.static_pass_count,
                                   s_factory_state.dynamic_pass_count,
                                   s_factory_state.current_item,
                                   _calc_progress(s_factory_state.phase, s_factory_state.current_item,
                                                  s_factory_state.sample_count,
                                                  s_factory_state.static_pass_count, s_factory_state.dynamic_pass_count));

    /* 检查是否完成2秒测试 */
    if (now - s_factory_state.item_start_time >= WOTEST_TEST_ITEM_DURATION_MS) {
        /* 检查错误次数是否在允许范围内 */
        if (s_factory_state.sample_fail_count <= WOTEST_TEST_ALLOW_FAIL_COUNT) {
            /* 当前项通过（错误次数 <= 允许值） */
            s_factory_state.static_pass_count++;
            SYS_LOG_INF("Static test item %d passed (fail_count=%d, allow=%d, samples: %d/%d)",
                        s_factory_state.current_item, s_factory_state.sample_fail_count,
                        WOTEST_TEST_ALLOW_FAIL_COUNT,
                        s_factory_state.sample_pass_count, s_factory_state.sample_count);

            /* 移动到下一项 */
            s_factory_state.current_item++;
            if (s_factory_state.current_item >= WOTEST_TEST_ITEM_COUNT) {

                SYS_LOG_INF("Static test all passed, entering dynamic test phase 1 (ESC)");

                /* 启动 ESC 负载（开启上传 + 开启负载） */
                extern int wotest_load_esc_start(void);
                extern int wotest_set_esc_load_current(float current);
                extern int wotest_esc_load_on(void);
                wotest_load_esc_start();
                wotest_set_esc_load_current(s_factory_config.esc_load_current);
                wotest_esc_load_on();

                /* 静态测试全部完成，准备进入动态测试阶段1 */
                s_factory_state.phase = WOTEST_FACTORY_PHASE_DYNAMIC_TEST_1;
                s_factory_state.current_item = 4;  /* 从 TOTAL_VOLTAGE 开始 */
                s_factory_state.item_start_time = now + WOTEST_TEST_LOAD_STABLE_MS;
                s_factory_state.sample_count = 0;
                s_factory_state.sample_pass_count = 0;
                s_factory_state.sample_fail_count = 0;
                s_factory_state.item_passed = true;

                os_thread_sleep(2000);  /* 确保状态发送完成 ,并等待负载启动*/
                /* 发送状态：静态测试全部完成 */
                FACTORY_SEND_STATUS(1,
                                               WOTEST_TEST_ITEM_COUNT,
                                               0,
                                               0,
                                               _calc_progress(WOTEST_FACTORY_PHASE_DYNAMIC_TEST_1, 0, 0, WOTEST_TEST_ITEM_COUNT, 0));

                return WOTEST_RESULT_STATIC_PASS;
            } else {
                /* 开始下一项测试 */
                s_factory_state.item_start_time = now;
                s_factory_state.sample_count = 0;
                s_factory_state.sample_pass_count = 0;
                s_factory_state.sample_fail_count = 0;
                s_factory_state.item_passed = true;
            }
        } else {
            /* 当前项失败，结束测试 */
            uint8_t error_code = _get_static_error_code(s_factory_state.current_item);

            SYS_LOG_WRN("Static test item %d failed (fail_count=%d, allow=%d), error code: 0x%02X",
                        s_factory_state.current_item, s_factory_state.sample_fail_count,
                        WOTEST_TEST_ALLOW_FAIL_COUNT, error_code);

            /* 关闭所有负载 */
            _close_all_loads();

            /* 发送状态：静态测试失败 */
            FACTORY_SEND_STATUS(5,
                                           s_factory_state.static_pass_count,
                                           0,
                                           s_factory_state.current_item,
                                           _calc_progress(WOTEST_FACTORY_PHASE_COMPLETED, 0, 0, WOTEST_TEST_ITEM_COUNT, 0));

            /* 保存错误码 */
            s_pending_result_code = error_code;
            _reset_state();

            return error_code;
        }
    }

    return 0;
}

/**
 * @brief 动态测试阶段1处理（ESC 负载，仅测试总电压、总电流）
 * @return 需要发送的状态码，0表示无需发送
 */
static uint8_t _process_dynamic_test_1(void)
{
    uint32_t now = os_get_sys_time();

    /* 等待负载稳定 */
    if (now < s_factory_state.item_start_time) {
        FACTORY_SEND_STATUS(2,  /* phase=2 ESC动态测试 */
                                       s_factory_state.static_pass_count,
                                       s_factory_state.dynamic_pass_count,
                                       s_factory_state.current_item,
                                       _calc_progress(s_factory_state.phase, s_factory_state.current_item,
                                                       s_factory_state.sample_count,
                                                       s_factory_state.static_pass_count, s_factory_state.dynamic_pass_count));
        return 0;
    }

    float measured = _get_measured_value(s_factory_state.current_item);
    float reference = s_factory_config.dynamic_reference[s_factory_state.current_item];

    /* 检查是否在容差范围内，累计通过/失败次数 */
    if (!_check_tolerance(s_factory_state.current_item, measured, reference, false)) {
        s_factory_state.sample_fail_count++;
    } else {
        s_factory_state.sample_pass_count++;
    }

    s_factory_state.sample_count++;

    /* 发送测试进度状态 (10Hz) */
    FACTORY_SEND_STATUS(2,
                                   s_factory_state.static_pass_count,
                                   s_factory_state.dynamic_pass_count,
                                   s_factory_state.current_item,
                                   _calc_progress(s_factory_state.phase, s_factory_state.current_item,
                                                   s_factory_state.sample_count,
                                                   s_factory_state.static_pass_count, s_factory_state.dynamic_pass_count));

    /* 检查是否完成2秒测试 */
    if (now - s_factory_state.item_start_time >= WOTEST_TEST_ITEM_DURATION_MS) {
        /* 检查错误次数是否在允许范围内 */
        if (s_factory_state.sample_fail_count <= WOTEST_TEST_ALLOW_FAIL_COUNT) {
            /* 当前项通过（错误次数 <= 允许值） */
            s_factory_state.dynamic_pass_count++;
            SYS_LOG_INF("Dynamic phase1 item %d passed (fail_count=%d, allow=%d, samples: %d/%d)",
                        s_factory_state.current_item, s_factory_state.sample_fail_count,
                        WOTEST_TEST_ALLOW_FAIL_COUNT,
                        s_factory_state.sample_pass_count, s_factory_state.sample_count);

            /* 移动到下一项（仅 TOTAL_VOLTAGE=4 和 TOTAL_CURRENT=5） */
            s_factory_state.current_item++;
            if (s_factory_state.current_item >= WOTEST_TEST_ITEM_COUNT) {
                

                /* 开启 FC + 舵机负载（ESC 先关闭） */
                extern int wotest_esc_load_off(void);
                wotest_esc_load_off();
                os_thread_sleep(200);

                /* _open_loads() 耗时约 800ms，稳定时间从命令全部发完开始算 */
                _open_loads();

                /* 额外等待使负载完全稳定，然后设置稳定的 item_start_time */
                os_thread_sleep(300);
                s_factory_state.item_start_time = os_get_sys_time() + WOTEST_TEST_LOAD_STABLE_MS;

                /* 动态阶段1全部完成（2项），进入动态阶段2 */
                s_factory_state.phase = WOTEST_FACTORY_PHASE_DYNAMIC_TEST_2;
                s_factory_state.current_item = 0;  /* 从 FC_VOLTAGE 开始 */
                s_factory_state.item_start_time = os_get_sys_time() + WOTEST_TEST_LOAD_STABLE_MS;
                s_factory_state.sample_count = 0;  /* 清零采样计数 */

                os_thread_sleep(2000);  /* 确保状态发送完成 ,并等待负载启动*/

                /* 发送状态：动态阶段1完成 */
                FACTORY_SEND_STATUS(2,
                                               s_factory_state.static_pass_count,
                                               s_factory_state.dynamic_pass_count,
                                               0,
                                               _calc_progress(WOTEST_FACTORY_PHASE_DYNAMIC_TEST_2, 0, 0, WOTEST_TEST_ITEM_COUNT, 0));

                return WOTEST_RESULT_DYN1_PASS;
            } else {
                /* 开始下一项测试 */
                s_factory_state.item_start_time = now;
                s_factory_state.sample_count = 0;
                s_factory_state.sample_pass_count = 0;
                s_factory_state.sample_fail_count = 0;
                s_factory_state.item_passed = true;
            }
        } else {
            /* 当前项失败，结束测试 */
            uint8_t error_code = _get_dynamic_phase1_error_code(s_factory_state.current_item);

            SYS_LOG_WRN("Dynamic phase1 item %d failed (fail_count=%d, allow=%d), error code: 0x%02X",
                        s_factory_state.current_item, s_factory_state.sample_fail_count,
                        WOTEST_TEST_ALLOW_FAIL_COUNT, error_code);

            /* 关闭所有负载 */
            _close_all_loads();

            /* 发送状态：动态阶段1失败 */
            FACTORY_SEND_STATUS(5,
                                           s_factory_state.static_pass_count,
                                           s_factory_state.dynamic_pass_count,
                                           s_factory_state.current_item,
                                           _calc_progress(WOTEST_FACTORY_PHASE_COMPLETED, 0, 0, WOTEST_TEST_ITEM_COUNT, 0));

            /* 保存错误码 */
            s_pending_result_code = error_code;
            _reset_state();

            return error_code;
        }
    }

    return 0;
}

/**
 * @brief 动态测试阶段2处理（FC+舵机 负载，ESC 保持运行）
 * @return 需要发送的状态码，0表示无需发送
 */
static uint8_t _process_dynamic_test_2(void)
{
    uint32_t now = os_get_sys_time();

    float measured = _get_measured_value(s_factory_state.current_item);
    float reference = s_factory_config.dynamic_reference[s_factory_state.current_item];

    /* 检查是否在容差范围内，累计通过/失败次数 */
    if (!_check_tolerance(s_factory_state.current_item, measured, reference, false)) {
        s_factory_state.sample_fail_count++;
    } else {
        s_factory_state.sample_pass_count++;
    }

    s_factory_state.sample_count++;

    /* 发送测试进度状态 (10Hz) */
    FACTORY_SEND_STATUS(3,
                                   s_factory_state.static_pass_count,
                                   s_factory_state.dynamic_pass_count,
                                   s_factory_state.current_item,
                                   _calc_progress(s_factory_state.phase, s_factory_state.current_item,
                                                   s_factory_state.sample_count,
                                                   s_factory_state.static_pass_count, s_factory_state.dynamic_pass_count));

    /* 检查是否完成2秒测试 */
    if (now - s_factory_state.item_start_time >= WOTEST_TEST_ITEM_DURATION_MS) {
        /* 检查错误次数是否在允许范围内 */
        if (s_factory_state.sample_fail_count <= WOTEST_TEST_ALLOW_FAIL_COUNT) {
            /* 当前项通过（错误次数 <= 允许值） */
            s_factory_state.dynamic_pass_count++;
            SYS_LOG_INF("Dynamic phase2 item %d passed (fail_count=%d, allow=%d, samples: %d/%d)",
                        s_factory_state.current_item, s_factory_state.sample_fail_count,
                        WOTEST_TEST_ALLOW_FAIL_COUNT,
                        s_factory_state.sample_pass_count, s_factory_state.sample_count);

            /* 移动到下一项（FC_VOLTAGE, FC_CURRENT, SERVO_VOLTAGE, SERVO_CURRENT） */
            s_factory_state.current_item++;
            if (s_factory_state.current_item >= 4) {
                /* 全部测试完成！ */
                SYS_LOG_INF("All factory tests passed!");

                /* 关闭所有负载 */
                _close_all_loads();

                /* 发送状态：测试完成 */
                FACTORY_SEND_STATUS(4,
                                               WOTEST_TEST_ITEM_COUNT,
                                               WOTEST_TEST_ITEM_COUNT,
                                               0,
                                               _calc_progress(WOTEST_FACTORY_PHASE_COMPLETED, 0, 0, WOTEST_TEST_ITEM_COUNT, 0));

                /* 保存成功结果码 */
                s_pending_result_code = WOTEST_RESULT_ALL_PASS;
                _reset_state();

                return WOTEST_RESULT_ALL_PASS;
            } else {
                /* 开始下一项测试 */
                s_factory_state.item_start_time = now;
                s_factory_state.sample_count = 0;
                s_factory_state.sample_pass_count = 0;
                s_factory_state.sample_fail_count = 0;
                s_factory_state.item_passed = true;
            }
        } else {
            /* 当前项失败，结束测试 */
            uint8_t error_code = _get_dynamic_phase2_error_code(s_factory_state.current_item);

            SYS_LOG_WRN("Dynamic phase2 item %d failed (fail_count=%d, allow=%d), error code: 0x%02X",
                        s_factory_state.current_item, s_factory_state.sample_fail_count,
                        WOTEST_TEST_ALLOW_FAIL_COUNT, error_code);

            /* 关闭所有负载 */
            _close_all_loads();

            /* 发送状态：动态阶段2失败 */
            FACTORY_SEND_STATUS(5,
                                           s_factory_state.static_pass_count,
                                           s_factory_state.dynamic_pass_count,
                                           s_factory_state.current_item,
                                           _calc_progress(WOTEST_FACTORY_PHASE_COMPLETED, 0, 0, WOTEST_TEST_ITEM_COUNT, 0));

            /* 保存错误码 */
            s_pending_result_code = error_code;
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
        s_factory_config.static_tolerance[i] = g_cfg_app->wotest_reference.static_tolerance[i];
        s_factory_config.dynamic_tolerance[i] = g_cfg_app->wotest_reference.dynamic_tolerance[i];
    }

    /* 从 NVS 加载 ESC 负载电流 */
    float esc_current = g_cfg_app->wotest_reference.esc_load_current;
    if (esc_current <= 0) {
        esc_current = WOTEST_DEFAULT_ESC_LOAD_CURRENT;
    }
    s_factory_config.esc_load_current = esc_current;

    _reset_state();
    s_factory_initialized = true;

    SYS_LOG_INF("Factory test initialized - Static: [%.2f,%.2f,%.2f,%.2f,%.2f,%.2f] Dynamic: [%.2f,%.2f,%.2f,%.2f,%.2f,%.2f]",
                s_factory_config.static_reference[0], s_factory_config.static_reference[1],
                s_factory_config.static_reference[2], s_factory_config.static_reference[3],
                s_factory_config.static_reference[4], s_factory_config.static_reference[5],
                s_factory_config.dynamic_reference[0], s_factory_config.dynamic_reference[1],
                s_factory_config.dynamic_reference[2], s_factory_config.dynamic_reference[3],
                s_factory_config.dynamic_reference[4], s_factory_config.dynamic_reference[5]);

    return 0;
}

void wotest_factory_deinit(void)
{
    if (s_factory_initialized) {
        wotest_factory_stop(true);
        s_factory_initialized = false;
        SYS_LOG_DBG("Factory test module deinitialized");
    }
}

/**
 * @brief 按优先级排序初始化错误码（插入排序，数字越小优先级越高）
 */
static void _sort_init_errors(void)
{
    for (uint8_t i = 1; i < s_init_error_count; i++) {
        uint8_t key = s_init_errors[i];
        int8_t j = i - 1;
        while (j >= 0 && s_init_errors[j] > key) {
            s_init_errors[j + 1] = s_init_errors[j];
            j--;
        }
        s_init_errors[j + 1] = key;
    }
}

int wotest_factory_start(void)
{
    if (!s_factory_initialized) {
        SYS_LOG_WRN("Factory test module not initialized");
        return -1;
    }

    if (s_factory_state.phase != WOTEST_FACTORY_PHASE_IDLE) {
        SYS_LOG_WRN("Factory test already running");
        return -1;
    }

    /* 检查是否有初始化失败，如果有则阻止测试并发送错误码 */
    if (s_init_error_count > 0) {
        /* 按优先级排序 */
        _sort_init_errors();
        /* 设置待发送的初始化失败码 */
        s_pending_result_code = WOTEST_RESULT_INIT_FAIL_MULTI;
        s_init_error_send_index = 0;
        SYS_LOG_WRN("Cannot start factory test: %d device(s) init failed, errors:",
                    s_init_error_count);
        for (uint8_t i = 0; i < s_init_error_count; i++) {
            SYS_LOG_WRN("  Init error[%d]: 0x%02X", i, s_init_errors[i]);
        }
        return -1;
    }

    /* 清除缓存，复位状态 */
    _reset_state();

    /* 记录当前各设备负载状态 */
    extern fz235_device_t* fz235_manager_get_device(uint8_t id);
    fz235_device_t *esc = fz235_manager_get_device(WOTEST_FZ235_ESC_ID);
    fz235_device_t *servo = fz235_manager_get_device(WOTEST_FZ235_SERVO_ID);
    fz235_device_t *fc = fz235_manager_get_device(WOTEST_FZ235_FC_ID);
    s_factory_state.esc_load_was_on = esc && fz235_is_loading(esc);
    s_factory_state.servo_load_was_on = servo && fz235_is_loading(servo);
    s_factory_state.fc_load_was_on = fc && fz235_is_loading(fc);

    /* 确保所有负载关闭（静态测试需要无负载状态） */
    if (s_factory_state.esc_load_was_on || s_factory_state.servo_load_was_on ||
        s_factory_state.fc_load_was_on) {
        _close_all_loads();
        os_thread_sleep(100);
    }

    /* 进入静态测试阶段 */
    s_factory_state.phase = WOTEST_FACTORY_PHASE_STATIC_TEST;
    s_factory_state.item_start_time = os_get_sys_time();
    s_factory_state.item_passed = true;
    s_factory_state.sample_count = 0;

    SYS_LOG_DBG("Factory test started - Static test phase");
    return 0;
}

void wotest_factory_stop(bool close_load)
{
    if (s_factory_state.phase == WOTEST_FACTORY_PHASE_IDLE) {
        return;
    }
    /* 1. 停止错误上报：清除待发送结果码 */
    s_pending_result_code = 0;
    s_init_error_send_index = 0;

    /* 2. 停止状态上报：重置发送节流计数器 */
    s_status_send_tick = 0;

    /* 3. 关闭所有负载 */
    if (close_load) {
        _close_all_loads();
    } else {
        /* 恢复各设备原始负载状态 */
        extern fz235_device_t* fz235_manager_get_device(uint8_t id);
        fz235_device_t *esc = fz235_manager_get_device(WOTEST_FZ235_ESC_ID);
        fz235_device_t *servo = fz235_manager_get_device(WOTEST_FZ235_SERVO_ID);
        fz235_device_t *fc = fz235_manager_get_device(WOTEST_FZ235_FC_ID);
        if (esc && s_factory_state.esc_load_was_on) fz235_load_on(esc);
        if (servo && s_factory_state.servo_load_was_on) fz235_load_on(servo);
        if (fc && s_factory_state.fc_load_was_on) fz235_load_on(fc);
    }

    /* 4. 复位状态 */
    _reset_state();

    SYS_LOG_DBG("Factory test stopped");
}

uint8_t wotest_factory_update(void)
{
    if (!s_factory_initialized) {
        return 0;
    }

    /* 如果有待发送的结果码，优先返回 */
    if (s_pending_result_code != 0) {
        /* 多错误码发送模式：逐个发送排序后的错误码 */
        if (s_pending_result_code == WOTEST_RESULT_INIT_FAIL_MULTI) {
            if (s_init_error_send_index < s_init_error_count) {
                uint8_t code = s_init_errors[s_init_error_send_index++];
                return code;
            } else {
                /* 所有错误码已发送完毕，清除状态 */
                s_pending_result_code = 0;
                s_init_error_send_index = 0;
                return 0;
            }
        }
        /* 单错误码直接返回并清除 */
        uint8_t code = s_pending_result_code;
        s_pending_result_code = 0;
        return code;
    }

    /* 空闲状态无需处理 */
    if (s_factory_state.phase == WOTEST_FACTORY_PHASE_IDLE) {
        return 0;
    }

    switch (s_factory_state.phase) {
        case WOTEST_FACTORY_PHASE_STATIC_TEST:
            return _process_static_test();

        case WOTEST_FACTORY_PHASE_DYNAMIC_TEST_1:
            return _process_dynamic_test_1();

        case WOTEST_FACTORY_PHASE_DYNAMIC_TEST_2:
            return _process_dynamic_test_2();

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

int wotest_factory_set_static_tolerance(const float values[6])
{
    if (!values) {
        return -1;
    }
    for (int i = 0; i < 6; i++) {
        s_factory_config.static_tolerance[i] = values[i];
    }
    /* 保存到 NVS */
    extern int app_cfg_set_wotest_static_tolerance(const float[6]);
    app_cfg_set_wotest_static_tolerance(values);
    return 0;
}

int wotest_factory_set_dynamic_tolerance(const float values[6])
{
    if (!values) {
        return -1;
    }
    for (int i = 0; i < 6; i++) {
        s_factory_config.dynamic_tolerance[i] = values[i];
    }
    /* 保存到 NVS */
    extern int app_cfg_set_wotest_dynamic_tolerance(const float[6]);
    app_cfg_set_wotest_dynamic_tolerance(values);
    return 0;
}

bool wotest_factory_is_running(void)
{
    return (s_factory_state.phase == WOTEST_FACTORY_PHASE_STATIC_TEST ||
            s_factory_state.phase == WOTEST_FACTORY_PHASE_DYNAMIC_TEST_1 ||
            s_factory_state.phase == WOTEST_FACTORY_PHASE_DYNAMIC_TEST_2);
}

const char* wotest_factory_phase_to_string(wotest_factory_phase_t phase)
{
    switch (phase) {
        case WOTEST_FACTORY_PHASE_IDLE:           return "IDLE";
        case WOTEST_FACTORY_PHASE_STATIC_TEST:     return "STATIC_TEST";
        case WOTEST_FACTORY_PHASE_DYNAMIC_TEST_1:  return "DYNAMIC_TEST_1(ESC)";
        case WOTEST_FACTORY_PHASE_DYNAMIC_TEST_2:  return "DYNAMIC_TEST_2(FC/SER)";
        case WOTEST_FACTORY_PHASE_COMPLETED:       return "COMPLETED";
        case WOTEST_FACTORY_PHASE_ERROR:           return "ERROR";
        default:                                    return "UNKNOWN";
    }
}

const char* wotest_factory_result_to_string(uint8_t result)
{
    switch (result) {
        case WOTEST_RESULT_IDLE:                      return "IDLE";
        case WOTEST_RESULT_STATIC_PASS:                return "STATIC_PASS";
        case WOTEST_RESULT_DYN1_PASS:                 return "DYN1_PASS";
        case WOTEST_RESULT_DYN2_PASS:                 return "DYN2_PASS";
        case WOTEST_RESULT_ALL_PASS:                  return "ALL_PASS";
        case WOTEST_RESULT_STATIC_FAIL_FC_VOLTAGE:    return "STATIC_FAIL_FC_VOLTAGE";
        case WOTEST_RESULT_STATIC_FAIL_FC_CURRENT:    return "STATIC_FAIL_FC_CURRENT";
        case WOTEST_RESULT_STATIC_FAIL_SERVO_VOLTAGE: return "STATIC_FAIL_SERVO_VOLTAGE";
        case WOTEST_RESULT_STATIC_FAIL_SERVO_CURRENT: return "STATIC_FAIL_SERVO_CURRENT";
        case WOTEST_RESULT_STATIC_FAIL_TOTAL_VOLTAGE: return "STATIC_FAIL_TOTAL_VOLTAGE";
        case WOTEST_RESULT_STATIC_FAIL_TOTAL_CURRENT: return "STATIC_FAIL_TOTAL_CURRENT";
        case WOTEST_RESULT_DYN1_FAIL_TOTAL_VOLTAGE:   return "DYN1_FAIL_TOTAL_VOLTAGE";
        case WOTEST_RESULT_DYN1_FAIL_TOTAL_CURRENT:   return "DYN1_FAIL_TOTAL_CURRENT";
        case WOTEST_RESULT_DYN2_FAIL_FC_VOLTAGE:      return "DYN2_FAIL_FC_VOLTAGE";
        case WOTEST_RESULT_DYN2_FAIL_FC_CURRENT:      return "DYN2_FAIL_FC_CURRENT";
        case WOTEST_RESULT_DYN2_FAIL_SERVO_VOLTAGE:   return "DYN2_FAIL_SERVO_VOLTAGE";
        case WOTEST_RESULT_DYN2_FAIL_SERVO_CURRENT:   return "DYN2_FAIL_SERVO_CURRENT";
        case WOTEST_RESULT_INIT_FAIL_MULTI:           return "INIT_FAIL_MULTI";
        case WOTEST_RESULT_INIT_FAIL_CH9434:          return "INIT_FAIL_CH9434";
        case WOTEST_RESULT_INIT_FAIL_FZ235_SERVO:     return "INIT_FAIL_FZ235_SERVO";
        case WOTEST_RESULT_INIT_FAIL_FZ235_FC:        return "INIT_FAIL_FZ235_FC";
        case WOTEST_RESULT_INIT_FAIL_FZ235_ESC:      return "INIT_FAIL_FZ235_ESC";
        case WOTEST_RESULT_INIT_FAIL_ADS1115:         return "INIT_FAIL_ADS1115";
        default:                                      return "UNKNOWN";
    }
}

int wotest_factory_set_esc_load_current(float current)
{
    if (current <= 0 || current > 20.0f) {
        return -1;
    }
    s_factory_config.esc_load_current = current;
    /* 同时保存到 NVS */
    extern int app_cfg_set_wotest_esc_load_current(float);
    app_cfg_set_wotest_esc_load_current(current);
    return 0;
}

float wotest_factory_get_esc_load_current(void)
{
    return s_factory_config.esc_load_current;
}

uint8_t wotest_factory_get_init_error_count(void)
{
    return s_init_error_count;
}

bool wotest_factory_has_init_errors(void)
{
    return s_init_error_count > 0;
}

uint8_t wotest_factory_get_init_errors(uint8_t *errors, uint8_t max_len)
{
    if (!errors || max_len == 0) {
        return 0;
    }
    uint8_t count = s_init_error_count < max_len ? s_init_error_count : max_len;
    for (uint8_t i = 0; i < count; i++) {
        errors[i] = s_init_errors[i];
    }
    return count;
}

void wotest_factory_clear_init_errors(void)
{
    memset(s_init_errors, 0, sizeof(s_init_errors));
    s_init_error_count = 0;
    s_init_error_send_index = 0;
    s_pending_result_code = 0;
}
