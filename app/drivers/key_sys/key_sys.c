/**
 * @file key_sys.c
 * @brief 按键系统驱动实现 - 支持多按键、多种事件检测、回调函数
 * @version 1.0
 * @date 2025-01-21
 *
 * @copyright Copyright (c) 2025
 */

#include "key_sys.h"
#include <string.h>

/*============================================================================
 * 内部宏定义
 *============================================================================*/

// 按键状态机状态定义
typedef enum {
    KEY_STATE_IDLE = 0,              // 空闲状态
    KEY_STATE_DEBOUNCE_PRESS,        // 按下去抖
    KEY_STATE_CONFIRM_PRESS,         // 确认按下(在此状态判断长按)
    KEY_STATE_DEBOUNCE_RELEASE,      // 释放去抖
    KEY_STATE_LONG_PRESSING,         // 长按中
    KEY_STATE_WAIT_NEXT_CLICK,       // 等待下一次点击(双击检测窗口)
} key_state_t;

/*============================================================================
 * 全局变量
 *============================================================================*/

// 按键系统全局实例
static key_system_t g_key_system = {0};

/*============================================================================
 * 内部函数声明
 *============================================================================*/

/**
 * @brief 查找按键实例
 * @param key_id 按键ID
 * @return 按键实例指针,未找到返回NULL
 */
static key_instance_t* key_find_instance(uint8_t key_id);

/**
 * @brief 按键去抖处理
 * @param key 按键实例指针
 * @param current_state 当前GPIO读取的状态
 */
// static void key_debounce_process(key_instance_t *key, bool current_state);

/**
 * @brief 按键状态机处理
 * @param key 按键实例指针
 */
static void key_state_machine_process(key_instance_t *key);

/**
 * @brief 触发按键事件回调
 * @param key 按键实例指针
 * @param event 事件类型
 */
static void key_trigger_event(key_instance_t *key, key_event_t event);

/**
 * @brief 触发长按触发回调
 * @param key 按键实例指针
 */
static void key_trigger_long_press_trigger(key_instance_t *key);

/**
 * @brief 触发长按释放回调
 * @param key 按键实例指针
 * @param press_duration 按压持续时间
 */
static void key_trigger_long_press_release(key_instance_t *key, uint32_t press_duration);

/*============================================================================
 * 内部函数实现
 *============================================================================*/

static key_instance_t* key_find_instance(uint8_t key_id)
{
    for (uint8_t i = 0; i < g_key_system.key_count; i++) {
        if (g_key_system.keys[i] != NULL && g_key_system.keys[i]->key_id == key_id) {
            return g_key_system.keys[i];
        }
    }
    return NULL;
}

static void key_trigger_event(key_instance_t *key, key_event_t event)
{
    if (key != NULL && key->event_callback != NULL) {
        if(event >= KEY_EVENT_SINGLE_CLICK) {
            key->is_press_triggered_flag = false; // 标记按压触发已执行
        }
        key->event_callback(key->key_id, event, key->callback_user_data);
    }
}
static void key_trigger_press_trigger(key_instance_t *key)
{
    if (key != NULL && key->press_trigger_cb != NULL && key->is_press_triggered_flag != true) {
        key->is_press_triggered_flag = true; // 标记按压触发已执行
        key->press_trigger_cb(key->key_id, key->callback_user_data);
    }
}
static void key_trigger_long_press_trigger(key_instance_t *key)
{
    if (key != NULL && key->long_press_trigger_cb != NULL) {
        key->long_press_trigger_cb(key->key_id, key->callback_user_data);
    }
}

static void key_trigger_long_press_release(key_instance_t *key, uint32_t press_duration)
{
    if (key != NULL && key->long_press_release_cb != NULL) {
        key->long_press_release_cb(key->key_id, press_duration, key->callback_user_data);
    }
}

