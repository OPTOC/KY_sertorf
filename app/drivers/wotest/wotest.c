/**
 * @file wotest.c
 * @brief WOTEST 工厂测试模块实现
 * @version 1.0
 * @date 2026-04-01
 */

#define SYS_LOG_DOMAIN "wotest"

#include "wotest.h"
#include "wotest_factory.h"
#include "drivers/extern_device/fz235/fz235.h"
#include "drivers/extern_device/ch9434/ch9434.h"
#include "drivers/data_port/ch9434/ch9434_port.h"
#include "drivers/extern_device/ads/ads1115.h"
#include "drivers/led_strip/led_strip.h"
#include "hal/spi_types.h"
#include "utils/filter/filter.h"
#include "uart_screen/uart_screen.h"
#include "volt_curr_converter.h"
#include "config/app_config.h"
#include "os/os.h"
#include "os/os_thread.h"
#include "sys_log.h"
#include <math.h>
#include <string.h>

/* ============================================================================
 * 私有变量
 * ============================================================================ */

/* 设备指针 */
#if WOTEST_ENABLE_FZ235_SERVO
static fz235_device_t *s_fz235_servo = NULL;
#endif
#if WOTEST_ENABLE_FZ235_FC
static fz235_device_t *s_fz235_fc = NULL;
#endif
#if WOTEST_ENABLE_FZ235_ESC
static fz235_device_t *s_fz235_esc = NULL;
#endif
static ads1115_device_t *s_ads1115 = NULL;

static float curr_offset_comp = 0.15;
/* 全局状态 */
static wotest_state_t s_wotest_state = {
    .all_passed = false,
    .load_enabled = false,
    .is_initialized = false,
};

/* 校准系数 */
static wotest_calib_t s_calib = {
    .voltage_divider_ratio = WOTEST_VOLTAGE_DIVIDER_RATIO,
    .current_sense_gain = WOTEST_CURRENT_SENSE_GAIN,
};

/* 滤波器实例 */
static lpf_2nd_t s_voltage_filter;
static lpf_2nd_t s_current_filter;

/* ADS1115 轮询线程 */
static os_thread_t s_ads_thread;
static bool g_ads_poll_running = false;

/* 串口屏发送线程 */
static os_thread_t s_screen_thread;
static bool g_screen_poll_running = false;
static bool uart_screen_send_flag = 0; // 是否发送上传请求
static bool uart_screen_send_static_dynamic_flag = 0;
/* 按键触发工厂测试模式标志（由 0x36 命令设置） */
static bool g_key_trigger_factory_mode = true;
/* 上一次工厂测试阶段（用于检测状态变化） */
static wotest_factory_phase_t s_last_factory_phase = WOTEST_FACTORY_PHASE_IDLE;

/* 初始化线程 */
static os_thread_t s_init_thread;
/* 初始化运行标志 */
static bool g_init_running = false;
/* 初始化完成标志（仅当初始化成功才置true，用于开启工厂测试模式） */
static bool g_init_completed = false;
/* ============================================================================
 * 私有函数
 * ============================================================================ */

/**
 * @brief 初始化默认参考值和容差
 */
static void _init_default_references(void)
{
    /* 检查 NVS 中是否有有效的参考值 */
    bool has_valid_reference = false;
    for (int i = 0; i < 6; i++) {
        if (g_cfg_app->wotest_reference.reference[i] > 0.1f) {
            has_valid_reference = true;
            break;
        }
    }

    /* 从 NVS 读取参考值，或使用默认值 */
    if (has_valid_reference) {
        s_wotest_state.items[WOTEST_ITEM_FC_VOLTAGE].reference = g_cfg_app->wotest_reference.reference[0];
        s_wotest_state.items[WOTEST_ITEM_FC_CURRENT].reference = g_cfg_app->wotest_reference.reference[1];
        s_wotest_state.items[WOTEST_ITEM_SERVO_VOLTAGE].reference = g_cfg_app->wotest_reference.reference[2];
        s_wotest_state.items[WOTEST_ITEM_SERVO_CURRENT].reference = g_cfg_app->wotest_reference.reference[3];
        s_wotest_state.items[WOTEST_ITEM_TOTAL_VOLTAGE].reference = g_cfg_app->wotest_reference.reference[4];
        s_wotest_state.items[WOTEST_ITEM_TOTAL_CURRENT].reference = g_cfg_app->wotest_reference.reference[5];
        SYS_LOG_INF("References loaded from NVS");
    } else {
        /* 使用默认参考值 */
        s_wotest_state.items[WOTEST_ITEM_FC_VOLTAGE].reference = WOTEST_DEFAULT_FC_VOLTAGE_REF;
        s_wotest_state.items[WOTEST_ITEM_FC_CURRENT].reference = WOTEST_DEFAULT_FC_CURRENT_REF;
        s_wotest_state.items[WOTEST_ITEM_SERVO_VOLTAGE].reference = WOTEST_DEFAULT_SERVO_VOLTAGE_REF;
        s_wotest_state.items[WOTEST_ITEM_SERVO_CURRENT].reference = WOTEST_DEFAULT_SERVO_CURRENT_REF;
        s_wotest_state.items[WOTEST_ITEM_TOTAL_VOLTAGE].reference = WOTEST_DEFAULT_TOTAL_VOLTAGE_REF;
        s_wotest_state.items[WOTEST_ITEM_TOTAL_CURRENT].reference = WOTEST_DEFAULT_TOTAL_CURRENT_REF;
        SYS_LOG_INF("Using default references");
    }

    /* 初始化实测值为0 */
    for (int i = 0; i < WOTEST_ITEM_COUNT; i++) {
        s_wotest_state.items[i].measured = 0.0f;
        s_wotest_state.items[i].passed = false;
    }
}

/**
 * @brief ADS1115 原始值转换为实际电压（考虑分压）
 * @param raw ADC原始值
 * @return 实际电压值 (V)
 */
static float _ads1115_convert_to_voltage(int16_t raw)
{
    float adc_voltage = ads1115_raw_to_voltage(raw, ADS1115_PGA_4_096V);
    return adc_voltage * s_calib.voltage_divider_ratio;
}

/**
 * @brief ADS1115 原始值转换为实际电流（考虑分流器/电流传感器）
 * @param raw ADC原始值
 * @return 实际电流值 (A)
 */
