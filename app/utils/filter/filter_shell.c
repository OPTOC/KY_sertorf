/**
 * @file filter_shell.c
 * @brief 滤波器 Shell 命令实现
 * @version 1.0
 * @date 2026-03-31
 *
 * Shell命令结构:
 * filter <sub-command> [arguments...]
 *
 * 子命令列表:
 *   lpf1 <fc> <fs> [count]     - 测试一阶低通滤波器
 *   lpf2 <fc> <fs> [count]     - 测试二阶低通滤波器
 *   compare <fc> <fs> [count]  - 比较一阶和二阶滤波器
 *
 * 测试场景说明:
 *   1. 原始信号 (raw)      - 干净的真实信号，无噪声
 *   2. 测量数据 (measured) - 原始信号 + 噪声，模拟传感器读数
 *   3. 滤波数据 (filtered) - 对测量数据进行滤波后的结果
 */

#include "filter_shell.h"
#include "filter.h"
#include "shell/sh.h"
#include "sys_log.h"
#include "os/os_thread.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
#undef SYS_LOG_DOMAIN
#define SYS_LOG_DOMAIN "FILTER_SH"

/* 噪声幅度配置 */
#define NOISE_AMPLITUDE          0.3f    /* 噪声幅度 ±0.3V */

/* ============================================================================
 * 内部辅助函数
 * ============================================================================ */

/**
 * @brief 生成原始测试信号 - 直流 + 低频正弦波
 * @param t         时间 (秒)
 * @param freq      信号频率 (Hz)
 * @return 原始信号值 (V)
 *
 * 生成公式: raw = 1.5V + 0.8V * sin(2π * f * t)
 * 这是一个干净的信号，无噪声
 */
static float _generate_raw_signal(float t, float freq)
{
    return 1.5f + 0.8f * sinf(2.0f * M_PI * freq * t);
}

/**
 * @brief 在原始信号上添加噪声，模拟传感器测量
 * @param raw       原始信号值
 * @param seed      随机种子 (用于生成可重复的噪声)
 * @return 测量值 (原始信号 + 噪声)
 *
 * 噪声模型: 使用简单伪随机生成高斯白噪声
 */
static float _add_noise(float raw, int seed)
{
    /* 简单的伪随机噪声生成 (线性同余发生器) */
    static const uint32_t a = 1103515245;
    static const uint32_t c = 12345;
    static const uint32_t m = 0x7FFFFFFF;

    uint32_t rand_val = (a * seed + c) & m;
    /* 归一化到 [-1, 1] */
    float noise = ((float)(int32_t)rand_val / (float)m) * 2.0f - 1.0f;

    return raw + noise * NOISE_AMPLITUDE;
}

/**
 * @brief 打印滤波器测试信息
 */
static void _print_filter_test_info(sh_t *sh_hdl, float cutoff_freq, float sample_rate,
                                     float signal_freq, float noise_amp)
{
    sh_echo(sh_hdl, "\r\n");
    sh_echo(sh_hdl, "========================================\r\n");
    sh_echo(sh_hdl, "      Filter Test Parameters\r\n");
    sh_echo(sh_hdl, "========================================\r\n");
    sh_echo(sh_hdl, "  Cutoff Frequency:  %.2f Hz\r\n", cutoff_freq);
    sh_echo(sh_hdl, "  Sample Rate:       %.2f Hz\r\n", sample_rate);
    sh_echo(sh_hdl, "  Signal Frequency:  %.2f Hz\r\n", signal_freq);
    sh_echo(sh_hdl, "  Noise Amplitude:   ±%.3f V\r\n", noise_amp);
    sh_echo(sh_hdl, "\r\n");
    sh_echo(sh_hdl, "  Signal: raw = 1.5V + 0.8V * sin(2πft)\r\n");
    sh_echo(sh_hdl, "  Measured = raw + noise\r\n");
    sh_echo(sh_hdl, "========================================\r\n");
    sh_echo(sh_hdl, "\r\n");
}

/* ============================================================================
 * 一阶低通滤波器测试命令
 * ============================================================================ */

/**
 * @brief 测试一阶低通滤波器
 * 用法: filter lpf1 <fc> <fs> [count]
 *   fc    - 截止频率 (Hz)
 *   fs    - 采样频率 (Hz)
 *   count - 采样点数 (默认 20)
 */