static void key_state_machine_process(key_instance_t *key)
{
    bool gpio_state = false;
    uint32_t press_time_ms = 0;

    // 读取GPIO状态
    if (key->gpio_read != NULL) {
        gpio_state = key->gpio_read(key->gpio_user_data);
    } else {
        return; // 未配置GPIO读取函数,直接返回
    }

    // 状态机处理
    switch (key->state) {
        case KEY_STATE_IDLE:
            if (gpio_state) { // 检测到按下
                key->state = KEY_STATE_DEBOUNCE_PRESS;
                key->debounce_cnt = 0;
                key->press_cnt = 0;
                key_trigger_press_trigger(key); // 触发按压触发回调(可选)
            }
            break;

        case KEY_STATE_DEBOUNCE_PRESS:
            if (gpio_state) {
                key->debounce_cnt++;
                if (key->debounce_cnt >= g_key_system.config.debounce_ticks) {
                    // 去抖完成,确认按下
                    key->stable_state = 1;
                    key->state = KEY_STATE_CONFIRM_PRESS;
                    key->debounce_cnt = 0;
                    key_trigger_event(key, KEY_EVENT_PRESS_DOWN);
                }
            } else {
                // 抖动,返回空闲状态
                key->state = KEY_STATE_IDLE;
                key->debounce_cnt = 0;
            }
            break;

        case KEY_STATE_CONFIRM_PRESS:
            key->press_cnt++;
            
            if(key->press_cnt >= g_key_system.config.long_press_ticks)
            {
                key_trigger_long_press_trigger(key);
            }
            // 检测是否达到长按阈值
            if (key->press_cnt >= g_key_system.config.long_press_ticks && !gpio_state) {
                // 触发长按事件
                key->is_long_pressed = true;
                key->state = KEY_STATE_LONG_PRESSING;
                key_trigger_event(key, KEY_EVENT_LONG_PRESS_TRIGGER);
                

                // 根据之前的点击次数判断组合事件
                if (key->click_count == 0) {
                    key_trigger_event(key, KEY_EVENT_LONG_PRESS); // 直接长按
                } else if (key->click_count == 1) {
                    key_trigger_event(key, KEY_EVENT_SINGLE_LONG_PRESS); // 单击后长按
                } else if (key->click_count >= 2) {
                    key_trigger_event(key, KEY_EVENT_DOUBLE_LONG_PRESS); // 双击后长按
                }
            }

            // 等待释放(在长按阈值之前释放视为短按)
            if (!gpio_state && key->press_cnt < g_key_system.config.long_press_ticks) {
                key->state = KEY_STATE_DEBOUNCE_RELEASE;
                key->debounce_cnt = 0;
            } else if (!gpio_state) {
                // 长按后释放
                key->state = KEY_STATE_DEBOUNCE_RELEASE;
                key->debounce_cnt = 0;
            }
            break;

        case KEY_STATE_LONG_PRESSING:
            key->press_cnt++;

            // 继续长按状态,等待释放
            if (!gpio_state) {
                // 长按释放,准备去抖
                key->state = KEY_STATE_DEBOUNCE_RELEASE;
                key->debounce_cnt = 0;
            }
            break;

        case KEY_STATE_DEBOUNCE_RELEASE:
            if (!gpio_state) {
                key->debounce_cnt++;
                if (key->debounce_cnt >= g_key_system.config.debounce_ticks) {
                    // 去抖完成,确认释放
                    key->stable_state = 0;

                    // 计算按压时间
                    press_time_ms = key->press_cnt * g_key_system.config.scan_interval_ms;

                    if (key->is_long_pressed) {
                        key_trigger_long_press_release(key, press_time_ms);
                        // 长按释放
                        key_trigger_event(key, KEY_EVENT_PRESS_UP);

                        // 长按事件已处理,重置所有状态
                        key->state = KEY_STATE_IDLE;
                        key->press_cnt = 0;
                        key->release_cnt = 0;
                        key->click_count = 0;
                        key->is_long_pressed = false;
                    } else {
                        // 短按释放,增加点击计数
                        key->click_count++;
                        key_trigger_event(key, KEY_EVENT_PRESS_UP);
                        key->state = KEY_STATE_WAIT_NEXT_CLICK;
                        key->release_cnt = 0;
                    }

                    key->debounce_cnt = 0;
                }
            } else {
                // 抖动,返回之前状态
                key->state = key->is_long_pressed ? KEY_STATE_LONG_PRESSING : KEY_STATE_CONFIRM_PRESS;
                key->debounce_cnt = 0;
            }
            break;

        case KEY_STATE_WAIT_NEXT_CLICK:
            key->release_cnt++;

            // 检查双击窗口是否超时
            if (key->release_cnt >= g_key_system.config.double_click_window) {
                // 双击窗口超时,根据点击次数触发最终事件
                if (key->click_count == 1) {
                    key_trigger_event(key, KEY_EVENT_SINGLE_CLICK);
                } else if (key->click_count == 2) {
                    key_trigger_event(key, KEY_EVENT_DOUBLE_CLICK);
                } else if (key->click_count >= 3) {
                    key_trigger_event(key, KEY_EVENT_TRIPLE_CLICK);
                }

                // 重置所有状态,准备下次按键
                key->state = KEY_STATE_IDLE;
                key->press_cnt = 0;
                key->release_cnt = 0;
                key->click_count = 0;
                key->is_long_pressed = false;
            } else {
                // 继续等待,检查是否有新的按下
                if (gpio_state) {
                    // 在双击窗口内再次按下,继续累积点击次数
                    key->state = KEY_STATE_DEBOUNCE_PRESS;
                    key->debounce_cnt = 0;
                    key->press_cnt = 0;
                }
            }
            break;

        default:
            key->state = KEY_STATE_IDLE;
            break;
    }
}