static float _ads1115_convert_to_current(int16_t raw)
{
    float adc_voltage = ads1115_raw_to_voltage(raw, ADS1115_PGA_0_512V);
    return adc_voltage * s_calib.current_sense_gain;
}

/**
 * @brief 更新测试状态
 * @note 根据 uart_screen_send_static_dynamic_flag 选择静态或动态参考值
 */
static void _update_test_status(void)
{
    bool all_passed = true;

    /* uart_screen_send_static_dynamic_flag: 1=静态, 0=动态 */
    bool use_dynamic = !uart_screen_send_static_dynamic_flag;

    for (int i = 0; i < WOTEST_ITEM_COUNT; i++) {
        wotest_item_state_t *item = &s_wotest_state.items[i];

        /* 根据模式选择参考值 */
        float reference;
        if (use_dynamic) {
            /* 动态模式：使用动态参考值 */
            reference = g_cfg_app->wotest_reference.dynamic_reference[i];
        } else {
            /* 静态模式：使用静态参考值 */
            reference = g_cfg_app->wotest_reference.reference[i];
        }

        /* 计算容差（使用 NVS 中存储的每项独立容差值） */
        float tolerance;
        if (use_dynamic) {
            tolerance = g_cfg_app->wotest_reference.dynamic_tolerance[i];
        } else {
            tolerance = g_cfg_app->wotest_reference.static_tolerance[i];
        }
        item->tolerance = tolerance;

        /* 判定是否通过 */
        float diff = fabsf(item->measured - reference);
        item->passed = (diff <= tolerance);

        if (!item->passed) {
            all_passed = false;
        }

        /* 调试日志 */
        SYS_LOG_DBG("Item %d [%s]: ref=%.2f, meas=%.2f, tol=%.2f, diff=%.2f, %s",
                    i, use_dynamic ? "DYN" : "STAT",
                    reference, item->measured, tolerance, diff,
                    item->passed ? "PASS" : "FAIL");
    }

    s_wotest_state.all_passed = all_passed;
}

/**
 * @brief 发送数据到屏幕
 */
static void _send_status_static(void)
{
    uint8_t status[6] = {
        s_wotest_state.items[WOTEST_ITEM_FC_VOLTAGE].passed ? 1 : 0,
        s_wotest_state.items[WOTEST_ITEM_FC_CURRENT].passed ? 1 : 0,
        s_wotest_state.items[WOTEST_ITEM_SERVO_VOLTAGE].passed ? 1 : 0,
        s_wotest_state.items[WOTEST_ITEM_SERVO_CURRENT].passed ? 1 : 0,
        s_wotest_state.items[WOTEST_ITEM_TOTAL_VOLTAGE].passed ? 1 : 0,
        s_wotest_state.items[WOTEST_ITEM_TOTAL_CURRENT].passed ? 1 : 0,
    };
    uart_screen_send_status(status);
    uart_screen_send_total_status(s_wotest_state.all_passed);
}
static void _send_status_dynamic(void)
{
    uint8_t status[6] = {
        s_wotest_state.items[WOTEST_ITEM_FC_VOLTAGE].passed ? 1 : 0,
        s_wotest_state.items[WOTEST_ITEM_FC_CURRENT].passed ? 1 : 0,
        s_wotest_state.items[WOTEST_ITEM_SERVO_VOLTAGE].passed ? 1 : 0,
        s_wotest_state.items[WOTEST_ITEM_SERVO_CURRENT].passed ? 1 : 0,
        s_wotest_state.items[WOTEST_ITEM_TOTAL_VOLTAGE].passed ? 1 : 0,
        s_wotest_state.items[WOTEST_ITEM_TOTAL_CURRENT].passed ? 1 : 0,
    };
    uart_screen_send_status(status);
    uart_screen_send_total_status(s_wotest_state.all_passed);
}
static void _send_to_screen(void)
{
    uart_screen_data_t data = {
        .fc_voltage = s_wotest_state.items[WOTEST_ITEM_FC_VOLTAGE].measured,
        .fc_current = s_wotest_state.items[WOTEST_ITEM_FC_CURRENT].measured,
        .servo_voltage = s_wotest_state.items[WOTEST_ITEM_SERVO_VOLTAGE].measured,
        .servo_current = s_wotest_state.items[WOTEST_ITEM_SERVO_CURRENT].measured,
        .total_voltage = s_wotest_state.items[WOTEST_ITEM_TOTAL_VOLTAGE].measured,
        .total_current = s_wotest_state.items[WOTEST_ITEM_TOTAL_CURRENT].measured,
    };

    uart_screen_send_data(&data);
    if(uart_screen_send_static_dynamic_flag){
        _send_status_static();
    } else {
        _send_status_dynamic();
    }
    
}

/**
 * @brief 发送静态参考值到屏幕
 */
void wotest_send_static_reference(void)
{
    uart_screen_reference_t reference;

    /* 从 NVS 获取静态参考值 (×100) */
    reference.fc_voltage = (int16_t)(g_cfg_app->wotest_reference.reference[0] * 100.0f);
    reference.fc_current = (int16_t)(g_cfg_app->wotest_reference.reference[1] * 100.0f);
    reference.servo_voltage = (int16_t)(g_cfg_app->wotest_reference.reference[2] * 100.0f);
    reference.servo_current = (int16_t)(g_cfg_app->wotest_reference.reference[3] * 100.0f);
    reference.total_voltage = (int16_t)(g_cfg_app->wotest_reference.reference[4] * 100.0f);
    reference.total_current = (int16_t)(g_cfg_app->wotest_reference.reference[5] * 100.0f);

    uart_screen_send_reference(&reference);
}

/**
 * @brief 发送动态参考值到屏幕
 */
void wotest_send_dynamic_reference(void)
{
    uart_screen_reference_t reference;

    /* 从 NVS 获取动态参考值 (×100) */
    reference.fc_voltage = (int16_t)(g_cfg_app->wotest_reference.dynamic_reference[0] * 100.0f);
    reference.fc_current = (int16_t)(g_cfg_app->wotest_reference.dynamic_reference[1] * 100.0f);
    reference.servo_voltage = (int16_t)(g_cfg_app->wotest_reference.dynamic_reference[2] * 100.0f);
    reference.servo_current = (int16_t)(g_cfg_app->wotest_reference.dynamic_reference[3] * 100.0f);
    reference.total_voltage = (int16_t)(g_cfg_app->wotest_reference.dynamic_reference[4] * 100.0f);
    reference.total_current = (int16_t)(g_cfg_app->wotest_reference.dynamic_reference[5] * 100.0f);

    uart_screen_send_dynamic_reference(&reference);
}

