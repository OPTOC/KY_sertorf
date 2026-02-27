/**
 * @file key_sys.h
 * @brief 按键系统驱动 - 支持多按键、多种事件检测、回调函数
 * @version 1.0
 * @date 2025-01-21
 *
 * @copyright Copyright (c) 2025
 *
 * 功能特性:
 * 1. 支持多个按键复用
 * 2. 支持多种事件: 单击、双击、长按、单击长按、双击长按等
 * 3. 留有GPIO移植接口
 * 4. 长按触发回调(长按时间够时、松手后)
 * 5. 事件触发回调接口
 */

#pragma once

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*============================================================================
 * 按键事件类型定义
 *============================================================================*/

typedef enum {
    KEY_EVENT_NONE = 0,              // 无事件
    KEY_EVENT_PRESS_DOWN,            // 按下事件
    KEY_EVENT_PRESS_UP,              // 松开事件
    KEY_EVENT_SINGLE_CLICK,          // 单击事件
    KEY_EVENT_DOUBLE_CLICK,          // 双击事件
    KEY_EVENT_TRIPLE_CLICK,          // 三击事件
    KEY_EVENT_LONG_PRESS,            // 长按释放事件
    KEY_EVENT_LONG_PRESS_TRIGGER,    // 长按触发事件(时间够时)
    KEY_EVENT_SINGLE_LONG_PRESS,     // 单击后长按事件
    KEY_EVENT_DOUBLE_LONG_PRESS,     // 双击后长按事件
    KEY_EVENT_CONTINUOUS_PRESS,      // 连续按压事件
} key_event_t;

/*============================================================================
 * 按键配置参数
 *============================================================================*/

// 按键系统配置参数结构体
typedef struct {
    uint32_t debounce_ticks;         // 去抖时间(扫描周期数)
    uint32_t short_press_ticks;      // 短按时间阈值(扫描周期数)
    uint32_t long_press_ticks;       // 长按时间阈值(扫描周期数)
    uint32_t double_click_window;    // 双击间隔窗口(扫描周期数)
    uint32_t scan_interval_ms;       // 扫描间隔时间(毫秒)
} key_config_t;

// 默认配置参数
#define KEY_DEBOUNCE_TICKS_DEFAULT      3       // 30ms去抖
#define KEY_SHORT_PRESS_TICKS_DEFAULT   5       // 50ms短按
#define KEY_LONG_PRESS_TICKS_DEFAULT    600     // 6000ms长按
#define KEY_DOUBLE_CLICK_WINDOW_DEFAULT 40      // 400ms双击窗口(必须大于长按阈值，才能支持"单击长按"等组合事件)
#define KEY_SCAN_INTERVAL_MS_DEFAULT    10      // 10ms扫描周期

// 最大支持的按键数量
#define KEY_MAX_NUM                     8

/*============================================================================
 * 回调函数类型定义
 *============================================================================*/

/**
 * @brief 通用按键事件回调函数
 * @param key_id 按键ID(用户注册时指定的ID)
 * @param event 按键事件类型
 * @param user_data 用户自定义数据
 */
typedef void (*key_event_callback_t)(uint8_t key_id, key_event_t event, void *user_data);

typedef void (*key_press_trigger_callback_t)(uint8_t key_id, void *user_data);
/**
 * @brief 长按触发回调函数(长按时间达到阈值时触发)
 * @param key_id 按键ID
 * @param user_data 用户自定义数据
 */
typedef void (*key_long_press_trigger_callback_t)(uint8_t key_id, void *user_data);

/**
 * @brief 长按释放回调函数(长按松开后触发)
 * @param key_id 按键ID
 * @param press_duration 按压持续时间(毫秒)
 * @param user_data 用户自定义数据
 */
typedef void (*key_long_press_release_callback_t)(uint8_t key_id, uint32_t press_duration, void *user_data);

/*============================================================================
 * GPIO移植接口定义
 *============================================================================*/

