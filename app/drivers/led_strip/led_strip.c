#include "led_strip.h"



led_strip_t led_strip[RGB_CHAN_MAX_COUNT] = {0};

// 保护 led_strip_pixels[] + RMT 通道并发访问
// _rgb_led_work (workqueue, Prio 4) 和 task_thread (Prio 3) 都可能调用
// led_strip_set_rgb_pixel，不加锁会同时改 led_strip_pixels 缓冲 + 同时
// 在 RMT 队列上提交，导致数据竞争 + 活锁 (rmt_tx_wait_all_done 互相等不到)
static os_mutex_t s_led_strip_mutex;
static bool s_led_strip_mutex_inited = false;

// 电压降到 voltage_set_min 时，最后一颗灯保持的最低亮度（不全灭到 0）
#define POWER_VOLTAGE_MIN_BRIGHTNESS  51  // ~20% 亮度


// 初始化颜色种
rgb_color_t rgb_color_none = {0,0,0,0,1,1,0,RGB_COLOR_NONE,1};                            // 无
rgb_color_t rgb_color_rad = {0,255/COLOR_BRIG,0,0,1,1,0,RGB_COLOR_RAD,1};                            // 红
rgb_color_t rgb_color_orange = {0,255/COLOR_BRIG,80/COLOR_BRIG,0,1,1,0,RGB_COLOR_ORANGE,1};                     // 橙
rgb_color_t rgb_color_yellow = {0,255/COLOR_BRIG,255/COLOR_BRIG,0,0,1,0,RGB_COLOR_YELLOW,1};                    // 黄
rgb_color_t rgb_color_green = {0,0,255/COLOR_BRIG,0,1,1,0,RGB_COLOR_GREEN,1};                        // 绿
rgb_color_t rgb_color_blue = {0,0,0,255/COLOR_BRIG,1,1,0,RGB_COLOR_BLUE,1};                          // 蓝
rgb_color_t rgb_color_cyan = {0,0,255/COLOR_BRIG,255/COLOR_BRIG,1,1,0,RGB_COLOR_CYAN,1};                        // 青
rgb_color_t rgb_color_purple = {0,255/COLOR_BRIG,0,255/COLOR_BRIG,1,1,0,RGB_COLOR_PURPLE,1};                    // 紫
rgb_color_t rgb_color_white = {0,255/COLOR_BRIG,255/COLOR_BRIG,255/COLOR_BRIG,1,1,0,RGB_COLOR_WHITE,1};                    // 白
rgb_color_t rgb_color_white_white = {0,255/COLOR_BRIG,255/COLOR_BRIG,255/COLOR_BRIG,1,2,20/COLOR_BRIG,RGB_COLOR_WHITE_WHITE,1};       // 白白 呼吸
rgb_color_t rgb_color_green_white = {0,0,255/COLOR_BRIG,0,1,2,20/COLOR_BRIG,RGB_COLOR_GREEN_WHITE,1};           // 绿白 呼吸
rgb_color_t rgb_color_green_purple = {0,0,255/COLOR_BRIG,0,1,2,20/COLOR_BRIG,RGB_COLOR_GREEN_PURPLE,1};         // 绿紫 呼吸
rgb_color_t rgb_color_green_white_purple = {0,0,255/COLOR_BRIG,0,1,3,20/COLOR_BRIG,RGB_COLOR_GREEN_WHITE_PURPLE,1}; // 绿白紫 呼吸
static void led_strip_parameter_init()
{
    for(int i = 0; i < RGB_CHAN_MAX_COUNT; i++)
    {
        for(int j = 0; j < RGB_MAX_COUNT; j++){
            led_strip[i].rgb_change_cnt[j] = 10;

        }
        memset(&led_strip[i].toggle_enable,1,sizeof(led_strip[i].toggle_enable));
        memset(&led_strip[i].dir,1,sizeof(led_strip[i].dir));
        memset(&led_strip[i].color_dir,1,sizeof(led_strip[i].color_dir));
    }
}
void led_strip_rgb_init()
{
    led_strip_parameter_init();
    // 初始化通道
    for (int i = 0; i < g_cfg_board->led_total.rgb_one_pin_count; i++)
    {
        rmt_tx_channel_config_t tx_chan_config = {
            .clk_src = RMT_CLK_SRC_DEFAULT, // select source clock
            .gpio_num = g_cfg_board->led_total.rgb_one_led[i].pin,      // 设置引脚
            .mem_block_symbols = 64, // increase the block size can make the LED less flickering
            .resolution_hz = RMT_LED_STRIP_RESOLUTION_HZ,
            .trans_queue_depth = 4, // set the number of transactions that can be pending in the background
        };

        ESP_ERROR_CHECK(rmt_new_tx_channel(&tx_chan_config, &led_strip[i].led_chan));

        led_strip_encoder_config_t encoder_config = {
            .resolution = RMT_LED_STRIP_RESOLUTION_HZ,
        };
        ESP_ERROR_CHECK(rmt_new_led_strip_encoder(&encoder_config, &led_strip[i].led_encoder));

        // ESP_LOGI(TAG, "Enable RMT TX channel");
        ESP_ERROR_CHECK(rmt_enable(led_strip[i].led_chan));
        // 赋值灯珠数量
        led_strip[i].ledChip_count = g_cfg_board->led_total.rgb_one_led[i].led_count;

    }
    // 创建互斥锁（只创建一次）
    if(!s_led_strip_mutex_inited){
        os_mutex_create(&s_led_strip_mutex);
        s_led_strip_mutex_inited = true;
    }
    // 设置默认启动色
    // rgb_color_change(&led_strip[0],0,RGB_COLOR_GREEN);
    // rgb_color_change(&led_strip[0],1,RGB_COLOR_GREEN);
    // rgb_color_change(&led_strip[0],2,RGB_COLOR_GREEN);
    // rgb_color_change(&led_strip[0],3,RGB_COLOR_GREEN);
    // runningwater_init(&led_strip[0],1,led_strip[0].ledChip_count - 1,RGB_COLOR_PURPLE,100);
    // rgb_color_change(&led_strip[1],0,RGB_COLOR_GREEN_WHITE_PURPLE);
    // rgb_update_cyle(&led_strip[1],0,50);

    // runningwater_stop(&led_strip[0]);
}