/**
 * @brief 串口屏幕发送线程（定期更新屏幕显示）
 * @param arg 用户数据
 */
static void _screen_poll_thread(void *arg)
{
    uint32_t last_update = 0;
    const uint32_t update_interval_ms = 100;  /* 100ms 更新频率 */

    SYS_LOG_DBG("Screen poll thread started");

    while (g_screen_poll_running) {
        uint32_t now = os_get_sys_time();

        if (now - last_update >= update_interval_ms) {
            // 协议接收
            uart_screen_rx();
            // 调试测试
            _update_test_status();
            if(uart_screen_send_flag)
                _send_to_screen();

            // 工厂测试流程更新
            uint8_t result_code = wotest_factory_update();
            if (result_code != 0) {
                // 发送测试结果到串口屏幕
                uart_screen_send_test_result(result_code);
            }

            /* 检测工厂测试状态变化：运行时 → 结束 */
            if (s_last_factory_phase != WOTEST_FACTORY_PHASE_IDLE) {
                const wotest_factory_state_t *factory_state = wotest_factory_get_state();
                if (factory_state->phase == WOTEST_FACTORY_PHASE_IDLE) {
                    /* 工厂测试已结束，保持按键触发模式开启状态 */
                    SYS_LOG_INF("Factory test ended, key trigger mode remains enabled");
                }
            }
            s_last_factory_phase = wotest_factory_get_state()->phase;

            last_update = now;
        }

        /* 短暂休眠避免CPU空转 */
        os_thread_sleep(10);
    }

    SYS_LOG_DBG("Screen poll thread stopped");
}

#if WOTEST_ENABLE_FZ235_SERVO
/**
 * @brief 舵机 FZ235 数据回调
 * @param device 设备实例指针
 * @param user_data 用户数据
 */
static void _fz235_servo_callback(fz235_device_t *device, void *user_data)
{
    const fz235_realtime_data_t *data = fz235_get_realtime_data(device);
    if (data && data->is_valid) {
        s_wotest_state.items[WOTEST_ITEM_SERVO_VOLTAGE].measured = data->voltage;
        s_wotest_state.items[WOTEST_ITEM_SERVO_CURRENT].measured = data->current;
        /* 数据由屏幕线程定期发送 */
    }
}
#endif

#if WOTEST_ENABLE_FZ235_FC
/**
 * @brief 飞控 FZ235 数据回调
 * @param device 设备实例指针
 * @param user_data 用户数据
 */
static void _fz235_fc_callback(fz235_device_t *device, void *user_data)
{
    const fz235_realtime_data_t *data = fz235_get_realtime_data(device);
    if (data && data->is_valid) {
        s_wotest_state.items[WOTEST_ITEM_FC_VOLTAGE].measured = data->voltage;
        s_wotest_state.items[WOTEST_ITEM_FC_CURRENT].measured = data->current;
    }
    (void)user_data;
}
#endif

#if WOTEST_ENABLE_FZ235_ESC
/**
 * @brief ESC FZ235 数据回调（ESC 用于负载控制，数据用于监控）
 * @param device 设备实例指针
 * @param user_data 用户数据
 */
static void _fz235_esc_callback(fz235_device_t *device, void *user_data)
{
    const fz235_realtime_data_t *data = fz235_get_realtime_data(device);
    if (data && data->is_valid) {
        /* ESC 电压/电流由 FZ235 上报，可用于监控 ESC 负载状态 */
        /* 总电压/总电流仍由 ADS1115 测量，此处不覆盖 */
        SYS_LOG_DBG("ESC: %.2fV, %.2fA", data->voltage, data->current);
    }
    (void)device;
    (void)user_data;
}
#endif

/**
 * @brief 串口屏幕命令回调
 * @param cmd 命令字节
 * @param data 数据缓冲区
 * @param len 数据长度
 */