SH_CMD_FN(_cmd_lpf1_test)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: filter lpf1 <fc> <fs> [count]\r\n");
        sh_echo(sh_hdl, "\r\n");
        sh_echo(sh_hdl, "Arguments:\r\n");
        sh_echo(sh_hdl, "  fc    - Cutoff frequency (Hz)\r\n");
        sh_echo(sh_hdl, "  fs    - Sample rate (Hz)\r\n");
        sh_echo(sh_hdl, "  count - Number of samples (default: 20)\r\n");
        sh_echo(sh_hdl, "\r\n");
        sh_echo(sh_hdl, "Example:\r\n");
        sh_echo(sh_hdl, "  filter lpf1 5 100 50   - Test 5Hz cutoff, 100Hz sample, 50 points\r\n");
        return -1;
    }

    /* 解析参数 */
    sh_parse_t pv_fc = sh_parse_value(argv[0]);
    sh_parse_t pv_fs = sh_parse_value(argv[1]);

    if (pv_fc.type != _PARSE_TYPE_FLOAT && pv_fc.type != _PARSE_TYPE_UNSIGNED) {
        sh_echo(sh_hdl, "Invalid cutoff frequency\r\n");
        return -1;
    }
    if (pv_fs.type != _PARSE_TYPE_FLOAT && pv_fs.type != _PARSE_TYPE_UNSIGNED) {
        sh_echo(sh_hdl, "Invalid sample rate\r\n");
        return -1;
    }

    float fc = (pv_fc.type == _PARSE_TYPE_FLOAT) ? pv_fc.value.val_float : pv_fc.value.val_unsigned;
    float fs = (pv_fs.type == _PARSE_TYPE_FLOAT) ? pv_fs.value.val_float : pv_fs.value.val_unsigned;
    int count = (argc >= 3) ? atoi(argv[2]) : 20;

    if (count <= 0) count = 20;
    if (count > 100) count = 100;

    /* 测试信号频率 - 使用低频信号以便观察滤波效果 */
    float signal_freq = fc * 0.5f;  /* 信号频率为截止频率的一半 */

    _print_filter_test_info(sh_hdl, fc, fs, signal_freq, NOISE_AMPLITUDE);

    /* 初始化一阶滤波器 */
    lpf_1st_t lpf;
    lpf_1st_init(&lpf, fc, fs);

    sh_echo(sh_hdl, "First-Order LPF:\r\n");
    sh_echo(sh_hdl, "  alpha = %.6f\r\n", lpf.alpha);
    sh_echo(sh_hdl, "\r\n");
    sh_echo(sh_hdl, "===== 1st Order Filter Results =====\r\n");
    sh_echo(sh_hdl, "--[ Raw:原始信号 | Meas:测量(含噪声) | Filt:滤波后 ]--\r\n");
    sh_echo(sh_hdl, " Sample |  Raw(V)  | Meas(V)  | Filt(V)  | Err(V)\r\n");
    sh_echo(sh_hdl, "--------|----------|----------|----------|----------\r\n");

    float t = 0.0f;
    float dt = 1.0f / fs;
    float total_error = 0.0f;
    float meas_raw_error = 0.0f;

    for (int i = 0; i < count; i++) {
        /* 1. 生成原始干净信号 */
        float raw = _generate_raw_signal(t, signal_freq);

        /* 2. 添加噪声得到测量值 (模拟传感器读数) */
        float measured = _add_noise(raw, i * 7919);  /* 使用质数作为种子 */

        /* 3. 对测量值进行滤波 */
        float filtered = lpf_1st_update(&lpf, measured);

        /* 计算误差 */
        float filt_error = fabsf(filtered - raw);
        float meas_error = fabsf(measured - raw);

        total_error += filt_error;
        meas_raw_error += meas_error;

        /* 打印所有样本 */
        sh_echo(sh_hdl, "   %3d   | %7.4f  | %7.4f  | %7.4f  | %7.4f\r\n",
                i, raw, measured, filtered, filt_error);

        t += dt;
    }

    sh_echo(sh_hdl, "\r\n");
    sh_echo(sh_hdl, "Statistics:\r\n");
    sh_echo(sh_hdl, "  Avg error (Measured vs Raw):  %.4f V\r\n", meas_raw_error / count);
    sh_echo(sh_hdl, "  Avg error (Filtered vs Raw):  %.4f V\r\n", total_error / count);
    sh_echo(sh_hdl, "  Noise reduction:             %.1f%%\r\n",
            (1.0f - (total_error / meas_raw_error)) * 100.0f);
    sh_echo(sh_hdl, "\r\n");

    return 0;
}

/* ============================================================================
 * 二阶低通滤波器测试命令
 * ============================================================================ */

/**
 * @brief 测试二阶低通滤波器
 * 用法: filter lpf2 <fc> <fs> [count]
 */
