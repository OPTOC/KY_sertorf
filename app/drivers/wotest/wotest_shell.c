/**
 * @file wotest_shell.c
 * @brief WOTEST 模块 Shell 命令实现
 * @version 1.0
 * @date 2026-04-01
 */

#include "wotest_shell.h"
#include "wotest.h"
#include "shell/sh.h"
#include "sys_log.h"

#define SYS_LOG_DOMAIN "wotest_shell"

/* ============================================================================
 * Shell 命令实现
 * ============================================================================ */

/**
 * @brief 初始化命令
 */
static int _cmd_init(sh_t *sh_hdl, int argc, char *argv[])
{
    (void)sh_hdl;
    int ret = wotest_init();
    if (ret == WOTEST_OK) {
        sh_echo(sh_hdl, "WOTEST module initialized\r\n");
    } else {
        sh_echo(sh_hdl, "Failed to initialize WOTEST: %d\r\n", ret);
    }
    return 0;
}

/**
 * @brief 反初始化命令
 */
static int _cmd_deinit(sh_t *sh_hdl, int argc, char *argv[])
{
    (void)sh_hdl;
    (void)argc;
    (void)argv;
    wotest_deinit();
    sh_echo(sh_hdl, "WOTEST module deinitialized\r\n");
    return 0;
}

/**
 * @brief 开启负载命令
 */
static int _cmd_load_on(sh_t *sh_hdl, int argc, char *argv[])
{
    (void)sh_hdl;
    (void)argc;
    (void)argv;
    int ret = wotest_load_on();
    if (ret == WOTEST_OK) {
        sh_echo(sh_hdl, "Loads enabled\r\n");
    } else {
        sh_echo(sh_hdl, "Failed to enable loads: %d\r\n", ret);
    }
    return 0;
}

/**
 * @brief 关闭负载命令
 */
static int _cmd_load_off(sh_t *sh_hdl, int argc, char *argv[])
{
    (void)sh_hdl;
    (void)argc;
    (void)argv;
    int ret = wotest_load_off();
    if (ret == WOTEST_OK) {
        sh_echo(sh_hdl, "Loads disabled\r\n");
    } else {
        sh_echo(sh_hdl, "Failed to disable loads: %d\r\n", ret);
    }
    return 0;
}

/**
 * @brief 显示状态命令
 */
static int _cmd_status(sh_t *sh_hdl, int argc, char *argv[])
{
    (void)argc;
    (void)argv;
    const wotest_state_t *state = wotest_get_state();
    if (!state || !wotest_is_initialized()) {
        sh_echo(sh_hdl, "WOTEST not initialized\r\n");
        return 0;
    }

    const char *item_names[] = {
        "SERVO_VOLTAGE",
        "SERVO_CURRENT",
        "FC_VOLTAGE",
        "FC_CURRENT",
        "TOTAL_VOLTAGE",
        "TOTAL_CURRENT",
    };

    sh_echo(sh_hdl, "\r\n=== WOTEST Status ===\r\n");
    sh_echo(sh_hdl, "Load Enabled: %s\r\n", state->load_enabled ? "Yes" : "No");
    sh_echo(sh_hdl, "All Passed: %s\r\n\r\n", state->all_passed ? "Yes" : "No");

    sh_echo(sh_hdl, "Items:\r\n");
    for (int i = 0; i < WOTEST_ITEM_COUNT; i++) {
        sh_echo(sh_hdl, "  [%d] %s:\r\n", i, item_names[i]);
        sh_echo(sh_hdl, "      Reference: %.2f\r\n", state->items[i].reference);
        sh_echo(sh_hdl, "      Measured:  %.2f\r\n", state->items[i].measured);
        sh_echo(sh_hdl, "      Tolerance: %.2f\r\n", state->items[i].tolerance);
        sh_echo(sh_hdl, "      Status:    %s\r\n\r\n", state->items[i].passed ? "PASS" : "FAIL");
    }

    sh_echo(sh_hdl, "====================\r\n");
    return 0;
}

/**
 * @brief 设置参考值命令
 */