static void _screen_cmd_callback(uint8_t cmd, const uint8_t *data, uint8_t len)
{
    switch (cmd) {
        case UART_SCREEN_CMD_SET_LOAD: {
            /* 设置负载电流: uint16_t[2] (大端) */
            if (len == 4) {
                uint16_t servo_cur = (data[0] << 8) | data[1];
                uint16_t fc_cur = (data[2] << 8) | data[3];
                wotest_set_servo_load_current((float)servo_cur / 100.0f);
                wotest_set_fc_load_current((float)fc_cur / 100.0f);
            }
            break;
        }

        case UART_SCREEN_CMD_LOAD_CTRL: {
            /* 负载开关控制: uint8_t */
            if (len == 1) {
                if (data[0] == 00) {
                    wotest_load_start();
                    uart_screen_send_flag = 1;
                    uart_screen_send_static_dynamic_flag = 1;
                    SYS_LOG_DBG("0x00");
                } else if(data[0] == 01) {
                    wotest_load_stop();
                    uart_screen_send_flag = 0;
                    uart_screen_send_static_dynamic_flag = 1;
                    SYS_LOG_DBG("0x01");
                } else if(data[0] == 02){
                    wotest_load_start();
                    wotest_load_on();
                    uart_screen_send_flag = 1;
                    uart_screen_send_static_dynamic_flag = 0;
                    SYS_LOG_DBG("0x02");
                } else if(data[0] == 03){
                    wotest_load_stop();
                    wotest_load_off();
                    uart_screen_send_flag = 0;
                    uart_screen_send_static_dynamic_flag = 0;
                    SYS_LOG_DBG("0x03");
                } else if(data[0] == 04){
                    /* 开启 ESC 负载 */
                    wotest_load_esc_start();
                    wotest_esc_load_on();
                    uart_screen_send_flag = 1;
                    uart_screen_send_static_dynamic_flag = 0;
                    SYS_LOG_DBG("0x04: ESC load on");
                } else if(data[0] == 05){
                    /* 关闭 ESC 负载 */
                    wotest_esc_load_off();
                    wotest_load_esc_stop();
                    uart_screen_send_flag = 0;
                    uart_screen_send_static_dynamic_flag = 0;
                    SYS_LOG_DBG("0x05: ESC load off");
                } 
            }
            break;
        }

        case UART_SCREEN_CMD_REQ_DATA: {
            /* 请求测量数据 */
            _send_to_screen();
            break;
        }

        case UART_SCREEN_CMD_FACTORY_START: {
            /* 启动工厂测试
             * 顺序：先启动 FZ235 设备，等待数据稳定，再启动工厂测试
             * 这样 _process_static_test 开始时，数据已经有效
             * 仅当初始化完全成功时才启动 */
            if (!wotest_init_completed()) {
                SYS_LOG_WRN("Cannot start factory test: init not completed");
                break;
            }
            wotest_load_start();
            os_thread_sleep(500);  /* 等待 FZ235 设备完成启动和数据稳定 */
            int ret = wotest_factory_start();
            if (ret != 0) {
                /* 工厂测试启动失败（可能存在初始化错误）
                 * 错误码会在 wotest_factory_update() 中通过 poll 线程发送 */
                SYS_LOG_WRN("Factory test start blocked: init errors=%d",
                            wotest_factory_get_init_error_count());
            }
            break;
        }

        case UART_SCREEN_CMD_SET_DYNAMIC_REF: {
            /* 设置动态参考值: uint16_t[6] (大端) */
            if (len == 12) {
                float reference[6];
                for (int i = 0; i < 6; i++) {
                    uint16_t value = (data[i*2]) | (data[i*2+1] << 8);
                    reference[i] = (float)value / 100.0f;
                }
                /* 保存动态参考值到 NVS */
                app_cfg_set_wotest_dynamic_reference(reference);
                /* 更新工厂测试配置 */
                wotest_factory_set_dynamic_references(reference);
                /* 设置默认负载电流值 */
                wotest_set_servo_load_current(reference[WOTEST_ITEM_SERVO_CURRENT]);
                wotest_set_fc_load_current(reference[WOTEST_ITEM_FC_CURRENT]);
            }
            break;
        }

        case UART_SCREEN_CMD_GET_TEST_STATUS: {
            /* 获取测试状态 */
            /* TODO: 实现测试状态上报 */
            break;
        }

        case UART_SCREEN_CMD_SET_STATIC_REF: {
            /* 设置静态参考值: uint16_t[6] (大端) */
            if (len == 12) {
                float reference[6];
                for (int i = 0; i < 6; i++) {
                    uint16_t value = (data[i*2]) | (data[i*2+1] << 8);
                    reference[i] = (float)value / 100.0f;
                    s_wotest_state.items[i].reference = reference[i];
                }
                /* 保存静态参考值到 NVS */
                app_cfg_set_wotest_reference(reference);
                /* 更新工厂测试配置 */
                wotest_factory_set_static_references(reference);
                // 静态测试不需要设置
                _update_test_status();
            }
            break;
        }

        case UART_SCREEN_CMD_REQ_STATIC_REF: {
            /* 获取静态参考值 */
            wotest_send_static_reference();
            break;
        }

        case UART_SCREEN_CMD_REQ_DYNAMIC_REF: {
            /* 获取动态参考值 */
            wotest_send_dynamic_reference();
            break;
        }

        case UART_SCREEN_CMD_SET_STATIC_TOL: {
            /* 设置静态容差值: uint16_t[6] (大端, ×100) */
            if (len == 12) {
                float tolerance[6];
                for (int i = 0; i < 6; i++) {
                    uint16_t value = (data[i*2]) | (data[i*2+1] << 8);
                    tolerance[i] = (float)value / 100.0f;
                }
                extern int wotest_factory_set_static_tolerance(const float[6]);
                wotest_factory_set_static_tolerance(tolerance);
            }
            break;
            SYS_LOG_WRN("Set static tolerance from screen");
        }

        case UART_SCREEN_CMD_SET_DYNAMIC_TOL: {
            /* 设置动态容差值: uint16_t[6] (大端, ×100) */
            if (len == 12) {
                float tolerance[6];
                for (int i = 0; i < 6; i++) {
                    uint16_t value = (data[i*2]) | (data[i*2+1] << 8);
                    tolerance[i] = (float)value / 100.0f;
                }
                extern int wotest_factory_set_dynamic_tolerance(const float[6]);
                wotest_factory_set_dynamic_tolerance(tolerance);
            }
            break;
        }

        case UART_SCREEN_CMD_REQ_STATIC_TOL: {
            /* 获取静态容差值 */
            {
                int16_t tol[6];
                for (int i = 0; i < 6; i++) {
                    tol[i] = (int16_t)(g_cfg_app->wotest_reference.static_tolerance[i] * 100.0f);
                }
                extern int uart_screen_send_static_tolerance(const int16_t[6]);
                uart_screen_send_static_tolerance(tol);
            }
            break;
        }

        case UART_SCREEN_CMD_REQ_DYNAMIC_TOL: {
            /* 获取动态容差值 */
            {
                int16_t tol[6];
                for (int i = 0; i < 6; i++) {
                    tol[i] = (int16_t)(g_cfg_app->wotest_reference.dynamic_tolerance[i] * 100.0f);
                }
                extern int uart_screen_send_dynamic_tolerance(const int16_t[6]);
                uart_screen_send_dynamic_tolerance(tol);
            }
            break;
            SYS_LOG_WRN("Send dynamic tolerance to screen");
        }

        case UART_SCREEN_CMD_FACTORY_START_KEY: {
            /* 按键触发工厂测试模式标志
             * 设置后，等待物理按键按下才真正启动工厂测试
             * 物理按键按下触发逻辑在 key_event_callback 中处理 */
            g_key_trigger_factory_mode = true;
            extern void key_set_factory_trigger_mode(bool);
            key_set_factory_trigger_mode(true);
            break;
        }

        default:
            SYS_LOG_WRN("Unknown screen command: 0x%02X", cmd);
            break;
    }
}

/**
 * @brief ADS1115 数据轮询线程（50Hz）
 * @param arg 用户数据
 */
