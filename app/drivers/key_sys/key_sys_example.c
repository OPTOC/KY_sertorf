/**
 * @file key_sys_example.c
 * @brief 按键系统使用示例
 * @note 此文件展示如何使用按键系统,实际使用时请根据你的硬件平台修改GPIO操作函数
 */

#include "key_sys.h"
#include <stdio.h>

/*============================================================================
 * 平台相关GPIO操作实现(示例使用ESP32,请根据实际平台修改)
 *============================================================================*/

/**
 * @brief GPIO用户数据结构体示例
 */
typedef struct {
    uint8_t gpio_num;        // GPIO编号
    bool active_level;       // 激活电平(true=高电平触发, false=低电平触发)
} gpio_user_data_t;

static key_instance_t key1;
static key_instance_t key2;
/**
 * @brief GPIO初始化函数示例
 * @param user_data 用户数据指针
 * @return 0=成功, <0=失败
 */
int gpio_key_init(void *user_data)
{
    gpio_user_data_t *gpio_data = (gpio_user_data_t *)user_data;

    // TODO: 根据你的平台实现GPIO初始化
    // ESP32示例:
    // gpio_config_t io_conf = {0};
    // io_conf.intr_type = GPIO_INTR_DISABLE;
    // io_conf.mode = GPIO_MODE_INPUT;
    // io_conf.pin_bit_mask = (1ULL << gpio_data->gpio_num);
    // io_conf.pull_down_en = gpio_data->active_level ? GPIO_PULLDOWN_DISABLE : GPIO_PULLDOWN_ENABLE;
    // io_conf.pull_up_en = gpio_data->active_level ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
    // gpio_config(&io_conf);

    printf("GPIO %d initialized as input (active level: %s)\n",
           gpio_data->gpio_num,
           gpio_data->active_level ? "HIGH" : "LOW");

    return 0;
}

/**
 * @brief GPIO去初始化函数示例
 * @param user_data 用户数据指针
 */
void gpio_key_deinit(void *user_data)
{
    gpio_user_data_t *gpio_data = (gpio_user_data_t *)user_data;

    // TODO: 根据你的平台实现GPIO去初始化
    printf("GPIO %d deinitialized\n", gpio_data->gpio_num);
}

/**
 * @brief GPIO读取函数示例
 * @param user_data 用户数据指针
 * @return true=按键按下, false=按键释放
 */
bool gpio_key_read(void *user_data)
{
    gpio_user_data_t *gpio_data = (gpio_user_data_t *)user_data;

    // TODO: 根据你的平台实现GPIO读取
    // ESP32示例:
    // int level = gpio_get_level(gpio_data->gpio_num);
    // return gpio_data->active_level ? (level == 1) : (level == 0);

    // 这里返回模拟状态,实际使用时请删除
    static bool simulate_state = false;
    return simulate_state;
}

/*============================================================================
 * 按键回调函数示例
 *============================================================================*/

/**
 * @brief 通用按键事件回调函数示例
 * @param key_id 按键ID
 * @param event 按键事件类型
 * @param user_data 用户自定义数据
 */
void key_event_callback(uint8_t key_id, key_event_t event, void *user_data)
{
    printf("[Key %d] Event: %s\n", key_id, key_event_to_string(event));

    // 根据不同事件执行相应操作
    switch (event) {
        case KEY_EVENT_SINGLE_CLICK:
            printf("  -> Single click action!\n");
            // TODO: 添加单击处理逻辑
            break;

        case KEY_EVENT_DOUBLE_CLICK:
            printf("  -> Double click action!\n");
            // TODO: 添加双击处理逻辑
            break;

        case KEY_EVENT_LONG_PRESS:
            printf("  -> Long press released action!\n");
            // TODO: 添加长按释放处理逻辑
            break;

        default:
            break;
    }
}

/**
 * @brief 长按触发回调函数示例(长按时间够时触发)
 * @param key_id 按键ID
 * @param user_data 用户自定义数据
 */
void key_long_press_trigger_callback(uint8_t key_id, void *user_data)
{
    printf("[Key %d] Long press triggered!\n", key_id);
    printf("  -> Can show long press indicator here (vibrate, LED, etc.)\n");

    // TODO: 添加长按触发时的处理逻辑
    // 例如: 开启震动、点亮LED、播放声音等提示
}

/**
 * @brief 长按释放回调函数示例
 * @param key_id 按键ID
 * @param press_duration 按压持续时间(毫秒)
 * @param user_data 用户自定义数据
 */
