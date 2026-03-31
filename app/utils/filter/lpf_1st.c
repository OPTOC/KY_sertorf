/**
 * @file lpf_1st.c
 * @brief 一阶低通滤波器实现
 * @version 1.0
 * @date 2026-03-31
 */

#include "filter.h"
#include <math.h>

void lpf_1st_init(lpf_1st_t *lpf, float cutoff_freq, float sample_rate)
{
    if (lpf == NULL || sample_rate <= 0.0f) {
        return;
    }

    /* 限制截止频率范围 */
    if (cutoff_freq <= 0.0f) {
        cutoff_freq = 1.0f;
    }
    if (cutoff_freq >= sample_rate * 0.5f) {
        cutoff_freq = sample_rate * 0.49f;
    }

    /* 计算滤波系数: α = 1 - e^(-2π * fc / fs) */
    lpf->alpha = 1.0f - expf(-2.0f * M_PI * cutoff_freq / sample_rate);
    lpf->output = 0.0f;
}

float lpf_1st_update(lpf_1st_t *lpf, float input)
{
    if (lpf == NULL) {
        return input;
    }

    /* 一阶低通滤波公式: y[n] = α * x[n] + (1-α) * y[n-1] */
    lpf->output = lpf->alpha * input + (1.0f - lpf->alpha) * lpf->output;

    return lpf->output;
}

void lpf_1st_reset(lpf_1st_t *lpf)
{
    if (lpf == NULL) {
        return;
    }

    lpf->output = 0.0f;
}