static void _ads1115_poll_thread(void *arg)
{
    int16_t raw_voltage = 0;   /* A0 通道 raw 值 */
    int16_t raw_current = 0;  /* A1 通道 raw 值 */
    float voltage = 0.0f, current = 0.0f;
    uint32_t last_update = 0;
    const uint32_t update_interval_ms = 20;  /* 20ms 周期（50Hz） */

    SYS_LOG_DBG("ADS1115 poll thread started (50Hz)");
    static uint32_t time_test = 0;

    /* ADS1115 ±4.096V 量程对应的 raw 值范围（±FS 对应 ±32767） */
    const int16_t ADC_RAW_MAX = 32767;
    const int16_t ADC_RAW_MIN = -32768;
    ads1115_set_pga(s_ads1115, ADS1115_PGA_4_096V);

    while (g_ads_poll_running) {
        uint32_t now = os_get_sys_time();

        if (now - last_update >= update_interval_ms) {
            /* 读取 A0 通道（总电压） - 使用 ±4.096V 量程 */
            ads1115_set_pga(s_ads1115, ADS1115_PGA_4_096V);
            ads1115_set_mux(s_ads1115, ADS1115_MUX_0_GND);
            os_thread_sleep(10);  /* 等待 ADC 通道切换稳定 */
            if (ads1115_read_raw(s_ads1115, &raw_voltage) == ADS1115_OK) {
                /* 过滤明显异常的 raw 值（如 I2C 通信失败导致的上一次残留值） */
                if (raw_voltage >= ADC_RAW_MIN && raw_voltage <= ADC_RAW_MAX) {
                    voltage = _ads1115_convert_to_voltage(raw_voltage);
                    s_wotest_state.items[WOTEST_ITEM_TOTAL_VOLTAGE].measured =
                        lpf_2nd_update(&s_voltage_filter, voltage);
                } else {
                    SYS_LOG_WRN("A0 raw value out of range: %d", raw_voltage);
                }
            }

            /* 读取 A1 通道（总电流） - 使用 ±0.512V 量程 */
            ads1115_set_pga(s_ads1115, ADS1115_PGA_4_096V);
            ads1115_set_mux(s_ads1115, ADS1115_MUX_1_GND);
            os_thread_sleep(10);  /* 等待 ADC 通道切换稳定 */
            if (ads1115_read_raw(s_ads1115, &raw_current) == ADS1115_OK) {
                /* 过滤明显异常的 raw 值 */
                if (raw_current >= ADC_RAW_MIN && raw_current <= ADC_RAW_MAX) {
                    current = _ads1115_convert_to_current(raw_current) + CURRENT_COMPENSATION;
                    s_wotest_state.items[WOTEST_ITEM_TOTAL_CURRENT].measured =
                        lpf_2nd_update(&s_current_filter, current);
                } else {
                    SYS_LOG_WRN("A1 raw value out of range: %d", raw_current);
                }
            }

            last_update = now;

            /* 调试日志：每5秒打印一次 */
            if(now - time_test > 1000){
                SYS_LOG_INF("VAT %.3f V, CUR %.3f A (A0_raw=%d, A1_raw=%d)",
                            voltage, current, raw_voltage, raw_current);
                time_test = now;
            }
        }

        /* 短暂休眠避免CPU空转 */
        os_thread_sleep(5);
    }

    SYS_LOG_DBG("ADS1115 poll thread stopped");
}

/* ============================================================================
 * 公共接口实现
 * ============================================================================ */

/**
 * @brief 初始化线程（15秒周期，报告进度和错误）
 * @param arg 用户数据
 *
 * 初始化流程（15个步骤，每步约1秒，对应进度 0~100）：
 *  0: RGB LED 开启
 *  1: 按键初始化
 *  2: CH9434 初始化
 *  3: FZ235 Servo 注册
 *  4: FZ235 FC 注册
 *  5: FZ235 ESC 注册
 *  6: ADS1115 注册
 *  7: 滤波器初始化
 *  8: 默认参考值初始化
 *  9: ADS1115 轮询线程启动
 * 10: 串口屏幕命令回调注册
 * 11: 工厂测试模块初始化
 * 12: 屏幕轮询线程启动
 * 13: 初始化完成
 *
 * 错误发生时：
 * - 调用 INIT_ERR 宏，直接跳转到错误处理发送错误码
 * - 立即发送错误码到屏幕
 * - 清理已成功初始化的资源
 */
