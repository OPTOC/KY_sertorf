/**
 * @file voltage_converter.c
 * @brief Module voltage/current to inav voltage/current conversion implementation
 */

#include "volt_curr_converter.h"

/**
 * @brief Convert module voltage to inav voltage
 * @param module_voltage Module voltage (V)
 * @return inav voltage (V)
 *
 * Using quadratic polynomial fit: inav = a*V² + b*V + c
 *
 * Fit coefficients based on measured data from data.txt (21 samples):
 *   a = 0.7624647214
 *   b = -25.9954186200
 *   c = 238.7859662283
 *
 * Fit accuracy:
 *   - RMSE: 0.0095V
 *   - Max error: 0.0218V
 *   - R²: 0.9963
 */
float voltage_module_to_inav(float module_voltage)
{
    const float a = 0.7624647214f;
    const float b = -25.9954186200f;
    const float c = 238.7859662283f;

    return a * module_voltage * module_voltage + b * module_voltage + c;
}

/**
 * @brief Convert module current to inav current
 * @param module_current Module current (A)
 * @return inav current (A)
 *
 * Using quadratic polynomial fit: inav = a*I² + b*I + c
 *
 * Fit coefficients based on measured data from data.txt (21 samples):
 *   a = -0.0016296647
 *   b = 0.6863651731
 *   c = 0.5053321257
 *
 * Fit accuracy:
 *   - RMSE: 0.0102A
 *   - Max error: 0.0207A
 *   - R²: 0.9996
 */
float current_module_to_inav(float module_current)
{
    const float a = -0.0016296647f;
    const float b = 0.6863651731f;
    const float c = 0.5053321257f;

    return a * module_current * module_current + b * module_current + c;
}

void voltage_get_fit_coefficients(float *a, float *b, float *c)
{
    if (a) *a = 0.7624647214f;
    if (b) *b = -25.9954186200f;
    if (c) *c = 238.7859662283f;
}

void current_get_fit_coefficients(float *a, float *b, float *c)
{
    if (a) *a = -0.0016296647f;
    if (b) *b = 0.6863651731f;
    if (c) *c = 0.5053321257f;
}
