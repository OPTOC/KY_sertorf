#pragma once

#include <stdint.h>

int16_t sin_s16(int16_t deg); // deg: 0.1 角度, 返回: 分母为 0x7fffL 的分子值
int16_t cos_s16(int16_t deg); // deg: 0.1 角度, 返回: 分母为 0x7fffL 的分子值