SH_CMD_FN(_cmd_lpf2_test)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: filter lpf2 <fc> <fs> [count]\r\n");
        sh_echo(sh_hdl, "\r\n");
        sh_echo(sh_hdl, "Arguments:\r\n");
        sh_echo(sh_hdl, "  fc    - Cutoff frequency (Hz)\r\n");
        sh_echo(sh_hdl, "  fs    - Sample rate (Hz)\r\n");
        sh_echo(sh_hdl, "  count - Number of samples (default: 20)\r\n");
        sh_echo(sh_hdl, "\r\n");
        sh_echo(sh_hdl, "Example:\r\n");
        sh_echo(sh_hdl, "  filter lpf2 5 100 50   - Test 5Hz cutoff, 100Hz sample, 50 points\r\n");
        return -1;
    }

    /* 解析参数 */
    sh_parse_t pv_fc = sh_parse_value(argv[0]);
    sh_parse_t pv_fs = sh_parse_value(argv[1]);

    if (pv_fc.type != _PARSE_TYPE_FLOAT && pv_fc.type != _PARSE_TYPE_UNSIGNED) {
        sh_echo(sh_hdl, "Invalid cutoff frequency\r\n");
        return -1;
    }
    if (pv_fs.type != _PARSE_TYPE_FLOAT && pv_fs.type != _PARSE_TYPE_UNSIGNED) {
        sh_echo(sh_hdl, "Invalid sample rate\r\n");
        return -1;
    }

    float fc = (pv_fc.type == _PARSE_TYPE_FLOAT) ? pv_fc.value.val_float : pv_fc.value.val_unsigned;
    float fs = (pv_fs.type == _PARSE_TYPE_FLOAT) ? pv_fs.value.val_float : pv_fs.value.val_unsigned;
    int count = (argc >= 3) ? atoi(argv[2]) : 20;

    if (count <= 0) count = 20;
    if (count > 100) count = 100;

    float signal_freq = fc * 0.5f;

    _print_filter_test_info(sh_hdl, fc, fs, signal_freq, NOISE_AMPLITUDE);

    /* 初始化二阶滤波器 */
    lpf_2nd_t lpf;
    lpf_2nd_init(&lpf, fc, fs);

    sh_echo(sh_hdl, "Second-Order LPF (Butterworth):\r\n");
    sh_echo(sh_hdl, "  b0=%.5f, b1=%.5f, b2=%.5f\r\n", lpf.b0, lpf.b1, lpf.b2);
    sh_echo(sh_hdl, "  a1=%.5f, a2=%.5f\r\n", lpf.a1, lpf.a2);
    sh_echo(sh_hdl, "\r\n");
    sh_echo(sh_hdl, "===== 2nd Order Filter Results =====\r\n");
    sh_echo(sh_hdl, "--[ Raw:原始信号 | Meas:测量(含噪声) | Filt:滤波后 ]--\r\n");
    sh_echo(sh_hdl, " Sample |  Raw(V)  | Meas(V)  | Filt(V)  | Err(V)\r\n");
    sh_echo(sh_hdl, "--------|----------|----------|----------|----------\r\n");

    float t = 0.0f;
    float dt = 1.0f / fs;
    float total_error = 0.0f;
    float meas_raw_error = 0.0f;

    for (int i = 0; i < count; i++) {
        float raw = _generate_raw_signal(t, signal_freq);
        float measured = _add_noise(raw, i * 7919);
        float filtered = lpf_2nd_update(&lpf, measured);

        float filt_error = fabsf(filtered - raw);
        float meas_error = fabsf(measured - raw);

        total_error += filt_error;
        meas_raw_error += meas_error;

        sh_echo(sh_hdl, "   %3d   | %7.4f  | %7.4f  | %7.4f  | %7.4f\r\n",
                i, raw, measured, filtered, filt_error);

        t += dt;
    }

    sh_echo(sh_hdl, "\r\n");
    sh_echo(sh_hdl, "Statistics:\r\n");
    sh_echo(sh_hdl, "  Avg error (Measured vs Raw):  %.4f V\r\n", meas_raw_error / count);
    sh_echo(sh_hdl, "  Avg error (Filtered vs Raw):  %.4f V\r\n", total_error / count);
    sh_echo(sh_hdl, "  Noise reduction:             %.1f%%\r\n",
            (1.0f - (total_error / meas_raw_error)) * 100.0f);
    sh_echo(sh_hdl, "\r\n");

    return 0;
}

/**
 * @brief 比较一阶和二阶滤波器
 * 用法: filter compare <fc> <fs> [count]
 */