static int _cmd_set_ref(sh_t *sh_hdl, int argc, char *argv[])
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: wotest set-ref <item> <value>\r\n");
        sh_echo(sh_hdl, "Items:\r\n");
        sh_echo(sh_hdl, "  0 - SERVO_VOLTAGE\r\n");
        sh_echo(sh_hdl, "  1 - SERVO_CURRENT\r\n");
        sh_echo(sh_hdl, "  2 - FC_VOLTAGE\r\n");
        sh_echo(sh_hdl, "  3 - FC_CURRENT\r\n");
        sh_echo(sh_hdl, "  4 - TOTAL_VOLTAGE\r\n");
        sh_echo(sh_hdl, "  5 - TOTAL_CURRENT\r\n");
        return 0;
    }

    int item = atoi(argv[0]);
    float value = atof(argv[1]);

    int ret = wotest_set_reference((wotest_item_t)item, value);
    if (ret == WOTEST_OK) {
        sh_echo(sh_hdl, "Reference updated: item=%d, value=%.2f\r\n", item, value);
    } else {
        sh_echo(sh_hdl, "Failed to set reference: %d\r\n", ret);
    }
    return 0;
}

/**
 * @brief 设置负载电流命令
 */
static int _cmd_set_load(sh_t *sh_hdl, int argc, char *argv[])
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: wotest set-load <servo_current> <fc_current>\r\n");
        return 0;
    }

    float servo_cur = atof(argv[0]);
    float fc_cur = atof(argv[1]);

    int ret = wotest_set_servo_load_current(servo_cur);
    if (ret != WOTEST_OK) {
        sh_echo(sh_hdl, "Failed to set servo load current: %d\r\n", ret);
        return 0;
    }

    ret = wotest_set_fc_load_current(fc_cur);
    if (ret != WOTEST_OK) {
        sh_echo(sh_hdl, "Failed to set FC load current: %d\r\n", ret);
        return 0;
    }

    sh_echo(sh_hdl, "Load current updated: servo=%.2fA, fc=%.2fA\r\n", servo_cur, fc_cur);
    return 0;
}

/**
 * @brief 校准系数命令
 */
static int _cmd_calib(sh_t *sh_hdl, int argc, char *argv[])
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: wotest calib <voltage_ratio> <current_gain>\r\n");
        sh_echo(sh_hdl, "Example: wotest calib 10.0 10.0\r\n");
        return 0;
    }

    float voltage_ratio = atof(argv[0]);
    float current_gain = atof(argv[1]);

    wotest_set_calibration(voltage_ratio, current_gain);
    sh_echo(sh_hdl, "Calibration updated: voltage_ratio=%.2f, current_gain=%.2f\r\n",
             voltage_ratio, current_gain);
    return 0;
}

/**
 * @brief 显示校准系数命令
 */
static int _cmd_show_calib(sh_t *sh_hdl, int argc, char *argv[])
{
    (void)argc;
    (void)argv;
    wotest_calib_t calib;
    wotest_get_calibration(&calib);

    sh_echo(sh_hdl, "Calibration:\r\n");
    sh_echo(sh_hdl, "  Voltage Divider Ratio: %.2f\r\n", calib.voltage_divider_ratio);
    sh_echo(sh_hdl, "  Current Sense Gain: %.2f\r\n", calib.current_sense_gain);
    return 0;
}

/**
 * @brief 开启 ESC 负载命令
 */
static int _cmd_esc_load_on(sh_t *sh_hdl, int argc, char *argv[])
{
    (void)sh_hdl;
    (void)argc;
    (void)argv;
    int ret = wotest_esc_load_on();
    if (ret == WOTEST_OK) {
        sh_echo(sh_hdl, "ESC load enabled\r\n");
    } else {
        sh_echo(sh_hdl, "Failed to enable ESC load: %d\r\n", ret);
    }
    return 0;
}

/**
 * @brief 关闭 ESC 负载命令
 */
static int _cmd_esc_load_off(sh_t *sh_hdl, int argc, char *argv[])
{
    (void)sh_hdl;
    (void)argc;
    (void)argv;
    int ret = wotest_esc_load_off();
    if (ret == WOTEST_OK) {
        sh_echo(sh_hdl, "ESC load disabled\r\n");
    } else {
        sh_echo(sh_hdl, "Failed to disable ESC load: %d\r\n", ret);
    }
    return 0;
}

/**
 * @brief 设置 ESC 负载电流命令
 */
static int _cmd_esc_load_current(sh_t *sh_hdl, int argc, char *argv[])
{
    if (argc < 1) {
        sh_echo(sh_hdl, "Usage: wotest esc-current <A>\r\n");
        return 0;
    }

    float current = atof(argv[0]);
    int ret = wotest_set_esc_load_current(current);
    if (ret == WOTEST_OK) {
        sh_echo(sh_hdl, "ESC load current set to %.2fA\r\n", current);
    } else {
        sh_echo(sh_hdl, "Failed to set ESC load current: %d\r\n", ret);
    }
    return 0;
}

