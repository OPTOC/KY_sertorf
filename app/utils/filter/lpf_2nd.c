/**
 * @file lpf_2nd.c
 * @brief 二阶低通滤波器实现 (巴特沃斯 Biquad)
 * @version 1.0
 * @date 2026-03-31
 */

#include "filter.h"
#include <math.h>

/**
 * @brief 初始化二阶巴特沃斯低通滤波器
 *
 * 使用双线性变换设计，系数计算公式：
 * K = tan(π * fc / fs)
 * norm = 1 / (1 + K*sqrt(2) + K^2)
 * b0 = K^2 * norm
 * b1 = 2 * b0
 * b2 = b0
 * a1 = 2 * (K^2 - 1) * norm
 * a2 = (1 - K*sqrt(2) + K^2) * norm
 */
void lpf_2nd_init(lpf_2nd_t *lpf, float cutoff_freq, float sample_rate)
{
    if (lpf == NULL || sample_rate <= 0.0f) {
        return;
    }

    /* 限制截止频率范围 (奈奎斯特频率) */
    if (cutoff_freq <= 0.0f) {
        cutoff_freq = 1.0f;
    }
    if (cutoff_freq >= sample_rate * 0.5f) {
        cutoff_freq = sample_rate * 0.49f;
    }

    /* 计算 K = tan(π * fc / fs) */
    float K = tanf(M_PI * cutoff_freq / sample_rate);
    float K2 = K * K;

    /* 计算归一化系数 norm */
    float norm = 1.0f / (1.0f + K * 1.414213562f + K2);  /* sqrt(2) ≈ 1.414213562 */

    /* 计算双二阶系数 */
    lpf->b0 = K2 * norm;
    lpf->b1 = 2.0f * lpf->b0;
    lpf->b2 = lpf->b0;
    lpf->a1 = 2.0f * (K2 - 1.0f) * norm;
    lpf->a2 = (1.0f - K * 1.414213562f + K2) * norm;

    /* 初始化状态变量 */
    lpf->x1 = 0.0f;
    lpf->x2 = 0.0f;
    lpf->y1 = 0.0f;
    lpf->y2 = 0.0f;
}

float lpf_2nd_update(lpf_2nd_t *lpf, float input)
{
    if (lpf == NULL) {
        return input;
    }

    /* 双二阶差分方程:
     * y[n] = b0*x[n] + b1*x[n-1] + b2*x[n-2] - a1*y[n-1] - a2*y[n-2]
     */
    float output = lpf->b0 * input
                 + lpf->b1 * lpf->x1
                 + lpf->b2 * lpf->x2
                 - lpf->a1 * lpf->y1
                 - lpf->a2 * lpf->y2;

    /* 更新状态变量 */
    lpf->x2 = lpf->x1;
    lpf->x1 = input;
    lpf->y2 = lpf->y1;
    lpf->y1 = output;

    return output;
}

void lpf_2nd_reset(lpf_2nd_t *lpf)
{
    if (lpf == NULL) {
        return;
    }

    lpf->x1 = 0.0f;
    lpf->x2 = 0.0f;
    lpf->y1 = 0.0f;
    lpf->y2 = 0.0f;
}