void led_strip_set_rgb_pixel(led_strip_t* led_strip, uint8_t ledChip_index, uint8_t green, uint8_t blue, uint8_t red)
{
    if(!s_led_strip_mutex_inited){
        // 初始化未完成：灯珠未就绪，直接返回（不应发生）
        return;
    }
    // 保护 led_strip_pixels 写入 + RMT 提交不被并发打断
    os_mutex_lock(&s_led_strip_mutex, OS_WAIT_FOREVER);
    led_strip->led_strip_pixels[0 + ledChip_index * 3] = green;
    led_strip->led_strip_pixels[1 + ledChip_index * 3] = red;
    led_strip->led_strip_pixels[2 + ledChip_index * 3] = blue;
    // 只发送实际灯珠数 (ledChip_count*3)，不要多发 "幽灵灯" 字节
    ESP_ERROR_CHECK(rmt_transmit(led_strip->led_chan, led_strip->led_encoder,
        led_strip->led_strip_pixels,
        led_strip->ledChip_count * 3,
        &led_strip->tx_config));
    // 改用有限超时，避免 RMT 故障时永久等待（导致另一线程活锁占满 CPU）
    ESP_ERROR_CHECK(rmt_tx_wait_all_done(led_strip->led_chan, pdMS_TO_TICKS(100)));
    os_mutex_unlock(&s_led_strip_mutex);
}

void rgb_led_word_start(void)
{
    led_strip_rgb_init();
    /* 创建 shell 的接收任务 _work_sh() */
    static os_work_t work_handler_rgb_led;
    os_work_create(&work_handler_rgb_led, "work-rgb-led", _rgb_led_work, NULL, OS_PRIORITY_LOWEST);
    os_work_submit(default_os_work_q_hdl, &work_handler_rgb_led, 500);
}


void _rgb_led_work(void *arg)
{
    // PIN级
    for(int i = 0; i < RGB_CHAN_MAX_COUNT; i++)
    {   // 灯珠级
        for(int j = 0; j < RGB_MAX_COUNT; j++)
        {
            // 计时触发灯珠变化
            if((led_strip[i].expression[j].color_type != RGB_COLOR_NONE && !led_strip[i].rgb_change_cnt_update[j]--) || led_strip[i].expression[j].rgb_change_flag == 1) 
            {
                if(led_strip[i].running_water_enable[j] == false){
                    rgb_change(&led_strip[i],j);
                }
                if(led_strip[i].running_water_enable[j] == true){
                    runningwater_processing(&led_strip[i],j);
                }
                led_strip[i].rgb_change_cnt_update[j] = led_strip[i].rgb_change_cnt[j];
                led_strip[i].expression[j].rgb_change_flag = 0;
            }
        }
        
    }
    os_work_later(WORD_TIME_MS);
}

