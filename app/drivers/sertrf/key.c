// #include "key.h"
// #include "sertrf.h"
// button_t btn;

// cfg_board_pin_io_t key_switch = {
//     .pin  = 10,
//     .en_lev = 1,};
// cfg_board_pin_io_t boot_switch = {
//     .pin  = 10,
//     .en_lev = 0,};
// cfg_board_pin_io_t fc_reset_switch = {
//     .pin  = 11,
//     .en_lev = 1,};

// // 新增事件类型
// // EVT_DOUBLE_CLICK: 双击
// // EVT_SINGLE_LONG_PRESS: 单击后长按

// bool key_single_click = 0,key_press_down = 0,key_press_up = 0;

// static os_work_t work_handler_button;

// uint8_t key_flag = 1;
// uint8_t short_press = 0;
// // 用户在此处理按键事件
// static void my_button_handler(button_event_t evt) {
//     switch (evt) {
//         case EVT_PRESS_DOWN:         //按下  
//             // SYS_LOG_INF("[Event] PRESS_DOWN");  
//             key_press_down = true;
//             key_press_up = false;
//             break;
//         case EVT_PRESS_UP:           //松开    
//             // SYS_LOG_INF("[Event] PRESS_UP");  
//             key_press_up = true;
//             key_press_down = false;
//             break;
//         case EVT_SINGLE_CLICK:       //单击
//             key_single_click = true;
//             SYS_LOG_INF("[Event] SINGLE_CLICK"); 
//             rf_rgb_Indicator_light_off(0);
//             short_press = 0;
//             break;
//         case EVT_DOUBLE_CLICK:        //双击
//             SYS_LOG_INF("[Event] DOUBLE_CLICK"); 
//             // sertrf_rf_switch(1);
//             // aes_test();
//             // key_test();
//             rf_rgb_Indicator_light_off(0);
//             short_press = 0;
//             break;
//         case EVT_LONG_PRESS:         //长按
//             SYS_LOG_INF("[Event] LONG_PRESS");  
//             // Examples_run();
//             // DFU_firmware_upgrade_start();
//             rf_rgb_Indicator_light_off(0);  //如果处理有变色，需要该函数先调用
//             app_cfg_set_rf_mode_change();
//             wifi_mode_switch(NULL);
//             // sertrf_rf_switch(0);
//             short_press = 0;
//             break;
//         case EVT_SINGLE_LONG_PRESS:     //单击后长按
//             rf_rgb_Indicator_light_off(0); 
//             // app_cfg_set_rf_mode_change();
//             // wifi_mode_switch(NULL);
//             SYS_LOG_INF("[Event] SINGLE_LONG_PRESS"); 
//             short_press = 0;
//             break;
//         default: break;
//     }
// }

// // 初始化按键
// static void button_init(button_t *btn, bool (*read_pin)(void), button_cb_t cb) {
//     btn->read_pin      = read_pin;
//     btn->callback      = cb;
//     btn->stable_state  = read_pin() ? 1 : 0;
//     btn->debounce_cnt  = 0;
//     btn->tick_cnt      = 0;
//     btn->state         = 0;
//     btn->click_count   = 0; // 新增计数
// }

// // 每次调用间隔 5ms (os_work_later 参数)
// static void button_scan(button_t *btn) {
//     bool level = btn->read_pin();

//     // 防抖
//     if (level != btn->stable_state) {
//         if (++btn->debounce_cnt >= DEBOUNCE_TICKS) {
//             btn->stable_state = level;
//             btn->debounce_cnt = 0;
//         }
//     } else {
//         btn->debounce_cnt = 0;
//     }

//     switch (btn->state) {
//     case 0: // 空闲->按下
//         if (btn->stable_state) {
//             if(!short_press){ // 用于提示短按成功
//                 rf_rgb_Indicator_always_on(0, RGB_COLOR_CYAN);
//                 short_press = 1;
//                 SYS_LOG_INF("short press");
//             }
//             btn->callback(EVT_PRESS_DOWN);
//             btn->tick_cnt = 0;
//             btn->state = 1;
//         }
//         break;