/*============================================================================
 * API函数实现
 *============================================================================*/

int key_system_init(const key_config_t *config)
{
    // 检查是否已经初始化
    if (g_key_system.is_running) {
        return -1;
    }

    // 清零结构体
    memset(&g_key_system, 0, sizeof(key_system_t));

    // 设置配置参数
    if (config != NULL) {
        memcpy(&g_key_system.config, config, sizeof(key_config_t));
    } else {
        // 使用默认配置
        g_key_system.config.debounce_ticks = KEY_DEBOUNCE_TICKS_DEFAULT;
        g_key_system.config.short_press_ticks = KEY_SHORT_PRESS_TICKS_DEFAULT;
        g_key_system.config.long_press_ticks = KEY_LONG_PRESS_TICKS_DEFAULT;
        g_key_system.config.double_click_window = KEY_DOUBLE_CLICK_WINDOW_DEFAULT;
        g_key_system.config.scan_interval_ms = KEY_SCAN_INTERVAL_MS_DEFAULT;
    }

    return 0;
}

int key_system_start(void)
{
    if (g_key_system.is_running) {
        return -1; // 已经在运行
    }

    g_key_system.is_running = true;

    // 初始化所有已注册按键的GPIO
    for (uint8_t i = 0; i < g_key_system.key_count; i++) {
        key_instance_t *key = g_key_system.keys[i];
        if (key != NULL && key->gpio_init != NULL) {
            key->gpio_init(key->gpio_user_data);
        }
    }

    return 0;
}

int key_system_stop(void)
{
    if (!g_key_system.is_running) {
        return -1; // 未运行
    }

    g_key_system.is_running = false;

    return 0;
}

int key_system_deinit(void)
{
    // 停止系统
    key_system_stop();

    // 去初始化所有按键的GPIO
    for (uint8_t i = 0; i < g_key_system.key_count; i++) {
        key_instance_t *key = g_key_system.keys[i];
        if (key != NULL && key->gpio_deinit != NULL) {
            key->gpio_deinit(key->gpio_user_data);
        }
    }

    // 清零结构体
    memset(&g_key_system, 0, sizeof(key_system_t));

    return 0;
}

void key_instance_declare(key_instance_t* key,
                          uint8_t _key_id,
                          key_gpio_read_func_t _gpio_read,
                          key_gpio_init_func_t _gpio_init,
                          key_gpio_deinit_func_t _gpio_deinit,
                          void* _gpio_data)
{
    key->key_id = _key_id;
    key->gpio_read = _gpio_read;
    key->gpio_init = _gpio_init;
    key->gpio_deinit = _gpio_deinit;
    key->gpio_user_data = _gpio_data;
    
    key->event_callback = NULL;
    key->long_press_trigger_cb = NULL;
    key->long_press_release_cb = NULL;
    key->callback_user_data = NULL;
    key->stable_state = 0;
    key->debounce_cnt = 0;
    key->press_cnt = 0;
    key->release_cnt = 0;
    key->click_count = 0;
    key->state = 0;
    key->is_long_pressed = false;
    key->is_enabled = true;
}
int key_register(key_instance_t *key)
{
    if (key == NULL) {
        return -1;
    }

    if (g_key_system.key_count >= KEY_MAX_NUM) {
        return -2; // 超过最大按键数量
    }

    // 检查是否已存在相同ID的按键
    if (key_find_instance(key->key_id) != NULL) {
        return -3; // 按键ID已存在
    }

    // 添加到按键数组
    g_key_system.keys[g_key_system.key_count++] = key;

    return 0;
}