/**
 * @brief GPIO读取函数指针类型
 * @param user_data 用户自定义数据(可传递GPIO编号等)
 * @return true=按键按下, false=按键释放
 */
typedef bool (*key_gpio_read_func_t)(void *user_data);

/**
 * @brief GPIO初始化函数指针类型
 * @param user_data 用户自定义数据
 * @return 0=成功, <0=失败
 */
typedef int (*key_gpio_init_func_t)(void *user_data);

/**
 * @brief GPIO去初始化函数指针类型
 * @param user_data 用户自定义数据
 */
typedef void (*key_gpio_deinit_func_t)(void *user_data);

/*============================================================================
 * 按键对象结构体
 *============================================================================*/

/**
 * @brief 按键实例结构体
 */
typedef struct {
    // GPIO接口函数
    key_gpio_read_func_t gpio_read;       // GPIO读取函数
    key_gpio_init_func_t gpio_init;       // GPIO初始化函数(可选)
    key_gpio_deinit_func_t gpio_deinit;   // GPIO去初始化函数(可选)
    void *gpio_user_data;                 // GPIO函数用户数据

    // 回调函数
    key_event_callback_t event_callback;  // 事件回调函数
    key_press_trigger_callback_t      press_trigger_cb;  // 按压触发回调
    key_long_press_trigger_callback_t long_press_trigger_cb;  // 长按触发回调
    key_long_press_release_callback_t long_press_release_cb;  // 长按释放回调
    void *callback_user_data;             // 回调函数用户数据

    // 按键标识
    uint8_t key_id;                       // 按键ID(用户自定义)

    // 内部状态变量(用户无需关心)
    uint8_t stable_state;                 // 去抖后稳定状态
    uint8_t debounce_cnt;                 // 去抖计数器
    uint32_t press_cnt;                   // 按压持续时间计数器
    uint32_t release_cnt;                 // 释放间隔时间计数器
    uint8_t click_count;                  // 短按计数器
    uint8_t state;                        // 状态机状态
    bool is_long_pressed;                 // 是否已触发长按
    bool is_enabled;                      // 按键是否启用
    bool is_press_triggered_flag;                 // 是否已触发按压事件(用于连续按压事件)
} key_instance_t;

/*============================================================================
 * 按键系统全局配置结构体
 *============================================================================*/

/**
 * @brief 按键系统控制结构体
 */
typedef struct {
    key_instance_t *keys[KEY_MAX_NUM];    // 按键实例指针数组
    uint8_t key_count;                    // 已注册按键数量
    key_config_t config;                  // 按键系统配置
    bool is_running;                      // 系统是否运行
    void *thread_handle;                  // 扫描线程句柄
} key_system_t;

/*============================================================================
 * API函数声明
 *============================================================================*/

/**
 * @brief 初始化按键系统
 * @param config 按键系统配置指针(NULL使用默认配置)
 * @return 0=成功, <0=失败
 *
 * @note 此函数初始化按键系统,但不会启动扫描线程
 */
int key_system_init(const key_config_t *config);

/**
 * @brief 启动按键系统
 * @return 0=成功, <0=失败
 *
 * @note 启动按键扫描线程
 */
int key_system_start(void);

/**
 * @brief 停止按键系统
 * @return 0=成功, <0=失败
 */
int key_system_stop(void);

/**
 * @brief 反初始化按键系统
 * @return 0=成功, <0=失败
 */
int key_system_deinit(void);

/**
 * @brief 注册一个按键
 * @param key 按键实例指针
 * @return 0=成功, <0=失败
 *
 * @note 在系统启动前调用此函数注册按键
 */
int key_register(key_instance_t *key);

/**
 * @brief 注销一个按键
 * @param key_id 按键ID
 * @return 0=成功, <0=失败
 */
int key_unregister(uint8_t key_id);

/**
 * @brief 启用指定按键
 * @param key_id 按键ID
 * @return 0=成功, <0=失败
 */