//     case 1: // 按下计时
//         btn->tick_cnt++;
//         if (!btn->stable_state) {
//             // 松开
//             btn->callback(EVT_PRESS_UP);
//             if (btn->tick_cnt < LONG_PRESS_TICKS) {
//                 // 短按，统计点击次数
//                 btn->click_count++;
//                 btn->tick_cnt = 0;
//                     btn->state = 2; // 等待双击
//             } else {
//                 // 长按释放
//                 btn->callback(EVT_LONG_PRESS);
//                 btn->click_count = 0;
//                 btn->state = 0;
//             }
//         } else if (btn->tick_cnt >= LONG_PRESS_TICKS) { // 单次长按
//             //长按开始 长按后提示
//             rf_rgb_Indicator_light_on(0, RGB_COLOR_YELLOW, 50);
//             // 可加 EVT_LONG_PRESS_START 如需区分开始和持续
//         }
//         break;

//     case 2: // 等待双击或单击后长按
//         btn->tick_cnt++;
//         if (btn->stable_state) {
//             // 再次按下
//             if (btn->click_count == 1) {
//                 btn->callback(EVT_PRESS_DOWN);
//                 btn->state = 3; // 第二次按下
//                 btn->tick_cnt = 0;
//             }
//         } else if (btn->tick_cnt > DOUBLE_CLICK_WINDOW) {
//             // 超过双击时间窗口
//             if (btn->click_count == 1) {
//                 btn->callback(EVT_SINGLE_CLICK);
//             }
//             btn->click_count = 0;
//             btn->state = 0;
//         }
//         break;

//     case 3: // 第二次按下状态
//         btn->tick_cnt++;
//         // 单击长按后提示
//         if(btn->tick_cnt > LONG_PRESS_TICKS)
//         {
//             rf_rgb_Indicator_light_on(0, RGB_COLOR_YELLOW, 50);
//         }
//         if (!btn->stable_state) {
//             // 第二次松开 -> 双击
//             btn->callback(EVT_PRESS_UP);
//             if (btn->tick_cnt < LONG_PRESS_TICKS) {
//                 btn->callback(EVT_DOUBLE_CLICK);
//             } else {
//                 // 单击后长按
//                 btn->callback(EVT_SINGLE_LONG_PRESS);
//             }
//             btn->click_count = 0;
//             btn->state = 0;
//         }
        
//         break;

//     default:
//         btn->state = 0;
//         btn->click_count = 0;
//         break;
//     }
// }

// static bool read_button_pin(void) {
//     // HAL_GPIO_ReadPin == GPIO_PIN_SET(1) 时，表示松开
//     // return pin_get_valid(&g_cfg_board->key_switch_mode);
//     // 解决某些板子没有按键的问题
//     if(key_switch.pin == 255)
//         return 1;

//     return pin_get_valid(&key_switch);
// }

// //添加自定义初始化
// void _work_button(void *arg) {
//     if(key_flag)
//         button_scan(&btn);
//     os_work_later(SCAN_INTERVAL_US / 1000);
// }


// void button_work_init() {

//     memcpy(&key_switch, &g_cfg_board->key_mode_switch, sizeof(key_switch));
//     memcpy(&boot_switch, &g_cfg_board->fc_boot, sizeof(boot_switch));
//     memcpy(&fc_reset_switch, &g_cfg_board->fc_reset, sizeof(fc_reset_switch));

//     // USB模拟开关
// #if (USB_ENABLE)
//     pin_cfg_output(&g_cfg_board->usb_switch);
// #endif 

//     pin_cfg_input(&key_switch);
    
//     pin_cfg_output(&fc_reset_switch);
//     hard_reset_set(1);