void rgb_update_cyle(led_strip_t* led_strip, uint8_t ledChip_index, uint16_t cyle)
{
    // 限制灯珠数量
    if(ledChip_index >= led_strip->ledChip_count)
        return;
    // 开启闪烁功能，暂时关闭其他人选择
    if(led_strip->flicker_flag[ledChip_index] == true)
        return;
    // 根据cyle来判断是否启动闪烁功能
    led_strip->toggle_enable[ledChip_index] = (cyle == 888 ?  false : true);
    // 获取变色周期
    led_strip->rgb_change_cnt[ledChip_index] = cyle / WORD_TIME_MS - 1;
}

void rgb_color_change(led_strip_t* led_strip,uint8_t ledChip_index, uint8_t color)
{
    // 限制灯珠数量
    if(ledChip_index >= led_strip->ledChip_count)
        return;
    // 开启闪烁功能，暂时关闭其他人选择
    if(led_strip->flicker_flag[ledChip_index] == true)
        return;
    // 防止重复进入
    if(led_strip->expression[ledChip_index].color_type != color)
    {
        switch(color)
        {
            case RGB_COLOR_NONE:
                memcpy(&led_strip->expression[ledChip_index], &rgb_color_none, sizeof(rgb_color_none));
                break;
            case RGB_COLOR_OFF:
                memcpy(&led_strip->expression[ledChip_index], &rgb_color_none, sizeof(rgb_color_none));
                break;
            case RGB_COLOR_RAD:
                memcpy(&led_strip->expression[ledChip_index], &rgb_color_rad, sizeof(rgb_color_rad));
                break;
            case RGB_COLOR_ORANGE:
                memcpy(&led_strip->expression[ledChip_index], &rgb_color_orange, sizeof(rgb_color_orange));
                break;
            case RGB_COLOR_YELLOW:
                memcpy(&led_strip->expression[ledChip_index], &rgb_color_yellow, sizeof(rgb_color_yellow));
                break;
            case RGB_COLOR_GREEN:
                memcpy(&led_strip->expression[ledChip_index], &rgb_color_green, sizeof(rgb_color_green));
                break;
            case RGB_COLOR_WHITE:
                memcpy(&led_strip->expression[ledChip_index], &rgb_color_white, sizeof(rgb_color_white));
                break;
            case RGB_COLOR_PURPLE:
                memcpy(&led_strip->expression[ledChip_index], &rgb_color_purple, sizeof(rgb_color_purple));
                break;
            case RGB_COLOR_CYAN:
                memcpy(&led_strip->expression[ledChip_index], &rgb_color_cyan, sizeof(rgb_color_cyan));
                break;
            case RGB_COLOR_BLUE:
                memcpy(&led_strip->expression[ledChip_index], &rgb_color_blue, sizeof(rgb_color_blue));
                break;
            case RGB_COLOR_WHITE_WHITE:
                memcpy(&led_strip->expression[ledChip_index], &rgb_color_white_white, sizeof(rgb_color_white_white));
                break;
            case RGB_COLOR_GREEN_WHITE:
                memcpy(&led_strip->expression[ledChip_index], &rgb_color_green_white, sizeof(rgb_color_green_white));
                break;
            case RGB_COLOR_GREEN_PURPLE:
                memcpy(&led_strip->expression[ledChip_index], &rgb_color_green_purple, sizeof(rgb_color_green_purple));
                break;
            case RGB_COLOR_GREEN_WHITE_PURPLE:
                memcpy(&led_strip->expression[ledChip_index], &rgb_color_green_white_purple, sizeof(rgb_color_green_white_purple));
                break;
            default:
                break;
        }
        led_strip->expression[ledChip_index].ledChip_index = ledChip_index;
        led_strip->expression[ledChip_index].color_type = color;
        led_strip->rgb_change_cnt_update[ledChip_index] = led_strip->rgb_change_cnt[ledChip_index];
        SYS_LOG_DBG("led_strip->expression[%d].color_type = %d\n",ledChip_index,led_strip->expression[ledChip_index].color_type);
    }
}

void rgb_change(led_strip_t* led_strip,uint8_t ledChip_index)
{
    // 限制灯珠数量
    if(ledChip_index >= led_strip->ledChip_count)
        return;
    // 需要多种颜色变化
    if(led_strip->expression[ledChip_index].color_cnt > 1)
    {
        breathing_color_change(led_strip,ledChip_index);
        led_strip_set_rgb_pixel(led_strip,led_strip->expression[ledChip_index].ledChip_index,led_strip->expression[ledChip_index].green,led_strip->expression[ledChip_index].blue,led_strip->expression[ledChip_index].red);
        return;
    }
    // 单色闪烁
    if(led_strip->expression[ledChip_index].toggle_flag == 0)
        led_strip_set_rgb_pixel(led_strip,led_strip->expression[ledChip_index].ledChip_index,led_strip->expression[ledChip_index].green,led_strip->expression[ledChip_index].blue,led_strip->expression[ledChip_index].red);
    else
        led_strip_set_rgb_pixel(led_strip,led_strip->expression[ledChip_index].ledChip_index,0,0,0);
        
    // 保证灯一直亮，以及翻转灯
    if(led_strip->toggle_enable[ledChip_index] == true || led_strip->expression[ledChip_index].toggle_flag == true)     
        led_strip->expression[ledChip_index].toggle_flag = !led_strip->expression[ledChip_index].toggle_flag;
}