void key_long_press_release_callback(uint8_t key_id, uint32_t press_duration, void *user_data)
{
    printf("[Key %d] Long press released after %u ms\n", key_id, press_duration);

    // TODO: 添加长按释放时的处理逻辑
    // 例如: 根据按压持续时间执行不同操作
}

/*============================================================================
 * 使用示例
 *============================================================================*/

/**
 * @brief 按键系统使用示例
 */
void key_system_example(void)
{
    int ret;

    // 1. 定义GPIO用户数据
    static gpio_user_data_t key1_gpio_data = {
        .gpio_num = 0,           // GPIO 0
        .active_level = false    // 低电平触发
    };

    static gpio_user_data_t key2_gpio_data = {
        .gpio_num = 2,           // GPIO 2
        .active_level = false    // 低电平触发
    };

    // 2. 定义按键实例(使用宏定义简化初始化) 
    // KEY_INSTANCE_DECLARE(key1, 1, gpio_key_read, gpio_key_init, gpio_key_deinit, &key1_gpio_data); // 这种初始化方式只局部有效
    // KEY_INSTANCE_DECLARE(key2, 2, gpio_key_read, gpio_key_init, gpio_key_deinit, &key2_gpio_data);
    key_instance_declare(&key1, 1, gpio_key_read, gpio_key_init, gpio_key_deinit, &key1_gpio_data);
    key_instance_declare(&key2, 2, gpio_key_read, gpio_key_init, gpio_key_deinit, &key2_gpio_data);
    // 3. 初始化按键系统(使用默认配置)
    ret = key_system_init(NULL);
    if (ret != 0) {
        printf("Failed to initialize key system!\n");
        return;
    }

    // 或者使用自定义配置
    // key_config_t custom_config = {
    //     .debounce_ticks = 5,           // 50ms去抖
    //     .short_press_ticks = 10,       // 100ms短按
    //     .long_press_ticks = 200,       // 2000ms长按
    //     .double_click_window = 40,     // 400ms双击窗口
    //     .scan_interval_ms = 10         // 10ms扫描周期
    // };
    // key_system_init(&custom_config);

    // 4. 注册按键
    ret = key_register(&key1);
    if (ret != 0) {
        printf("Failed to register key1!\n");
    }

    ret = key_register(&key2);
    if (ret != 0) {
        printf("Failed to register key2!\n");
    }

    // 5. 设置回调函数
    key_set_event_callback(1, key_event_callback, NULL);
    key_set_long_press_trigger_callback(1, key_long_press_trigger_callback, NULL);
    key_set_long_press_release_callback(1, key_long_press_release_callback, NULL);

    key_set_event_callback(2, key_event_callback, NULL);
    key_set_long_press_trigger_callback(2, key_long_press_trigger_callback, NULL);
    key_set_long_press_release_callback(2, key_long_press_release_callback, NULL);

    // 6. 启动按键系统
    ret = key_system_start();
    if (ret != 0) {
        printf("Failed to start key system!\n");
        return;
    }

    printf("Key system started successfully!\n");

    // 7. 在主循环或定时器中周期调用扫描函数
    // 方式1: 在定时器中断中调用
    //     void timer_handler(void) {
    //         key_system_scan();
    //     }

    // 方式2: 在主循环中调用
    //     while(1) {
    //         key_system_scan();
    //         // 其他任务...
    //         delay_ms(10);  // 延时10ms,与scan_interval_ms保持一致
    //     }

    // 注意: 如果使用线程模式,可以创建一个扫描线程
    //     void key_scan_thread(void *arg) {
    //         while(g_key_system.is_running) {
    //             key_system_scan();
    //             delay_ms(g_key_system.config.scan_interval_ms);
    //         }
    //     }
}

/*============================================================================
 * 高级使用示例
 *============================================================================*/

/**
 * @brief 高级使用示例:动态配置和运行时控制
 */
void key_system_advanced_example(void)
{
    // ... (前面的初始化步骤同上)

    // 1. 运行时修改配置
    key_config_t new_config;
    key_system_get_config(&new_config);
    new_config.long_press_ticks = 150;  // 修改长按阈值为1500ms
    key_system_set_config(&new_config);

    // 2. 动态禁用/启用按键
    key_disable(1);  // 禁用按键1
    // ... 一些操作后 ...
    key_enable(1);   // 重新启用按键1

    // 3. 运行时修改回调函数
    key_set_event_callback(1, key_event_callback, NULL);

    // 4. 注销按键
    key_unregister(2);  // 注销按键2

    // 5. 停止和反初始化系统
    key_system_stop();
    key_system_deinit();
}
