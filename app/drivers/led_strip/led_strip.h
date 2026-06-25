#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "led_strip_encoder.h"
#include "esp_log.h"
#include "driver/rmt_tx.h"
#include "freertos/FreeRTOS.h"
#include "os/os.h"
#include "../../config/board_config.h"
#include "sys_log.h"

#define RGB_CHAN_MAX_COUNT 2    // 支持RGB的通道(对应几个PIN)
#define RGB_MAX_COUNT 5 // 支持单个pin下的RGB灯最大数量

#define RMT_LED_STRIP_RESOLUTION_HZ 10000000 // 10MHz resolution, 1 tick = 0.1us (led strip needs a high resolution)
#define WORD_TIME_MS                50  //工作队列循环时间

#define COLOR_BRIG 5 // 颜色亮度

// 如何计算呼吸一整个周期耗时时间
// (((255/COLOR_BRIG)* WORD_TIME_MS) * 颜色变换次数) / colortoggle_speed = 周期时间
// 例子 绿白 呼吸 = (((255/5)* 50) * 2) / 2 = 2550ms 周期时间  也就是一个完整的变换周期

typedef struct rgb_color_s
{
    uint8_t ledChip_index;              // 灯号
    uint8_t red;
    uint8_t green;
    uint8_t blue;               
    uint8_t toggle_flag;        // 翻转标志位
    uint8_t color_cnt;          // 颜色变化次数
    uint8_t colortoggle_speed;  // 颜色变化速度
    uint8_t color_type;         // 颜色类型
    uint8_t rgb_change_flag;    // rgb灯变化标志位
}rgb_color_t;

typedef enum
{
    RGB_COLOR_NONE = 0,
    RGB_COLOR_OFF,
    RGB_COLOR_RAD,
    RGB_COLOR_ORANGE,
    RGB_COLOR_YELLOW,
    RGB_COLOR_GREEN,
    RGB_COLOR_WHITE,
    RGB_COLOR_PURPLE,
    RGB_COLOR_CYAN,
    RGB_COLOR_BLUE,
    RGB_COLOR_WHITE_WHITE,
    RGB_COLOR_GREEN_WHITE,
    RGB_COLOR_GREEN_PURPLE,
    RGB_COLOR_GREEN_WHITE_PURPLE,
}RGB_COLOR;

typedef struct 
{
    rmt_channel_handle_t led_chan;      // 通道
    rmt_encoder_handle_t led_encoder;   // 编码器
    rmt_transmit_config_t tx_config;    // 发送配置

    int8_t led_strip_pixels[RGB_MAX_COUNT * 3]; // rgb数据填充

    // 灯珠变化
    uint16_t rgb_change_cnt_update[RGB_MAX_COUNT];  // 灯珠变化计时
    uint16_t rgb_change_cnt[RGB_MAX_COUNT];         // 灯珠变化周期
    // 翻转灯是否启动
    uint8_t  toggle_enable[RGB_MAX_COUNT];
    // 灯珠颜色
    rgb_color_t expression[RGB_MAX_COUNT];

    // 灯珠数量
    uint8_t ledChip_count;

    // 呼吸灯
    int dir[RGB_MAX_COUNT];
    int color_dir[RGB_MAX_COUNT];
    int color_cnt[RGB_MAX_COUNT];
    int16_t COLOR_SUM[RGB_MAX_COUNT];

    //流水灯 目前只支持单色
    rgb_color_t running_water_corlor;
    uint8_t running_water_enable[RGB_MAX_COUNT];
    uint8_t running_water_start_index;      // 流水灯起始灯号
    uint8_t running_water_end_index;        // 流水灯结束灯号
    uint8_t running_water_count;            // 流水灯数量
    uint8_t running_water_update_index;     // 流水灯当前灯号
    uint8_t running_water_mode;             // 流水灯模式
    uint8_t running_water_stepCount;            // 流水步数

    // 按键闪烁体现
    uint8_t flicker_flag[RGB_MAX_COUNT];        // 闪烁标志位
    rgb_color_t expression_lat[RGB_MAX_COUNT];      // 灯珠旧颜色
    uint16_t rgb_change_cnt_lat[RGB_MAX_COUNT];     // 灯珠变化周期旧
    uint16_t toggle_enable_lat[RGB_MAX_COUNT];      // 翻转灯是否启动旧
}led_strip_t;

/**
 * @brief 灯珠初始化
 */
void led_strip_rgb_init();
/**
 * @brief 设置灯珠颜色
 * 
 * @param led_strip  led接口
 * @param ledChip_index  灯号
 * @param green  绿色
 * @param blue  蓝色
 * @param red  红色
 */
void led_strip_set_rgb_pixel(led_strip_t* led_strip, uint8_t ledChip_index, uint8_t green, uint8_t blue, uint8_t red);
/**
 * @brief 灯珠任务启动
 */
void rgb_led_word_start(void);
/**
 * @brief 灯珠变化任务
 */
void _rgb_led_work(void *arg);
/**
 * @brief 灯珠变化
 * 
 * @param led_strip  led接口
 * @param ledChip_index  灯号
 */
void rgb_change(led_strip_t* led_strip,uint8_t ledChip_index);
/**
 * @brief 更新周期
 * 
 * @param led_strip  led接口
 * @param ledChip_index  灯号
 * @param cyle  周期
 */
void rgb_update_cyle(led_strip_t* led_strip, uint8_t ledChip_index, uint16_t cyle);
/**
 * @brief 顔色选择
 * 
 * @param led_strip  led接口
 * @param ledChip_index  灯号
 * @param color  颜色
 */
void rgb_color_change(led_strip_t* led_strip,uint8_t ledChip_index, uint8_t color);
/**
 * @brief 呼吸灯
 * 
 * @param led_strip  led接口
 * @param ledChip_index  灯号
 */
void breathing_color_change(led_strip_t* led_strip, uint8_t ledChip_index);

/**
 * @brief 流水灯
 */
void runningwater_init(led_strip_t* led_strip, uint8_t statr_index, uint8_t end_index, uint8_t color, uint16_t speed);
void runningwater_stop(led_strip_t* led_strip);
void runningwater_processing(led_strip_t* led_strip, uint8_t ledChip_index);

/******************************外部使用接口*******************************/
void rf_rgb_set_color(uint8_t ledChip_index, uint8_t red, uint8_t green, uint8_t blue);
void rf_rgb_update_cyle(uint8_t ledChip_index, uint16_t cyle);
void rf_rgb_color_change(uint8_t ledChip_index, uint8_t color);
void rf_rgb_Indicator_always_on( uint8_t ledChip_index, uint8_t color);
void rf_rgb_Indicator_light_on( uint8_t ledChip_index, uint8_t color, uint16_t cyle);
void rf_rgb_Indicator_light_off(uint8_t ledChip_index);
void power_rgb_set_color(uint8_t ledChip_index, uint8_t red, uint8_t green, uint8_t blue);
void power_update_cyle(uint8_t ledChip_index, uint16_t cyle);
void power_rgb_color_change(uint8_t ledChip_index, uint8_t color);
void power_rgb_set_brightness(uint8_t brightness);
void power_rgb_set_force_full(bool force_full);
void power_rgb_set_key_active(bool active);
void power_rgb_voltage_display(float voltage);