SH_CMD_FN(_cmd_compare)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: filter compare <fc> <fs> [count]\r\n");
        sh_echo(sh_hdl, "\r\n");
        sh_echo(sh_hdl, "Compare 1st and 2nd order filter performance\r\n");
        return -1;
    }

    sh_parse_t pv_fc = sh_parse_value(argv[0]);
    sh_parse_t pv_fs = sh_parse_value(argv[1]);

    float fc = (pv_fc.type == _PARSE_TYPE_FLOAT) ? pv_fc.value.val_float : pv_fc.value.val_unsigned;
    float fs = (pv_fs.type == _PARSE_TYPE_FLOAT) ? pv_fs.value.val_float : pv_fs.value.val_unsigned;
    int count = (argc >= 3) ? atoi(argv[2]) : 30;

    if (count <= 0) count = 20;
    if (count > 100) count = 100;

    (void)fc;  /* compare命令使用阶跃信号，不需要signal_freq */

    sh_echo(sh_hdl, "\r\n");
    sh_echo(sh_hdl, "==========================================\r\n");
    sh_echo(sh_hdl, "      Filter Comparison (fc=%.1fHz)\r\n", fc);
    sh_echo(sh_hdl, "==========================================\r\n");
    sh_echo(sh_hdl, "\r\n");

    /* 初始化两个滤波器 */
    lpf_1st_t lpf1;
    lpf_2nd_t lpf2;
    lpf_1st_init(&lpf1, fc, fs);
    lpf_2nd_init(&lpf2, fc, fs);

    /* 使用阶跃信号测试 */
    float raw_step = 2.0f;  /* 原始阶跃信号 2V */

    sh_echo(sh_hdl, "Step Response Test (raw signal: %.2f V)\r\n", raw_step);
    sh_echo(sh_hdl, "Measured = raw + noise\r\n");
    sh_echo(sh_hdl, "\r\n");
    sh_echo(sh_hdl, " Sample |   Raw    | Measured |  1st Fil |  2nd Fil\r\n");
    sh_echo(sh_hdl, "--------|----------|----------|----------|----------\r\n");

    float err1_total = 0.0f, err2_total = 0.0f;
    float meas_err_total = 0.0f;

    for (int i = 0; i < count; i++) {
        float raw = raw_step;
        float measured = _add_noise(raw, i * 7919);
        float out1 = lpf_1st_update(&lpf1, measured);
        float out2 = lpf_2nd_update(&lpf2, measured);

        err1_total += fabsf(out1 - raw);
        err2_total += fabsf(out2 - raw);
        meas_err_total += fabsf(measured - raw);

        if (i < 20 || i >= count - 5) {
            sh_echo(sh_hdl, "   %3d   | %7.4f  | %7.4f  | %7.4f  | %7.4f\r\n",
                    i, raw, measured, out1, out2);
        } else if (i == 20) {
            sh_echo(sh_hdl, "   ...\r\n");
        }
    }

    sh_echo(sh_hdl, "\r\n");
    sh_echo(sh_hdl, "Average Error (vs Raw Signal):\r\n");
    sh_echo(sh_hdl, "  Measured:     %.4f V\r\n", meas_err_total / count);
    sh_echo(sh_hdl, "  1st Order:    %.4f V  (%.1f%% noise reduction)\r\n",
            err1_total / count, (1.0f - err1_total / meas_err_total) * 100.0f);
    sh_echo(sh_hdl, "  2nd Order:    %.4f V  (%.1f%% noise reduction)\r\n",
            err2_total / count, (1.0f - err2_total / meas_err_total) * 100.0f);
    sh_echo(sh_hdl, "\r\n");
    sh_echo(sh_hdl, "==========================================\r\n");
    sh_echo(sh_hdl, "\r\n");

    return 0;
}

/* ============================================================================
 * Shell 命令注册
 * ============================================================================ */

/* 子命令定义 */
SH_DEF_SUB_CMD(
    sub_filter,
    SH_SETUP_CMD("lpf1", "测试一阶低通滤波器 <fc> <fs> [count]", _cmd_lpf1_test, NULL),
    SH_SETUP_CMD("lpf2", "测试二阶低通滤波器 <fc> <fs> [count]", _cmd_lpf2_test, NULL),
    SH_SETUP_CMD("compare", "比较一阶和二阶滤波器 <fc> <fs> [count]", _cmd_compare, NULL),
);

/* 主命令定义 */
SH_DEF_CMD(
    _register_cmd_filter,
    SH_SETUP_CMD("filter", "数字滤波器测试命令", NULL, sub_filter),
);

/* 注册函数 */
void filter_shell_register(void)
{
    sh_register_cmd(&_register_cmd_filter);
    SYS_LOG_INF("Filter shell commands registered");
}

/* 注销函数 */
void filter_shell_unregister(void)
{
    sh_unregister_cmd(&_register_cmd_filter);
    SYS_LOG_INF("Filter shell commands unregistered");
}
