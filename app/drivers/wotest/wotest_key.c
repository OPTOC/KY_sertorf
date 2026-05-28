
#include "key_sys.h"
#include "wotest_key.h"
#include "../pin_io/pin_io.h"
#include "sys_log.h"
#include "os/os.h"
#include "../../config/board_config.h"
#include "../led_strip/led_strip.h"
#include "wotest_factory.h"
uint8_t key_flag = 1;
// 按键触发工厂测试模式标志
static bool s_key_factory_trigger_mode = true; // 默认开启
// 按键触发已执行标志（防止按下期间重复触发）
static bool s_key_trigger_executed = false;
// 创建按键类
static key_instance_t key1;
// 需要设置的回调函数
static int gpio_key_init(void *user_data)
{
    pin_cfg_input((cfg_board_pin_io_t *)user_data);
    SYS_LOG_INF("GPIO Key initialized %d %d.\n",
           ((cfg_board_pin_io_t *)user_data)->pin,
           ((cfg_board_pin_io_t *)user_data)->en_lev);
    return 0;
}
static void gpio_key_deinit(void *user_data)
{
    // 设置为高阻态
    gpio_to_high_z((cfg_board_pin_io_t *)user_data);

}
static bool gpio_key_read(void *user_data)
{
    uint8_t state = pin_get_valid((cfg_board_pin_io_t *)user_data);
    return state;
}

static void key_event_callback(uint8_t key_id, key_event_t event, void *user_data)
{
    SYS_LOG_INF("[Key %d] Event: %s\n", key_id, key_event_to_string(event));

    // 关闭按键指示灯
    if(event >= KEY_EVENT_SINGLE_CLICK ){

    }
    // 根据不同事件执行相应操作
    switch (event) {
        case KEY_EVENT_PRESS_DOWN:
            SYS_LOG_INF("  -> Press down action!\n");
            pin_set_valid(&g_cfg_board->fc_boot, 1);
            break;
        case KEY_EVENT_PRESS_UP:
            SYS_LOG_INF("  -> Press up action!\n");
            pin_set_valid(&g_cfg_board->fc_boot, 0);
            break;
        case KEY_EVENT_SINGLE_CLICK:
            SYS_LOG_INF("  -> Single click action!\n");
            break;

        case KEY_EVENT_DOUBLE_CLICK:
            SYS_LOG_INF("  -> Double click action!\n");
            break;

        case KEY_EVENT_LONG_PRESS:
            SYS_LOG_INF("  -> Long press released action!\n");
            break;

        default:
            break;
    }

     /* 按键触发工厂测试模式处理 */
    if (s_key_factory_trigger_mode && event == KEY_EVENT_PRESS_DOWN && !s_key_trigger_executed) {
        /* 标记已执行，防止按下期间重复触发 */
        s_key_trigger_executed = true;

        /* 通知串口屏幕按键触发模式状态 */
        extern int uart_screen_send_key_trigger_mode(bool);
        uart_screen_send_key_trigger_mode(1);

        /* 只有初始化完全成功时才启动工厂测试 */
        extern bool wotest_init_completed(void);
        if (!wotest_init_completed()) {
            SYS_LOG_WRN("Cannot start factory test: init not completed");
            return;
        }

        /* 启动工厂测试 */
        extern int wotest_load_start(void);
        extern int wotest_factory_start(void);
        wotest_load_start();
        os_thread_sleep(2000);
        int ret = wotest_factory_start();
        if (ret != 0) {
            SYS_LOG_WRN("Factory test start blocked: init errors=%d",
                        wotest_factory_get_init_error_count());
        }
        SYS_LOG_INF("Factory test triggered by key press!");
    }

    /* 按键松开时清除触发执行标志，允许下一次触发 */
    if (event == KEY_EVENT_PRESS_UP) {
        s_key_trigger_executed = false;
        /* 通知屏幕按键已松开 */
        extern int uart_screen_send_key_release(void);
        uart_screen_send_key_release();

        /* 如果工厂测试正在运行，则停止并复位 */
        extern bool wotest_factory_is_running(void);
        if (wotest_factory_is_running()) {
            extern void wotest_factory_stop(bool);
            wotest_factory_stop(true);
            SYS_LOG_INF("Factory test stopped by key release");
        }
    }
}
static void key_press_trigger_callback(uint8_t key_id, void *user_data)
{
    SYS_LOG_INF("[Key %d] Press triggered!\n", key_id);
}
static void key_long_press_trigger_callback(uint8_t key_id, void *user_data)
{

}
static void key_long_press_release_callback(uint8_t key_id, uint32_t press_duration, void *user_data)
{
}

// 按键工作队列
static void _key_sys_work(void *arg)
{
    if(key_flag)
        key_system_scan();
    // SYS_LOG_INF("Key system scan...\n");
    os_work_later(KEY_SCAN_INTERVAL_MS_DEFAULT);  // 修复：应该是10ms，不是100ms
}
static void key_sys_word_start(void)
{
    /* 创建 shell 的接收任务 _work_sh() */
    static os_work_t work_handler_key_sys;
    os_work_create(&work_handler_key_sys, "work_key_sys", _key_sys_work, NULL, OS_PRIORITY_LOWEST);
    os_work_submit(default_os_work_q_hdl, &work_handler_key_sys, 500);
}
void key_clear_events(void)
{
    key_single_click = false;
    key_press_down = false;
    key_press_up = false;
}

void key_set_factory_trigger_mode(bool enable)
{
    s_key_factory_trigger_mode = enable;
    s_key_trigger_executed = false;  /* 重置触发标志 */
    if (enable) {
        SYS_LOG_INF("Key factory trigger mode enabled, waiting for key press...");
    }
}

void sertrf_key_init(void)
{
    // 初始化其他IO输出
    pin_cfg_output(&g_cfg_board->fc_boot);
    
    key_instance_declare(&key1, 1, gpio_key_read, gpio_key_init, gpio_key_deinit, (cfg_board_pin_io_t* )&g_cfg_board->key_mode_switch);

    // 初始化按键系统
    int ret = key_system_init(NULL);
    if (ret != 0) {
        SYS_LOG_INF("Failed to initialize key system!\n");
    }

    // 注册按键
    ret = key_register(&key1);
    if (ret != 0) {
        SYS_LOG_INF("Failed to register key1!\n");
    }

    // 设置回调函数
    key_set_event_callback(1, key_event_callback, NULL);
    key_set_press_trigger_callback(1, key_press_trigger_callback, NULL);
    key_set_long_press_trigger_callback(1, key_long_press_trigger_callback, NULL);
    key_set_long_press_release_callback(1, key_long_press_release_callback, NULL);

    // 启动按键系统
    ret = key_system_start();
    if (ret != 0) {
        SYS_LOG_INF("Failed to start key system!\n");
    }
    SYS_LOG_INF("Key system started successfully!\n");
    // 启动按键线程
    key_sys_word_start();
}