static void _init_thread(void *arg)
{
    (void)arg;
    uint8_t error_code = 0;
    uint32_t init_start_time = 0;
    uint8_t current_step = 0;

    SYS_LOG_INF("Init thread started");
    init_start_time = os_get_sys_time();

    /* 进度：每步完成后更新，进度 = (current_step * 100) / 14 */
    #define UPDATE_PROGRESS(step) \
        do { uint8_t p = (step * 100) / 14; uart_screen_send_test_status(0, p, 0, 0, 0); } while(0)
    #define INIT_ERR(code) \
        do { error_code = (code); goto _init_error; } while(0)

    /* step 0: RGB LED */
    rgb_led_word_start();
    rf_rgb_color_change(0, RGB_COLOR_GREEN);
    UPDATE_PROGRESS(1);

    /* step 1: 按键初始化 */
    sertrf_key_init();
    UPDATE_PROGRESS(2);

    os_thread_sleep(500); // 因为ch9434初始化需要时间，延时500ms再继续初始化
    /* step 2: CH9434 初始化 */
#if WOTEST_ENABLE_FZ235_SERVO || WOTEST_ENABLE_FZ235_FC || WOTEST_ENABLE_FZ235_ESC
    ch9434_manager_init();
    ch9434_spi_config_t ch9434_config = {
        .spi_host = SPI2_HOST,
        .sck_gpio = 17,
        .mosi_gpio = 16,
        .miso_gpio = 15,
        .cs_gpio = 18,
        .spi_freq = CH9434_DEFAULT_SPI_FREQ,
        .spi_mode = CH9434_DEFAULT_SPI_MODE,
    };
    if (ch9434_manager_register(&ch9434_config) < 0) {
        SYS_LOG_WRN("CH9434 register failed");
        INIT_ERR(WOTEST_RESULT_INIT_FAIL_CH9434);
    }
    ch9434_init_clk_mode(CH9434_ENABLE, CH9434_ENABLE, 13);
    ch9434_device_t *ch9434_dev = ch9434_manager_get_device(0);
    if (ch9434_dev && ch9434_probe(ch9434_dev) != CH9434_OK) {
        SYS_LOG_WRN("CH9434 probe failed");
        INIT_ERR(WOTEST_RESULT_INIT_FAIL_CH9434);
    }
    sb_ch9434_port_init();
    fz235_manager_init();
#endif
    UPDATE_PROGRESS(3);

    /* step 3: FZ235 Servo 注册 */
#if WOTEST_ENABLE_FZ235_SERVO
    fz235_config_t servo_config = {
        .ch9434_device_id = 0,
        .uart_ch = 2,
        .baudrate = 9600,
        .buffer_size = 512,
        .frame_timeout_ms = 0,
    };
    if (fz235_manager_register_device(&servo_config) < 0) {
        SYS_LOG_WRN("FZ235 SERVO register failed");
        INIT_ERR(WOTEST_RESULT_INIT_FAIL_FZ235_SERVO);
    }
    s_fz235_servo = fz235_manager_get_device(WOTEST_FZ235_SERVO_ID);
    if (s_fz235_servo) {
        fz235_set_callback(s_fz235_servo, _fz235_servo_callback, NULL);
        if (fz235_stop(s_fz235_servo) != 0) {
            SYS_LOG_WRN("FZ235 SERVO stop failed");
            INIT_ERR(WOTEST_RESULT_INIT_FAIL_FZ235_SERVO);
        }
        if (fz235_load_off(s_fz235_servo) != 0) {
            SYS_LOG_WRN("FZ235 SERVO load off failed");
            INIT_ERR(WOTEST_RESULT_INIT_FAIL_FZ235_SERVO);
        }
        fz235_set_current(s_fz235_servo, g_cfg_app->wotest_reference.dynamic_reference[WOTEST_ITEM_SERVO_CURRENT]);
    }
#endif
    UPDATE_PROGRESS(4);

    /* step 4: FZ235 FC 注册 */
#if WOTEST_ENABLE_FZ235_FC
    fz235_config_t fc_config = {
        .ch9434_device_id = 0,
        .uart_ch = 3,
        .baudrate = 9600,
        .buffer_size = 512,
        .frame_timeout_ms = 0,
    };
    if (fz235_manager_register_device(&fc_config) < 0) {
        SYS_LOG_WRN("FZ235 FC register failed");
        INIT_ERR(WOTEST_RESULT_INIT_FAIL_FZ235_FC);
    }
    s_fz235_fc = fz235_manager_get_device(WOTEST_FZ235_FC_ID);
    if (s_fz235_fc) {
        fz235_set_callback(s_fz235_fc, _fz235_fc_callback, NULL);
        if (fz235_stop(s_fz235_fc) != 0) {
            SYS_LOG_WRN("FZ235 FC stop failed");
            INIT_ERR(WOTEST_RESULT_INIT_FAIL_FZ235_FC);
        }
        if (fz235_load_off(s_fz235_fc) != 0) {
            SYS_LOG_WRN("FZ235 FC load off failed");
            INIT_ERR(WOTEST_RESULT_INIT_FAIL_FZ235_FC);
        }
        fz235_set_current(s_fz235_fc, g_cfg_app->wotest_reference.dynamic_reference[WOTEST_ITEM_FC_CURRENT]);
    }
#endif
    UPDATE_PROGRESS(5);

    /* step 5: FZ235 ESC 注册 */
#if WOTEST_ENABLE_FZ235_ESC
    fz235_config_t esc_config = {
        .ch9434_device_id = 0,
        .uart_ch = 1,
        .baudrate = 9600,
        .buffer_size = 512,
        .frame_timeout_ms = 0,
    };
    if (fz235_manager_register_device(&esc_config) < 0) {
        SYS_LOG_WRN("FZ235 ESC register failed");
        INIT_ERR(WOTEST_RESULT_INIT_FAIL_FZ235_ESC);
    }
    s_fz235_esc = fz235_manager_get_device(WOTEST_FZ235_ESC_ID);
    if (s_fz235_esc) {
        fz235_set_callback(s_fz235_esc, _fz235_esc_callback, NULL);
        if (fz235_stop(s_fz235_esc) != 0) {
            SYS_LOG_WRN("FZ235 ESC stop failed");
            INIT_ERR(WOTEST_RESULT_INIT_FAIL_FZ235_ESC);
        }
        if (fz235_load_off(s_fz235_esc) != 0) {
            SYS_LOG_WRN("FZ235 ESC load off failed");
            INIT_ERR(WOTEST_RESULT_INIT_FAIL_FZ235_ESC);
        }
        float esc_cur = g_cfg_app->wotest_reference.esc_load_current;
        if (esc_cur <= 0) esc_cur = WOTEST_DEFAULT_ESC_LOAD_CURRENT;
        fz235_set_current(s_fz235_esc, esc_cur);
    }
#endif
    UPDATE_PROGRESS(6);

    /* step 6: ADS1115 注册 */
    ads1115_manager_init();
    ads1115_config_t ads_config = {
        .i2c_num = 0,
        .dev_addr = 0x48,
        .sda_gpio = 6,
        .scl_gpio = 7,
        .mux = ADS1115_MUX_0_GND,
        .pga = ADS1115_PGA_0_512V,
        .dr = ADS1115_DR_128SPS,
        .continuous_mode = true,
    };
    if (ads1115_manager_register_device(&ads_config) < 0) {
        SYS_LOG_WRN("ADS1115 register failed");
        INIT_ERR(WOTEST_RESULT_INIT_FAIL_ADS1115);
    }
    s_ads1115 = ads1115_manager_get_device(WOTEST_ADS1115_ID);
    UPDATE_PROGRESS(7);

    /* step 7: 滤波器初始化 */
    lpf_2nd_init(&s_voltage_filter, WOTEST_FILTER_CUTOFF_FREQ, WOTEST_FILTER_SAMPLE_RATE);
    lpf_2nd_init(&s_current_filter, WOTEST_FILTER_CUTOFF_FREQ, WOTEST_FILTER_SAMPLE_RATE);
    UPDATE_PROGRESS(8);

    /* step 8: 默认参考值初始化 */
    _init_default_references();
    UPDATE_PROGRESS(9);

    /* step 9: ADS1115 轮询线程启动 */
    g_ads_poll_running = true;
    if (os_thread_create(&s_ads_thread, "ads_poll", _ads1115_poll_thread,
                          NULL, 4096, OS_PRIORITY_NORMAL) != OS_OK) {
        SYS_LOG_WRN("Failed to create ADS1115 poll thread");
    }
    UPDATE_PROGRESS(10);

    /* step 10: 串口屏幕命令回调注册 */
    uart_screen_set_callback(_screen_cmd_callback);
    UPDATE_PROGRESS(11);

    /* step 11: 工厂测试模块初始化 */
    wotest_factory_init();
    UPDATE_PROGRESS(12);

    /* step 12: 屏幕轮询线程启动 */
    g_screen_poll_running = true;
    if (os_thread_create(&s_screen_thread, "screen_poll", _screen_poll_thread,
                          NULL, 4096, OS_PRIORITY_NORMAL) != OS_OK) {
        SYS_LOG_WRN("Failed to create screen poll thread");
        INIT_ERR(WOTEST_RESULT_INIT_FAIL_CH9434);
    }
    UPDATE_PROGRESS(13);

    /* step 13: 初始化完成，等待补齐15秒 */
    uint32_t elapsed = os_get_sys_time() - init_start_time;
    uint32_t remain = (WOTEST_INIT_TIMEOUT_MS > elapsed) ? (WOTEST_INIT_TIMEOUT_MS - elapsed) : 0;
    if (remain > 0) {
        os_thread_sleep(remain);
    }
    uart_screen_send_test_status(0, 100, 0, 0, 0);

    /* 成功：发送结果码0 */
    SYS_LOG_INF("Init completed successfully");
    uart_screen_send_test_result(0);
    g_init_completed = true;
    goto _init_exit;

_init_error:
    /* 失败：发送错误码 */
    SYS_LOG_WRN("Init failed: error_code=0x%02X", error_code);
    uart_screen_send_test_result(error_code);

_init_exit:
    g_init_running = false;
    SYS_LOG_DBG("Init thread exited");
}

