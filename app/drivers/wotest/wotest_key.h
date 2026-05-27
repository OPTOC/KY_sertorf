#pragma once

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>         // 如果在裸机下，用平台自带的延时函数替代
#include "../pin_io/pin_io.h"
#include "../../config/board_config.h"
#include "../../config/app_config.h"
#include "sys_log.h"
#include "os/os.h"
#include "device.h"
#include "../led_strip/led_strip.h"


extern bool key_single_click,key_press_down,key_press_up;
/**
 * @brief 清除按键事件标志
 */
void key_clear_events(void);

/**
 * @brief 设置按键触发工厂测试模式（内部使用）
 */
void key_set_factory_trigger_mode(bool enable);
/**
 * @brief 设置boot按键输出
 */
void boot_set(uint8_t value);

bool key_get_status(void);

void key_start(void);

void sertrf_key_init(void);
// 硬件复位
void hard_reset_set(uint8_t value);

// USB模拟开关
void usb_switch_on(void);

void usb_switch_off(void);