int key_unregister(uint8_t key_id)
{
    key_instance_t *key = key_find_instance(key_id);
    if (key == NULL) {
        return -1; // 未找到按键
    }

    // 从数组中移除
    for (uint8_t i = 0; i < g_key_system.key_count; i++) {
        if (g_key_system.keys[i] != NULL && g_key_system.keys[i]->key_id == key_id) {
            // 将后面的按键前移
            for (uint8_t j = i; j < g_key_system.key_count - 1; j++) {
                g_key_system.keys[j] = g_key_system.keys[j + 1];
            }
            g_key_system.keys[g_key_system.key_count - 1] = NULL;
            g_key_system.key_count--;
            break;
        }
    }

    return 0;
}

int key_enable(uint8_t key_id)
{
    key_instance_t *key = key_find_instance(key_id);
    if (key == NULL) {
        return -1; // 未找到按键
    }

    key->is_enabled = true;
    return 0;
}

int key_disable(uint8_t key_id)
{
    key_instance_t *key = key_find_instance(key_id);
    if (key == NULL) {
        return -1; // 未找到按键
    }

    key->is_enabled = false;
    return 0;
}

int key_system_set_config(const key_config_t *config)
{
    if (config == NULL) {
        return -1;
    }

    memcpy(&g_key_system.config, config, sizeof(key_config_t));
    return 0;
}

int key_system_get_config(key_config_t *config)
{
    if (config == NULL) {
        return -1;
    }

    memcpy(config, &g_key_system.config, sizeof(key_config_t));
    return 0;
}

int key_set_event_callback(uint8_t key_id, key_event_callback_t callback, void *user_data)
{
    key_instance_t *key = key_find_instance(key_id);
    if (key == NULL) {
        return -1; // 未找到按键
    }

    key->event_callback = callback;
    if (user_data != NULL) {
        key->callback_user_data = user_data;
    }

    return 0;
}
int key_set_press_trigger_callback(uint8_t key_id, key_long_press_trigger_callback_t callback, void *user_data)
{
    key_instance_t *key = key_find_instance(key_id);
    if (key == NULL) {
        return -1; // 未找到按键
    }

    key->press_trigger_cb = callback;
    if (user_data != NULL) {
        key->callback_user_data = user_data;
    }

    return 0;
}

int key_set_long_press_trigger_callback(uint8_t key_id, key_long_press_trigger_callback_t callback, void *user_data)
{
    key_instance_t *key = key_find_instance(key_id);
    if (key == NULL) {
        return -1; // 未找到按键
    }

    key->long_press_trigger_cb = callback;
    if (user_data != NULL) {
        key->callback_user_data = user_data;
    }

    return 0;
}

int key_set_long_press_release_callback(uint8_t key_id, key_long_press_release_callback_t callback, void *user_data)
{
    key_instance_t *key = key_find_instance(key_id);
    if (key == NULL) {
        return -1; // 未找到按键
    }

    key->long_press_release_cb = callback;
    if (user_data != NULL) {
        key->callback_user_data = user_data;
    }

    return 0;
}

void key_system_scan(void)
{
    if (!g_key_system.is_running) {
        return;
    }

    // 扫描所有已注册的按键
    for (uint8_t i = 0; i < g_key_system.key_count; i++) {
        key_instance_t *key = g_key_system.keys[i];
        if (key != NULL && key->is_enabled) {
            key_state_machine_process(key);
        }
    }
}

const char* key_event_to_string(key_event_t event)
{
    switch (event) {
        case KEY_EVENT_NONE:               return "NONE";
        case KEY_EVENT_PRESS_DOWN:         return "PRESS_DOWN";
        case KEY_EVENT_PRESS_UP:           return "PRESS_UP";
        case KEY_EVENT_SINGLE_CLICK:       return "SINGLE_CLICK";
        case KEY_EVENT_DOUBLE_CLICK:       return "DOUBLE_CLICK";
        case KEY_EVENT_TRIPLE_CLICK:       return "TRIPLE_CLICK";
        case KEY_EVENT_LONG_PRESS:         return "LONG_PRESS";
        case KEY_EVENT_LONG_PRESS_TRIGGER: return "LONG_PRESS_TRIGGER";
        case KEY_EVENT_SINGLE_LONG_PRESS:  return "SINGLE_LONG_PRESS";
        case KEY_EVENT_DOUBLE_LONG_PRESS:  return "DOUBLE_LONG_PRESS";
        case KEY_EVENT_CONTINUOUS_PRESS:   return "CONTINUOUS_PRESS";
        default:                           return "UNKNOWN";
    }
}

