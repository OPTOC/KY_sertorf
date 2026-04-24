/**
 * @file voltage_converter.h
 * @brief Module voltage/current to inav voltage/current conversion module
 * @version 1.0
 * @date 2026-04-14
 *
 * Based on measured data (data.txt), using quadratic polynomial fit
 * to convert module voltage/current to inav voltage/current
 * Fit formula: inav = a*V² + b*V + c
 * Fit accuracy: RMSE < 0.01V/A, R² > 0.996
 */

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Convert module voltage to inav voltage
 * @param module_voltage Module voltage (V), recommended range 17.5V - 18.0V
 * @return inav voltage (V)
 *
 * Using quadratic polynomial fit: inav = a*V² + b*V + c
 * Fit coefficients:
 *   a = 0.7624647214
 *   b = -25.9954186200
 *   c = 238.7859662283
 * RMSE: 0.0095V, R²: 0.9963
 */
float voltage_module_to_inav(float module_voltage);

/**
 * @brief Convert module current to inav current
 * @param module_current Module current (A), recommended range 0.27A - 2.64A
 * @return inav current (A)
 *
 * Using quadratic polynomial fit: inav = a*I² + b*I + c
 * Fit coefficients:
 *   a = -0.0016296647
 *   b = 0.6863651731
 *   c = 0.5053321257
 * RMSE: 0.0102A, R²: 0.9996
 */
float current_module_to_inav(float module_current);

/**
 * @brief Get voltage fit coefficients (for verification/debug)
 * @param a Quadratic coefficient output (can be NULL)
 * @param b Linear coefficient output (can be NULL)
 * @param c Constant coefficient output (can be NULL)
 */
void voltage_get_fit_coefficients(float *a, float *b, float *c);

/**
 * @brief Get current fit coefficients (for verification/debug)
 * @param a Quadratic coefficient output (can be NULL)
 * @param b Linear coefficient output (can be NULL)
 * @param c Constant coefficient output (can be NULL)
 */
void current_get_fit_coefficients(float *a, float *b, float *c);

#ifdef __cplusplus
}
#endif