/**
 * @brief 工厂测试状态命令
 */
static int _cmd_factory_status(sh_t *sh_hdl, int argc, char *argv[])
{
    (void)argc;
    (void)argv;
    const wotest_factory_state_t *state = wotest_factory_get_state();
    if (!state) {
        sh_echo(sh_hdl, "Factory test not initialized\r\n");
        return 0;
    }

    sh_echo(sh_hdl, "\r\n=== WOTEST Factory Test Status ===\r\n");
    sh_echo(sh_hdl, "Phase: %s\r\n", wotest_factory_phase_to_string(state->phase));
    sh_echo(sh_hdl, "Static Passed: %d/6\r\n", state->static_pass_count);
    sh_echo(sh_hdl, "Dynamic Passed: %d/6\r\n", state->dynamic_pass_count);
    sh_echo(sh_hdl, "Current Item: %d\r\n", state->current_item);
    sh_echo(sh_hdl, "Last Error Code: 0x%02X\r\n", state->last_error_code);
    sh_echo(sh_hdl, "ESC Load was: %s\r\n",
             state->esc_load_was_on ? "ON" : "OFF");

    /* 显示初始化错误信息 */
    uint8_t init_error_count = wotest_factory_get_init_error_count();
    if (init_error_count > 0) {
        sh_echo(sh_hdl, "Init Errors: %d\r\n", init_error_count);
        uint8_t errors[WOTEST_MAX_INIT_ERRORS];
        uint8_t count = wotest_factory_get_init_errors(errors, WOTEST_MAX_INIT_ERRORS);
        for (uint8_t i = 0; i < count; i++) {
            sh_echo(sh_hdl, "  [%d] 0x%02X (%s)\r\n", i, errors[i],
                    wotest_factory_result_to_string(errors[i]));
        }
    } else {
        sh_echo(sh_hdl, "Init Errors: none\r\n");
    }

    sh_echo(sh_hdl, "=================================\r\n");
    return 0;
}

/**
 * @brief 更新状态命令
 */
static int _cmd_update(sh_t *sh_hdl, int argc, char *argv[])
{
    (void)sh_hdl;
    (void)argc;
    (void)argv;
    wotest_update();
    sh_echo(sh_hdl, "Status updated\r\n");
    return 0;
}

/* ============================================================================
 * Shell 命令注册
 * ============================================================================ */

SH_DEF_SUB_CMD(
    sub_wotest,
    SH_SETUP_CMD("init", "Initialize WOTEST module", _cmd_init, NULL),
    SH_SETUP_CMD("deinit", "Deinitialize WOTEST module", _cmd_deinit, NULL),
    SH_SETUP_CMD("start", "Enable loads", _cmd_load_on, NULL),
    SH_SETUP_CMD("stop", "Disable loads", _cmd_load_off, NULL),
    SH_SETUP_CMD("status", "Show status", _cmd_status, NULL),
    SH_SETUP_CMD("update", "Update status", _cmd_update, NULL),
    SH_SETUP_CMD("set-ref", "Set reference value <item> <value>", _cmd_set_ref, NULL),
    SH_SETUP_CMD("set-load", "Set load current <servo> <fc>", _cmd_set_load, NULL),
    SH_SETUP_CMD("calib", "Set calibration <voltage_ratio> <current_gain>", _cmd_calib, NULL),
    SH_SETUP_CMD("show-calib", "Show calibration", _cmd_show_calib, NULL),
    SH_SETUP_CMD("esc-on", "Enable ESC load", _cmd_esc_load_on, NULL),
    SH_SETUP_CMD("esc-off", "Disable ESC load", _cmd_esc_load_off, NULL),
    SH_SETUP_CMD("esc-current", "Set ESC load current <A>", _cmd_esc_load_current, NULL),
    SH_SETUP_CMD("factory-status", "Show factory test status", _cmd_factory_status, NULL),
);

SH_DEF_CMD(
    _register_cmd_wotest,
    SH_SETUP_CMD("wotest", "Workplace test commands", NULL, sub_wotest),
);

void wotest_shell_register(void)
{
    sh_register_cmd(&_register_cmd_wotest);
}