//     button_init(&btn, read_button_pin, my_button_handler);

//     os_work_create(&work_handler_button, "work-button", _work_button, NULL, OS_PRIORITY_NORMAL);
//     os_work_submit(default_os_work_q_hdl, &work_handler_button, 10);
// }

// void boot_set(uint8_t value)
// {
//     // 设置按键为高阻态，防止冲突
//     gpio_to_high_z(&key_switch);
//     // os_work_suspend(&work_handler_button);
//     key_flag = 0;

//     pin_cfg_output(&boot_switch);
//     pin_set_valid(&boot_switch, value);
// }

// void boot_set_high_z(void)
// {
//     gpio_to_high_z(&boot_switch);
//     //重新初始化按键
//     pin_cfg_input(&key_switch);
//     key_flag = 1;
//     // os_work_resume(&work_handler_button,10);
//     // os_work_later(10);
// }

// void key_test(void)
// {
//     boot_set(0);

//     os_thread_sleep(5000);

//     boot_set_high_z();
// }

// void boot_set_2(uint8_t value)
// {
//     pin_cfg_output(&boot_switch);
//     pin_set_valid(&boot_switch, value);
//     os_work_suspend(&work_handler_button);
// }

// void boot_set_high_z_2(void)
// {
//     pin_cfg_input(&key_switch);
//     os_work_resume(&work_handler_button,10);
// }

// bool key_get_status(void)
// {
//     return pin_get_valid(&key_switch);
// }

// void hard_reset_set(uint8_t value)
// {
//     pin_cfg_output(&fc_reset_switch);
//     pin_set_valid(&fc_reset_switch, value);
// }
// void hard_reset_high_z()
// {
//     gpio_to_high_z(&fc_reset_switch);
// }

// #if (USB_ENABLE)
// void usb_switch_off(void)
// {
//     pin_set_valid(&g_cfg_board->usb_switch, 0);
// }
// void usb_switch_on(void)
// {
//     pin_set_valid(&g_cfg_board->usb_switch, 1);
// }
// #endif 