// 实现变色数值获取
static uint8_t breathing_dispose(led_strip_t* led_strip, uint8_t ledChip_index, int16_t* vel, uint8_t color_min, uint8_t color_max)
{
    *vel += led_strip->dir[ledChip_index] * led_strip->expression[ledChip_index].colortoggle_speed;
    if(*vel > color_max){*vel = color_max; led_strip->dir[ledChip_index] = -1;}
    else if(*vel < color_min){*vel = color_min; led_strip->dir[ledChip_index] = 1; led_strip->color_cnt[ledChip_index] += led_strip->color_dir[ledChip_index];}
    
    if(led_strip->color_cnt[ledChip_index] >= led_strip->expression[ledChip_index].color_cnt -1 )
        led_strip->color_dir[ledChip_index] = -1;
    else if(led_strip->color_cnt[ledChip_index] <= 0)
        led_strip->color_dir[ledChip_index] = 1;

    return led_strip->color_cnt[ledChip_index];
}
void breathing_color_change(led_strip_t* led_strip, uint8_t ledChip_index)
{
    uint8_t color_cnt = breathing_dispose(led_strip, ledChip_index, &led_strip->COLOR_SUM[ledChip_index], 0, 255/COLOR_BRIG);

    switch (led_strip->expression[ledChip_index].color_type)
    {
        // 双色区
        case RGB_COLOR_WHITE_WHITE:
        {
            switch(color_cnt)
            {
                case 0:
                {
                    led_strip->expression[ledChip_index].red = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    led_strip->expression[ledChip_index].green = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    led_strip->expression[ledChip_index].blue = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    break;
                }   
                case 1:
                {
                    led_strip->expression[ledChip_index].red = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    led_strip->expression[ledChip_index].green = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    led_strip->expression[ledChip_index].blue = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    break;
                }
            }
            break;
        }
        case RGB_COLOR_GREEN_WHITE:
        {
            switch(color_cnt)
            {
                case 0:
                {
                    led_strip->expression[ledChip_index].red = 0;
                    led_strip->expression[ledChip_index].green = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    led_strip->expression[ledChip_index].blue = 0;
                    break;
                }   
                case 1:
                {
                    led_strip->expression[ledChip_index].red = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    led_strip->expression[ledChip_index].green = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    led_strip->expression[ledChip_index].blue = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    break;
                }
            }
            break;
        }
        case  RGB_COLOR_GREEN_PURPLE:
        {
            switch(color_cnt)
            {
                case 0:
                {
                    led_strip->expression[ledChip_index].red = 0;
                    led_strip->expression[ledChip_index].green = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    led_strip->expression[ledChip_index].blue = 0;
                    break;
                }
                case 1:
                {
                    led_strip->expression[ledChip_index].red = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    led_strip->expression[ledChip_index].green = 0;
                    led_strip->expression[ledChip_index].blue = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    break;
                }
            }
            break;
        }
        // 三色区
        case RGB_COLOR_GREEN_WHITE_PURPLE:
        {
            switch(color_cnt)
            {
                case 0:
                {
                    led_strip->expression[ledChip_index].red = 0;
                    led_strip->expression[ledChip_index].green = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    led_strip->expression[ledChip_index].blue = 0;
                    break;
                }   
                case 1:
                {
                    led_strip->expression[ledChip_index].red = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    led_strip->expression[ledChip_index].green = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    led_strip->expression[ledChip_index].blue = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    break;
                }
                case 2:
                {
                    led_strip->expression[ledChip_index].red = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    led_strip->expression[ledChip_index].green = 0;
                    led_strip->expression[ledChip_index].blue = (uint8_t)led_strip->COLOR_SUM[ledChip_index];
                    break;
                }
            }
            break;
        }
        default:
            break;
    }
}