void wotest_deinit(void)
{
    if (!s_wotest_state.is_initialized) {
        return;
    }

    SYS_LOG_DBG("Deinitializing WOTEST module...");

    /* 停止初始化线程并重置完成标志 */
    g_init_running = false;
    g_init_completed = false;
    os_thread_sleep(50);

    /* 停止串口屏幕发送线程 */
    g_screen_poll_running = false;
    os_thread_sleep(50);

    /* 停止 ADS1115 轮询线程 */
    g_ads_poll_running = false;
    os_thread_sleep(50);

#if WOTEST_ENABLE_FZ235_SERVO
    /* 停止舵机 FZ235 */
    if (s_fz235_servo) {
        fz235_stop(s_fz235_servo);
        fz235_load_off(s_fz235_servo);
    }
#endif

#if WOTEST_ENABLE_FZ235_FC
    /* 停止飞控 FZ235 */
    if (s_fz235_fc) {
        fz235_stop(s_fz235_fc);
        fz235_load_off(s_fz235_fc);
    }
#endif

#if WOTEST_ENABLE_FZ235_ESC
    /* 停止 ESC FZ235 */
    if (s_fz235_esc) {
        fz235_stop(s_fz235_esc);
        fz235_load_off(s_fz235_esc);
    }
#endif

    /* 反初始化工厂测试模块 */
    wotest_factory_deinit();

    /* 反初始化串口屏幕 */
    uart_screen_deinit();

    s_wotest_state.is_initialized = false;
    SYS_LOG_DBG("WOTEST module deinitialized");
}
int wotest_load_start(void)
{
    if (!s_wotest_state.is_initialized) {
        return WOTEST_ERR_NOT_INIT;
    }
    int ret = WOTEST_OK;
#if WOTEST_ENABLE_FZ235_SERVO
    ret = fz235_start(s_fz235_servo);
    if (ret != FZ235_OK) {
        SYS_LOG_WRN("Failed to start servo load: %d", ret);
        return WOTEST_ERR_COMM_FAIL;
    }
#endif
    os_thread_sleep(1000);
#if WOTEST_ENABLE_FZ235_FC
    ret = fz235_start(s_fz235_fc);
    if (ret != FZ235_OK) {
        SYS_LOG_WRN("Failed to start FC load: %d", ret);
        return WOTEST_ERR_COMM_FAIL;
    }
#endif
// #if WOTEST_ENABLE_FZ235_ESC
//     ret = fz235_start(s_fz235_esc);
//     if (ret != FZ235_OK) {
//         SYS_LOG_WRN("Failed to start ESC load: %d", ret);
//         return WOTEST_ERR_COMM_FAIL;
//     }
// #endif
    return WOTEST_OK;
}
int wotest_load_on(void)
{
    curr_offset_comp = 0.35;
    if (!s_wotest_state.is_initialized) {
        return WOTEST_ERR_NOT_INIT;
    }
    int ret = WOTEST_OK;

#if WOTEST_ENABLE_FZ235_SERVO
    ret = fz235_load_on(s_fz235_servo);
    if (ret != FZ235_OK) {
        SYS_LOG_WRN("Failed to turn on servo load: %d", ret);
        return WOTEST_ERR_COMM_FAIL;
    }
#endif

#if WOTEST_ENABLE_FZ235_FC
    ret = fz235_load_on(s_fz235_fc);
    if (ret != FZ235_OK) {
        SYS_LOG_WRN("Failed to turn on FC load: %d", ret);
        return WOTEST_ERR_COMM_FAIL;
    }
#endif

    s_wotest_state.load_enabled = true;
    SYS_LOG_INF("Loads enabled");
    return WOTEST_OK;
}
int wotest_load_stop(void)
{
    curr_offset_comp = 0.15;
    if (!s_wotest_state.is_initialized) {
        return WOTEST_ERR_NOT_INIT;
    }
    
#if WOTEST_ENABLE_FZ235_SERVO
    fz235_stop(s_fz235_servo);
#endif

#if WOTEST_ENABLE_FZ235_FC
    fz235_stop(s_fz235_fc);
#endif

#if WOTEST_ENABLE_FZ235_ESC
    fz235_stop(s_fz235_esc);
#endif

#if !WOTEST_ENABLE_FZ235_SERVO && !WOTEST_ENABLE_FZ235_FC && !WOTEST_ENABLE_FZ235_ESC
    SYS_LOG_WRN("No FZ235 enabled");
    return WOTEST_ERR_NO_DEVICE;
#endif

    s_wotest_state.load_enabled = false;
    return WOTEST_OK;  
}
int wotest_load_off(void)
{
    if (!s_wotest_state.is_initialized) {
        return WOTEST_ERR_NOT_INIT;
    }

#if WOTEST_ENABLE_FZ235_SERVO
    fz235_load_off(s_fz235_servo);
#endif

#if WOTEST_ENABLE_FZ235_FC
    fz235_load_off(s_fz235_fc);
#endif

    s_wotest_state.load_enabled = false;
    SYS_LOG_INF("Loads disabled");
    return WOTEST_OK;
}

