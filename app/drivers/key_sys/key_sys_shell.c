#include "key_sys_shell.h"
#include "key_sys.h"
#include "../pin_io/pin_io.h"
#include "sys_log.h"
#include "os/os.h"
#include "../../config/board_config.h"
// static int32_t s_value = 0;

// 创建按键类
static key_instance_t key1;
// 需要设置的回调函数
int gpio_key_init(void *user_data)
{
    pin_cfg_input((cfg_board_pin_io_t *)user_data);
    SYS_LOG_INF("GPIO Key initialized %d %d.\n",
           ((cfg_board_pin_io_t *)user_data)->pin,
           ((cfg_board_pin_io_t *)user_data)->en_lev);
    return 0;
}
void gpio_key_deinit(void *user_data)
{
    // 设置为高阻态
    gpio_to_high_z((cfg_board_pin_io_t *)user_data);

}
bool gpio_key_read(void *user_data)
{
    uint8_t state = pin_get_valid((cfg_board_pin_io_t *)user_data);
    return state;
}

void key_event_callback(uint8_t key_id, key_event_t event, void *user_data)
{
    SYS_LOG_INF("[Key %d] Event: %s\n", key_id, key_event_to_string(event));

    // 根据不同事件执行相应操作
    switch (event) {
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
}
void key_long_press_trigger_callback(uint8_t key_id, void *user_data)
{
    SYS_LOG_INF("[Key %d] Long press triggered!\n", key_id);
    SYS_LOG_INF("  -> Can show long press indicator here (vibrate, LED, etc.)\n");
}
void key_long_press_release_callback(uint8_t key_id, uint32_t press_duration, void *user_data)
{
    SYS_LOG_INF("[Key %d] Long press released after %u ms\n", key_id, press_duration);
}

// 按键工作队列
static void _key_sys_work(void *arg)
{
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

SH_CMD_FN(init);
SH_CMD_FN(start);

SH_CMD_FN(clr);

//设置子命令
SH_DEF_SUB_CMD(
    sub_key_sys,
    SH_SETUP_CMD("init", "初始化开关", init, NULL), //
    SH_SETUP_CMD("start", "开启按键检测", start, NULL), //
    SH_SETUP_CMD("clr", "退出", clr, NULL),                     //

);
//设置主命令
SH_DEF_CMD(
    _register_cmd,
    SH_SETUP_CMD("key_sys", "activate测试", NULL, sub_key_sys), //
);
//设置存储解析到的数据
// static int _set_value(const char *argv[]) { return SET_VAR(&s_value, 0, 0x100); }

void key_sys_shell_register(void)
{
    sh_register_cmd(&_register_cmd);
}

void key_sys_shell_unregister(void)
{
    
}

SH_CMD_FN(init)
{
    
    key_instance_declare(&key1, 1, gpio_key_read, gpio_key_init, gpio_key_deinit, (cfg_board_pin_io_t* )&g_cfg_board->key_mode_switch);

    // 初始化按键系统
    int ret = key_system_init(NULL);
    if (ret != 0) {
        SYS_LOG_INF("Failed to initialize key system!\n");
        return -1;
    }

    // 注册按键
    ret = key_register(&key1);
    if (ret != 0) {
        SYS_LOG_INF("Failed to register key1!\n");
    }

    // 设置回调函数
    key_set_event_callback(1, key_event_callback, NULL);
    key_set_long_press_trigger_callback(1, key_long_press_trigger_callback, NULL);
    key_set_long_press_release_callback(1, key_long_press_release_callback, NULL);

    // 启动按键系统
    ret = key_system_start();
    if (ret != 0) {
        SYS_LOG_INF("Failed to start key system!\n");
    }
    SYS_LOG_INF("Key system started successfully!\n");

    return 0;
}
SH_CMD_FN(start)
{
    key_sys_word_start();
    return 0;
}
SH_CMD_FN(clr)
{
    
    return 0;
}