void runningwater_init(led_strip_t* led_strip, uint8_t statr_index, uint8_t end_index, uint8_t color, uint16_t speed)
{
    if(end_index - statr_index + 1 > led_strip->ledChip_count){
        SYS_LOG_WRN("runningwater_init error");
        return;
    }
    for(int i = statr_index; i <= end_index; i++){
        led_strip->running_water_enable[i] = 1;
        led_strip->rgb_change_cnt [i] = speed / WORD_TIME_MS - 1;
    }

    led_strip->running_water_stepCount = 1;
    led_strip->running_water_mode = 0;
    led_strip->running_water_count = end_index - statr_index + 1;
    led_strip->running_water_start_index = statr_index;
    led_strip->running_water_end_index = end_index;
    led_strip->running_water_update_index = statr_index;
    
    // 防止重复进入
    if(led_strip->running_water_corlor.color_type != color)
    {
        switch(color)
        {
            case RGB_COLOR_NONE:
                memcpy(&led_strip->running_water_corlor, &rgb_color_none, sizeof(rgb_color_none));
                break;
            case RGB_COLOR_OFF:
                memcpy(&led_strip->running_water_corlor, &rgb_color_none, sizeof(rgb_color_none));
                break;
            case RGB_COLOR_RAD:
                memcpy(&led_strip->running_water_corlor, &rgb_color_rad, sizeof(rgb_color_rad));
                break;
            case RGB_COLOR_ORANGE:
                memcpy(&led_strip->running_water_corlor, &rgb_color_orange, sizeof(rgb_color_orange));
                break;
            case RGB_COLOR_YELLOW:
                memcpy(&led_strip->running_water_corlor, &rgb_color_yellow, sizeof(rgb_color_yellow));
                break;
            case RGB_COLOR_GREEN:
                memcpy(&led_strip->running_water_corlor, &rgb_color_green, sizeof(rgb_color_green));
                break;
            case RGB_COLOR_WHITE:
                memcpy(&led_strip->running_water_corlor, &rgb_color_white, sizeof(rgb_color_white));
                break;
            case RGB_COLOR_PURPLE:
                memcpy(&led_strip->running_water_corlor, &rgb_color_purple, sizeof(rgb_color_purple));
                break;
            case RGB_COLOR_CYAN:
                memcpy(&led_strip->running_water_corlor, &rgb_color_cyan, sizeof(rgb_color_cyan));
                break;
            case RGB_COLOR_BLUE:
                memcpy(&led_strip->running_water_corlor, &rgb_color_blue, sizeof(rgb_color_blue));
                break;
            default:
                SYS_LOG_WRN("this color type is not supported\n");
                break;
        }
    }

}
void runningwater_stop(led_strip_t* led_strip)
{
    for(int i = led_strip->running_water_start_index; i <= led_strip->running_water_end_index; i++){
        led_strip->running_water_enable[i] = 1;
        led_strip->rgb_change_cnt [i] = 500 / WORD_TIME_MS - 1;
    }
    led_strip->running_water_stepCount = 0;
    led_strip->running_water_mode = 0;
    led_strip->running_water_count = 0;
    led_strip->running_water_start_index = 0;
    led_strip->running_water_end_index = 0;
    led_strip->running_water_update_index = 0;
}
// 断水流方式
void duan_shui_liu(led_strip_t* led_strip)
{
    led_strip->running_water_stepCount = 1;
    if(led_strip->running_water_update_index > led_strip->running_water_end_index)
        led_strip->running_water_update_index = led_strip->running_water_start_index;
    
    for(int i = led_strip->running_water_start_index; i <= led_strip->running_water_end_index; i++){
        if(led_strip->running_water_update_index == i)
            led_strip_set_rgb_pixel(led_strip, i, led_strip->running_water_corlor.green, led_strip->running_water_corlor.blue, led_strip->running_water_corlor.red);
        else
            led_strip_set_rgb_pixel(led_strip, i, 0, 0, 0);
    }

    led_strip->running_water_update_index += led_strip->running_water_stepCount;
}
// 巡回方式
void patrol(led_strip_t* led_strip)
{
    if(led_strip->running_water_update_index >= led_strip->running_water_end_index){
        led_strip->running_water_stepCount = -1;
    }
    if(led_strip->running_water_update_index <= led_strip->running_water_start_index){
        led_strip->running_water_stepCount = 1;
    }
        
    
    for(int i = led_strip->running_water_start_index; i <= led_strip->running_water_end_index; i++){
        if(led_strip->running_water_update_index == i)
            led_strip_set_rgb_pixel(led_strip, i, led_strip->running_water_corlor.red, led_strip->running_water_corlor.green, led_strip->running_water_corlor.blue);
        else
            led_strip_set_rgb_pixel(led_strip, i, 0, 0, 0);
    }

    led_strip->running_water_update_index += led_strip->running_water_stepCount;
    SYS_LOG_DBG("led_strip->running_water_update_index = %d\n",led_strip->running_water_update_index);
}
void runningwater_processing(led_strip_t* led_strip, uint8_t ledChip_index)
{
    
    // 当前灯号属于最后一个，更新下一次流水灯灯号 (代表运行一次)
    if(led_strip->running_water_end_index == ledChip_index){
        switch(led_strip->running_water_mode){
            case 0:
                duan_shui_liu(led_strip);
                break;
            case 1:
                patrol(led_strip);
                break;
            default :
                break;
        }
    }
    
}

    /******************************按鍵闪烁提醒（目前只支持单个灯）********************************/