int key_enable(uint8_t key_id);

/**
 * @brief 禁用指定按键
 * @param key_id 按键ID
 * @return 0=成功, <0=失败
 */
int key_disable(uint8_t key_id);

/**
 * @brief 设置按键系统配置
 * @param config 配置参数指针
 * @return 0=成功, <0=失败
 */
int key_system_set_config(const key_config_t *config);

/**
 * @brief 获取按键系统配置
 * @param config 配置参数指针(用于保存当前配置)
 * @return 0=成功, <0=失败
 */
int key_system_get_config(key_config_t *config);

/**
 * @brief 设置按键事件回调函数
 * @param key_id 按键ID
 * @param callback 回调函数指针
 * @param user_data 用户自定义数据
 * @return 0=成功, <0=失败
 */
int key_set_event_callback(uint8_t key_id, key_event_callback_t callback, void *user_data);

int key_set_press_trigger_callback(uint8_t key_id, key_long_press_trigger_callback_t callback, void *user_data);
/**
 * @brief 设置按键长按触发回调函数
 * @param key_id 按键ID
 * @param callback 回调函数指针
 * @param user_data 用户自定义数据
 * @return 0=成功, <0=失败
 */
int key_set_long_press_trigger_callback(uint8_t key_id, key_long_press_trigger_callback_t callback, void *user_data);

/**
 * @brief 设置按键长按释放回调函数
 * @param key_id 按键ID
 * @param callback 回调函数指针
 * @param user_data 用户自定义数据
 * @return 0=成功, <0=失败
 */
int key_set_long_press_release_callback(uint8_t key_id, key_long_press_release_callback_t callback, void *user_data);

/**
 * @brief 手动触发一次按键扫描(用于非线程模式)
 * @note 如果不使用线程模式,可以在定时器中周期调用此函数
 */
void key_system_scan(void);

/**
 * @brief 获取按键事件名称字符串
 * @param event 按键事件
 * @return 事件名称字符串
 */
const char* key_event_to_string(key_event_t event);

void key_instance_declare(key_instance_t* key,
                          uint8_t _key_id,
                          key_gpio_read_func_t _gpio_read,
                          key_gpio_init_func_t _gpio_init,
                          key_gpio_deinit_func_t _gpio_deinit,
                          void* _gpio_data);
/*============================================================================
 * 宏定义辅助函数 该方法会如果在局部中生成，会导致变量被销毁
 *============================================================================*/

/**
 * @brief 初始化按键实例结构体(静态初始化)
 */
#define KEY_INSTANCE_INIT(_key_id, _gpio_read, _gpio_init, _gpio_deinit, _gpio_data) \
    {                                                                                   \
        .gpio_read = (_gpio_read),                                                      \
        .gpio_init = (_gpio_init),                                                      \
        .gpio_deinit = (_gpio_deinit),                                                  \
        .gpio_user_data = (_gpio_data),                                                 \
        .event_callback = NULL,                                                         \
        .long_press_trigger_cb = NULL,                                                  \
        .long_press_release_cb = NULL,                                                  \
        .callback_user_data = NULL,                                                     \
        .key_id = (_key_id),                                                            \
        .stable_state = 0,                                                              \
        .debounce_cnt = 0,                                                              \
        .press_cnt = 0,                                                                 \
        .release_cnt = 0,                                                               \
        .click_count = 0,                                                               \
        .state = 0,                                                                     \
        .is_long_pressed = false,                                                       \
        .is_enabled = true,                                                             \
    }

/**
 * @brief 声明并初始化一个按键实例
 */
#define KEY_INSTANCE_DECLARE(_name, _key_id, _gpio_read, _gpio_init, _gpio_deinit, _gpio_data) \
    key_instance_t _name = KEY_INSTANCE_INIT(_key_id, _gpio_read, _gpio_init, _gpio_deinit, _gpio_data)

#ifdef __cplusplus
}
#endif