int wotest_set_servo_load_current(float current)
{
    if (!s_wotest_state.is_initialized) {
        return WOTEST_ERR_NOT_INIT;
    }

#if WOTEST_ENABLE_FZ235_SERVO
    return fz235_set_current(s_fz235_servo, current);
#else
    (void)current;
    return WOTEST_ERR_NO_DEVICE;
#endif
}

int wotest_set_fc_load_current(float current)
{
    if (!s_wotest_state.is_initialized) {
        return WOTEST_ERR_NOT_INIT;
    }

#if WOTEST_ENABLE_FZ235_FC
    return fz235_set_current(s_fz235_fc, current);
#else
    (void)current;
    return WOTEST_ERR_NO_DEVICE;
#endif
}

int wotest_set_esc_load_current(float current)
{
    if (!s_wotest_state.is_initialized) {
        return WOTEST_ERR_NOT_INIT;
    }

#if WOTEST_ENABLE_FZ235_ESC
    return fz235_set_current(s_fz235_esc, current);
#else
    (void)current;
    return WOTEST_ERR_NO_DEVICE;
#endif
}

int wotest_load_esc_start(void)
{
#if WOTEST_ENABLE_FZ235_ESC
    if (!s_wotest_state.is_initialized || !s_fz235_esc) {
        return WOTEST_ERR_NOT_INIT;
    }
    return fz235_start(s_fz235_esc);
#else
    return WOTEST_ERR_NO_DEVICE;
#endif
}

int wotest_load_esc_stop(void)
{
#if WOTEST_ENABLE_FZ235_ESC
    if (!s_wotest_state.is_initialized || !s_fz235_esc) {
        return WOTEST_ERR_NOT_INIT;
    }
    fz235_stop(s_fz235_esc);
    return WOTEST_OK;
#else
    return WOTEST_ERR_NO_DEVICE;
#endif
}

int wotest_esc_load_on(void)
{
#if WOTEST_ENABLE_FZ235_ESC
    if (!s_wotest_state.is_initialized || !s_fz235_esc) {
        return WOTEST_ERR_NOT_INIT;
    }
    int ret = fz235_load_on(s_fz235_esc);
    if (ret == FZ235_OK) {
        SYS_LOG_INF("ESC load enabled");
    }
    return ret;
#else
    return WOTEST_ERR_NO_DEVICE;
#endif
}

int wotest_esc_load_off(void)
{
#if WOTEST_ENABLE_FZ235_ESC
    if (!s_wotest_state.is_initialized || !s_fz235_esc) {
        return WOTEST_ERR_NOT_INIT;
    }
    int ret = fz235_load_off(s_fz235_esc);
    if (ret == FZ235_OK) {
        SYS_LOG_INF("ESC load disabled");
    }
    return ret;
#else
    return WOTEST_ERR_NO_DEVICE;
#endif
}

int wotest_init(void)
{
    if (s_wotest_state.is_initialized) {
        SYS_LOG_WRN("WOTEST already initialized");
        return WOTEST_OK;
    }

    SYS_LOG_INF("Initializing WOTEST module...");

    /* 重置初始化状态 */
    g_init_running = true;
    g_init_completed = false;

    /* 1. 先初始化串口屏幕（用于显示初始化进度） */
    int ret = uart_screen_init();
    if (ret != 0) {
        SYS_LOG_WRN("Failed to init UART screen: %d", ret);
        g_init_running = false;
        return WOTEST_ERR_NO_DEVICE;
    }
    uart_screen_send_test_status(0, 0, 0, 0, 0);
    os_thread_sleep(500);

    /* 2. 启动初始化线程（15秒周期，逐步初始化并上报进度） */
    ret = os_thread_create(&s_init_thread, "wotest_init", _init_thread,
                           NULL, 8192, OS_PRIORITY_NORMAL);
    if (ret != OS_OK) {
        SYS_LOG_WRN("Failed to create init thread: %d", ret);
        uart_screen_deinit();
        g_init_running = false;
        return WOTEST_ERR_COMM_FAIL;
    }

    /* 标记已初始化（init 线程完成剩余初始化） */
    s_wotest_state.is_initialized = true;
    SYS_LOG_INF("WOTEST init started (screen first, then init thread)");

    return WOTEST_OK;
}

int wotest_set_reference(wotest_item_t item, float value)
{
    if (item >= WOTEST_ITEM_COUNT) {
        return WOTEST_ERR_INVALID_PARAM;
    }

    s_wotest_state.items[item].reference = value;
    _update_test_status();
    return WOTEST_OK;
}

const wotest_state_t* wotest_get_state(void)
{
    return &s_wotest_state;
}

void wotest_update(void)
{
    _update_test_status();
    _send_to_screen();
}

int wotest_start_auto_update(uint32_t interval_ms)
{
    /* 屏幕发送线程已在初始化时启动，此函数保留接口兼容性 */
    (void)interval_ms;
    return WOTEST_OK;
}

void wotest_stop_auto_update(void)
{
    /* 屏幕发送线程在模块反初始化时停止 */
    SYS_LOG_DBG("Auto update stopped");
}

void wotest_set_calibration(float voltage_ratio, float current_gain)
{
    s_calib.voltage_divider_ratio = voltage_ratio;
    s_calib.current_sense_gain = current_gain;
    SYS_LOG_INF("Calibration updated: voltage_ratio=%.2f, current_gain=%.2f",
                voltage_ratio, current_gain);
}

void wotest_get_calibration(wotest_calib_t *calib)
{
    if (calib) {
        calib->voltage_divider_ratio = s_calib.voltage_divider_ratio;
        calib->current_sense_gain = s_calib.current_sense_gain;
    }
}

bool wotest_is_initialized(void)
{
    return s_wotest_state.is_initialized;
}

bool wotest_init_completed(void)
{
    return g_init_completed;
}