//单纯替换颜色和周期，保存颜色仍是旧的
void rgb_Indicator_light_on_new(led_strip_t* led_strip, uint8_t ledChip_index, uint8_t color, uint16_t cyle)
{
    if(led_strip->flicker_flag[ledChip_index] == true) // 如果有先例，只更换颜色
    {
        led_strip->flicker_flag[ledChip_index] = false; // 先开启选择

        if(led_strip->expression[ledChip_index].color_type != color)
            rgb_color_change(led_strip,ledChip_index, color);
        if(led_strip->rgb_change_cnt[ledChip_index] != cyle / WORD_TIME_MS - 1)
            rgb_update_cyle(led_strip,ledChip_index, cyle);
        
        led_strip->expression[ledChip_index].rgb_change_flag = 1; // 直接变色

        led_strip->flicker_flag[ledChip_index] = true; // 最后关闭选择
        return ;
    }
    // 进行数据备份
    memcpy(&led_strip->expression_lat[ledChip_index], &led_strip->expression[ledChip_index], sizeof(rgb_color_t));
    led_strip->rgb_change_cnt_lat[ledChip_index] = led_strip->rgb_change_cnt[ledChip_index];
    led_strip->toggle_enable_lat[ledChip_index] = led_strip->toggle_enable[ledChip_index];
    // 进行参数替换
    rgb_color_change(led_strip,ledChip_index, color);
    rgb_update_cyle(led_strip,ledChip_index, cyle);

    led_strip->expression[ledChip_index].rgb_change_flag = 1; // 直接变色
    // 闪烁要关闭其他操作
    led_strip->flicker_flag[ledChip_index] = true;
}
void rgb_Indicator_light_on(led_strip_t* led_strip, uint8_t ledChip_index, uint8_t color, uint16_t cyle)
{
    // 防止重复进入
    if(led_strip->flicker_flag[ledChip_index] == true) {
        return;
    }
    // 进行数据备份
    memcpy(&led_strip->expression_lat[ledChip_index], &led_strip->expression[ledChip_index], sizeof(rgb_color_t));
    led_strip->rgb_change_cnt_lat[ledChip_index] = led_strip->rgb_change_cnt[ledChip_index];
    led_strip->toggle_enable_lat[ledChip_index] = led_strip->toggle_enable[ledChip_index];
    // 进行参数替换
    rgb_color_change(led_strip,ledChip_index, color);
    rgb_update_cyle(led_strip,ledChip_index, cyle);

    // 闪烁要关闭其他操作
    led_strip->flicker_flag[ledChip_index] = true;
}
void rgb_Indicator_light_off(led_strip_t* led_strip, uint8_t ledChip_index)
{
    // 防止重复进入
    if(led_strip->flicker_flag[ledChip_index] == false) {
        return;
    }
    // 先清除标志位
    led_strip->flicker_flag[ledChip_index] = false;
    // 进行数据恢复
    rgb_color_change(led_strip,ledChip_index, led_strip->expression_lat[ledChip_index].color_type);
    rgb_update_cyle(led_strip,ledChip_index, (led_strip->rgb_change_cnt_lat[ledChip_index] + 1) * WORD_TIME_MS);
    led_strip->toggle_enable[ledChip_index] = led_strip->toggle_enable_lat[ledChip_index];
    led_strip->rgb_change_cnt_update[ledChip_index] = 0;
    // 清除数据
    memset(&led_strip->expression_lat[ledChip_index], 0, sizeof(rgb_color_t));
    led_strip->rgb_change_cnt_lat[ledChip_index] = 0;
    led_strip->toggle_enable_lat[ledChip_index] = 0;
}

