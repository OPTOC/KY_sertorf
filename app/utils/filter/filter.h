/**
 * @file filter.h
 * @brief 数字滤波器模块 - 一阶和二阶低通滤波器
 * @version 1.0
 * @date 2026-03-31
 */

#ifndef _FILTER_H_
#define _FILTER_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * 一阶低通滤波器 (First-Order LPF)
 * ============================================================================ */

/**
 * @brief 一阶低通滤波器结构
 *
 * 公式: y[n] = α * x[n] + (1-α) * y[n-1]
 * 其中: α = 1 - e^(-2π * fc / fs)
 */
typedef struct {
    float alpha;             /* 滤波系数 [0-1] */
    float output;            /* 上一次的输出值 y[n-1] */
} lpf_1st_t;

/**
 * @brief 初始化一阶低通滤波器
 * @param lpf 滤波器结构指针
 * @param cutoff_freq 截止频率 (Hz)
 * @param sample_rate 采样频率 (Hz)
 */
void lpf_1st_init(lpf_1st_t *lpf, float cutoff_freq, float sample_rate);

/**
 * @brief 更新一阶低通滤波器
 * @param lpf 滤波器结构指针
 * @param input 输入值
 * @return 滤波后的输出值
 */
float lpf_1st_update(lpf_1st_t *lpf, float input);

/**
 * @brief 重置一阶低通滤波器状态
 * @param lpf 滤波器结构指针
 */
void lpf_1st_reset(lpf_1st_t *lpf);

/* ============================================================================
 * 二阶低通滤波器 (Second-Order LPF / Biquad)
 * ============================================================================ */

/**
 * @brief 二阶低通滤波器结构 (Biquad 形式)
 *
 * 公式: y[n] = b0*x[n] + b1*x[n-1] + b2*x[n-2] - a1*y[n-1] - a2*y[n-2]
 */
typedef struct {
    float b0, b1, b2;         /* 前向系数 */
    float a1, a2;             /* 反馈系数 */
    float x1, x2;             /* 输入历史 x[n-1], x[n-2] */
    float y1, y2;             /* 输出历史 y[n-1], y[n-2] */
} lpf_2nd_t;

/**
 * @brief 初始化二阶低通滤波器
 * @param lpf 滤波器结构指针
 * @param cutoff_freq 截止频率 (Hz)
 * @param sample_rate 采样频率 (Hz)
 */
void lpf_2nd_init(lpf_2nd_t *lpf, float cutoff_freq, float sample_rate);

/**
 * @brief 更新二阶低通滤波器
 * @param lpf 滤波器结构指针
 * @param input 输入值
 * @return 滤波后的输出值
 */
float lpf_2nd_update(lpf_2nd_t *lpf, float input);

/**
 * @brief 重置二阶低通滤波器状态
 * @param lpf 滤波器结构指针
 */
void lpf_2nd_reset(lpf_2nd_t *lpf);

#ifdef __cplusplus
}
#endif

#endif /* _FILTER_H_ */