#include "key_sys.h"
#include "sertrf.h"
#include "../pin_io/pin_io.h"
#include "sys_log.h"
#include "os/os.h"
#include "../../config/board_config.h"
#include "../led_strip/led_strip.h"
uint8_t key_flag = 1;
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
    // 关闭按键指示灯（单击/双击时关闭）
    if(event >= KEY_EVENT_SINGLE_CLICK ){
#if (CONFIG_IDF_TARGET_ESP32S3)
        rf_rgb_Indicator_light_off(0);
        power_rgb_set_key_active(false);
        power_rgb_set_force_full(false);
#elif (CONFIG_IDF_TARGET_ESP32C3)
        rf_rgb_Indicator_light_off(0);
        rf_rgb_Indicator_light_off(1);
#endif
    }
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
            app_cfg_set_rf_mode_change();
            wifi_mode_switch(NULL);
            break;

        default:
            break;
    }
}
static void key_press_trigger_callback(uint8_t key_id, void *user_data)
{
    SYS_LOG_INF("[Key %d] Press triggered!\n", key_id);
#if (CONFIG_IDF_TARGET_ESP32S3)
    rf_rgb_Indicator_light_on(0, RGB_COLOR_CYAN, 888);
    // S3: 4 颗电源灯同步显示青色常亮（force_full 模式）
    // 优先级最高：按键提示期间 task_thread 协议状态色不能覆盖
    // 注意：必须先设 force_full 和颜色（避开 s_key_active 保护），再激活保护
    // 否则 power_rgb_color_change 会因 s_key_active==true 跳过写 expression
    power_rgb_set_force_full(true);
    uint8_t led_count = g_cfg_board->led_total.rgb_one_led[1].led_count;
    for(uint8_t i = 0; i < led_count; i++){
        power_rgb_color_change(i, RGB_COLOR_CYAN);
        power_update_cyle(i, 888);  // 888=不闪烁，常亮
    }
    power_rgb_set_key_active(true);  // 最后激活保护（防止 task_thread 抢占）
#elif (CONFIG_IDF_TARGET_ESP32C3)
    // C3: 2 颗 rf 通道灯显示青色常亮
    rf_rgb_Indicator_light_on(1, RGB_COLOR_CYAN, 888);
    rf_rgb_Indicator_light_on(0, RGB_COLOR_CYAN, 888);
#endif
}
static void key_long_press_trigger_callback(uint8_t key_id, void *user_data)
{
#if (CONFIG_IDF_TARGET_ESP32S3)
    rf_rgb_Indicator_light_on(0, RGB_COLOR_YELLOW, 50);
    // S3 长按：4 颗电源灯同步显示黄色 50ms 闪烁（force_full 模式）
    // 长按时 s_key_active 已是 true（按下时设的），power_rgb_color_change
    // 会跳过写 expression。需要先关再开，让 color_change 正常写 YELLOW。
    // workqueue 单线程顺序执行，set_key_active(false) 和 set_key_active(true)
    // 之间不会被其他 work 打断，安全。
    power_rgb_set_key_active(false);
    power_rgb_set_force_full(true);
    uint8_t led_count = g_cfg_board->led_total.rgb_one_led[1].led_count;
    for(uint8_t i = 0; i < led_count; i++){
        power_rgb_color_change(i, RGB_COLOR_YELLOW);
        power_update_cyle(i, 50);
    }
    power_rgb_set_key_active(true);
#elif (CONFIG_IDF_TARGET_ESP32C3)
    // C3 长按：2 颗 rf 通道灯黄色 50ms 闪烁
    rf_rgb_Indicator_light_on(0, RGB_COLOR_YELLOW, 50);
    rf_rgb_Indicator_light_on(1, RGB_COLOR_YELLOW, 50);
#endif
}
static void key_long_press_release_callback(uint8_t key_id, uint32_t press_duration, void *user_data)
{
#if (CONFIG_IDF_TARGET_ESP32S3)
    // S3 长按释放：切回按电压模式
    power_rgb_set_key_active(false);
    power_rgb_set_force_full(false);
#endif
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
void sertrf_key_init(void)
{
    // 初始化其他按键引脚
    pin_cfg_output(&g_cfg_board->usb_switch);
#if (USB_ENABLE)
    // 默认关闭 USB 物理开关
    usb_switch_off();
#endif
    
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

void boot_set(uint8_t value)
{
    if(g_cfg_board->key_mode_switch.pin == g_cfg_board->fc_boot.pin){
        key_flag = 0;  // 停止按键扫描

        pin_cfg_output(&g_cfg_board->fc_boot);
        pin_set_valid(&g_cfg_board->fc_boot, value);
    } else {
        pin_cfg_output(&g_cfg_board->fc_boot);
        pin_set_valid(&g_cfg_board->fc_boot, value);
    }
}
void key_start(void)
{
    if(g_cfg_board->key_mode_switch.pin == g_cfg_board->fc_boot.pin)
    {
        key_flag = 1;  // 恢复按键扫描
        
        pin_cfg_input(&g_cfg_board->key_mode_switch);
    }
}
bool key_get_status(void)
{
    return pin_get_valid(&g_cfg_board->key_mode_switch);
}

void hard_reset_set(uint8_t value)
{
    pin_cfg_output(&g_cfg_board->fc_reset);
    pin_set_valid(&g_cfg_board->fc_reset, value);
}

#if (USB_ENABLE)
void usb_switch_off(void)
{
    SYS_LOG_DBG("USB switch off\n");
    pin_set_valid(&g_cfg_board->usb_switch, 0);
}
void usb_switch_on(void)
{
    SYS_LOG_DBG("USB switch on\n");
    pin_set_valid(&g_cfg_board->usb_switch, 1);
}
#endif 