/******************************外部使用接口*******************************/
// 无线板状态灯
void rf_rgb_set_color(uint8_t ledChip_index, uint8_t red, uint8_t green, uint8_t blue)
{
    led_strip_set_rgb_pixel(&led_strip[0], ledChip_index, green, blue, red);
}
void rf_rgb_update_cyle(uint8_t ledChip_index, uint16_t cyle)
{
    rgb_update_cyle(&led_strip[0], ledChip_index, cyle);
}
void rf_rgb_color_change(uint8_t ledChip_index, uint8_t color)
{
    rgb_color_change(&led_strip[0], ledChip_index, color);
}
void rf_rgb_Indicator_always_on( uint8_t ledChip_index, uint8_t color)
{
    rgb_Indicator_light_on_new(&led_strip[0], ledChip_index, color, 888);
}
void rf_rgb_Indicator_light_on( uint8_t ledChip_index, uint8_t color, uint16_t cyle)
{
    // rgb_Indicator_light_on(&led_strip[0], ledChip_index, color, cyle);
    rgb_Indicator_light_on_new(&led_strip[0], ledChip_index, color, cyle);
}
void rf_rgb_Indicator_light_off(uint8_t ledChip_index)
{
    rgb_Indicator_light_off(&led_strip[0], ledChip_index);
}
#if (CONFIG_IDF_TARGET_ESP32S3)
// 电量显示灯
// 电源灯默认配置（由 power_rgb_color_change / power_update_cyle 设置）
// 默认不改变颜色：未调用时 voltage_display 不应用任何颜色
static uint8_t  s_power_default_color[RGB_MAX_COUNT] = {RGB_COLOR_NONE};
static uint16_t s_power_default_cycle[RGB_MAX_COUNT] = {0};
// 电源灯全局亮度因子 (0-255，默认全亮)
static uint8_t  s_power_brightness = 255;
// 强制全亮模式：true=4 颗全亮（按默认颜色，用于报错/升级/提示）；
//                false=按电压渐变（用于正常 OK 状态）
// 默认 true：启动后未设置前保守显示
static bool     s_power_force_full = true;
// 最近一次上报的电压（用于 power_rgb_set_force_full 立即重画）
static float    s_current_voltage = 0.0f;
// 按键活动标志：true=按键提示显示中，power_rgb_set_force_full/color_change
//              拒绝覆盖（防止 task_thread 把协议状态色强加给按键提示）
static bool     s_key_active = false;

// 从 RGB_COLOR 枚举解析出 (r,g,b) 原始 0-255 值
static void _power_resolve_color(uint8_t color_type, uint8_t *r, uint8_t *g, uint8_t *b);

void power_rgb_set_color(uint8_t ledChip_index, uint8_t red, uint8_t green, uint8_t blue)
{
    led_strip_set_rgb_pixel(&led_strip[1], ledChip_index, green, blue, red);
}

void power_rgb_color_change(uint8_t ledChip_index, uint8_t color)
{
    if(ledChip_index >= led_strip[1].ledChip_count)
        return;
    // 更新默认颜色（按电压模式用 + release 后立即生效）
    s_power_default_color[ledChip_index] = color;
    // 按键活动期间：只更新默认色，不写 expression，避免被 task_thread
    // 协议状态色覆盖按键提示
    if(s_key_active){
        return;
    }
    // 强制全亮模式：同时写入 expression，让 _rgb_led_work 闪烁任务接管
    // 按电压模式：不写 expression（保持 NONE），闪烁任务不工作
    //            否则闪烁任务会用 51 亮度的 expression 覆盖按电压 255 亮度绘制
    if(s_power_force_full){
        rgb_color_change(&led_strip[1], ledChip_index, color);
    }
}

void power_rgb_set_key_active(bool active)
{
    s_key_active = active;
}

void power_rgb_set_force_full(bool force_full)
{
    // 按键活动期间：拒绝切回按电压模式（保护按键提示不被抢占）
    if(s_key_active && !force_full){
        return;
    }
    s_power_force_full = force_full;
    if(!force_full){
        // 切换到按电压模式：关闭闪烁任务对本通道的影响
        for(int i = 0; i < led_strip[1].ledChip_count; i++){
            led_strip[1].expression[i].color_type = RGB_COLOR_NONE;
        }
    }
    // 立即按当前模式 + 当前电压重画，让状态变化立即可见
    power_rgb_voltage_display(s_current_voltage);
}

void power_update_cyle(uint8_t ledChip_index, uint16_t cyle)
{
    if(ledChip_index >= led_strip[1].ledChip_count)
        return;
    // 按键活动期间：不更新 cycle（防止 task_thread 把常亮改为闪烁）
    // 例如按键按下时设 cycle=888（常亮），task_thread 2 秒后设 cycle=500
    // （错误码 500ms 闪烁），会把按键提示变成"慢闪"
    if(s_key_active){
        return;
    }
    s_power_default_cycle[ledChip_index] = cyle;
    rgb_update_cyle(&led_strip[1], ledChip_index, cyle);
}

void power_rgb_set_brightness(uint8_t brightness)
{
    s_power_brightness = brightness;
}

// 从 RGB_COLOR 枚举解析出 (r,g,b) 原始 0-255 值
static void _power_resolve_color(uint8_t color_type, uint8_t *r, uint8_t *g, uint8_t *b)
{
    switch(color_type){
        case RGB_COLOR_RAD:    *r = 255; *g = 0;   *b = 0;   break;
        case RGB_COLOR_ORANGE: *r = 255; *g = 80;  *b = 0;   break;
        case RGB_COLOR_YELLOW: *r = 255; *g = 255; *b = 0;   break;
        case RGB_COLOR_GREEN:  *r = 0;   *g = 255; *b = 0;   break;
        case RGB_COLOR_BLUE:   *r = 0;   *g = 0;   *b = 255; break;
        case RGB_COLOR_PURPLE: *r = 255; *g = 0;   *b = 255; break;
        case RGB_COLOR_CYAN:   *r = 0;   *g = 255; *b = 255; break;
        case RGB_COLOR_WHITE:
        default:               *r = 255; *g = 255; *b = 255; break;
    }
}

// 电压降到 voltage_set_min 时，最后一颗灯保持的最低亮度（不全灭到 0）
// 宏定义见文件头部

void power_rgb_voltage_display(float voltage)
{
    s_current_voltage = voltage;
    // 强制全亮模式：由闪烁任务 (_rgb_led_work) 驱动灯珠，
    // 本函数不绘制，避免与闪烁逻辑冲突
    if(s_power_force_full){
        return;
    }

    // 计算每个灯与电源的比例值
    float voltage_set_max = 4.2, voltage_set_min = 3.3;
    float voltage_difference = voltage_set_max - voltage_set_min;               // 计算总差值
    float voltage_percent = voltage_difference / led_strip[1].ledChip_count;    // 计算每个灯从亮到灭的差值

    for(int i = 0; i < led_strip[1].ledChip_count; i++){
        // 取该灯默认颜色，未设置时为 NONE（白色）
        uint8_t color_type = s_power_default_color[i];
        if(color_type == RGB_COLOR_NONE || color_type == RGB_COLOR_OFF){
            color_type = RGB_COLOR_WHITE;
        }
        uint8_t r, g, b;
        _power_resolve_color(color_type, &r, &g, &b);
        // 应用全局亮度因子
        r = (r * s_power_brightness) / 255;
        g = (g * s_power_brightness) / 255;
        b = (b * s_power_brightness) / 255;

        // i=0 是电压最低时最后剩下的那颗灯：永远保持最低亮度（不全灭）
        if(i == 0){
            uint8_t scale;
            if(voltage >= voltage_set_min + voltage_percent){
                // 电压够高，灯 0 全亮
                scale = 255;
            } else if(voltage >= voltage_set_min){
                // 3.3V ~ (3.3+0.225)V 区间：渐变（不低于最低亮度）
                float voltage_percent_value = voltage - voltage_set_min;
                scale = (uint8_t)(255 * (voltage_percent_value / voltage_percent));
                if(scale < POWER_VOLTAGE_MIN_BRIGHTNESS){
                    scale = POWER_VOLTAGE_MIN_BRIGHTNESS;
                }
            } else {
                // 低于 3.3V：低电量警告——100% 亮度红色（覆盖默认颜色）
                _power_resolve_color(RGB_COLOR_RAD, &r, &g, &b);
                r = (r * s_power_brightness) / 255;
                g = (g * s_power_brightness) / 255;
                b = (b * s_power_brightness) / 255;
                scale = 255;  // 100% 亮度常亮（警告）
            }
            led_strip_set_rgb_pixel(&led_strip[1], 0,
                (g * scale) / 255,
                (b * scale) / 255,
                (r * scale) / 255);
            continue;
        }

        // 该灯不在电源显示范围内需要灭灯
        if(voltage < voltage_set_min + voltage_percent * i){
            led_strip_set_rgb_pixel(&led_strip[1], i, 0, 0, 0);
        } else if(voltage < voltage_set_min + voltage_percent * (i + 1)) {
            // 边界灯：渐变亮度（电压比例）
            float voltage_percent_value = voltage - (voltage_set_min + voltage_percent * i);
            uint8_t scale = (uint8_t)(255 * (voltage_percent_value / voltage_percent));
            led_strip_set_rgb_pixel(&led_strip[1], i,
                (g * scale) / 255,
                (b * scale) / 255,
                (r * scale) / 255);
        } else {
            // 完全亮起
            led_strip_set_rgb_pixel(&led_strip[1], i, g, b, r);
        }
    }
}
#endif