#if (CONFIG_BOARD_NAME_SESRST_ESP32C3)

#define CONFIG_IDF_TARGET "esp32c3" /* 警告：请使用命令 idf.py set-target <参数> 选择对应的平台 */

static cfg_board_t const s_cfg_board_default = {
    .firmware_str = PRODUCT_ID,
    .platform_str = CONFIG_IDF_TARGET,
    .board_name = "sertrfelrs_esp32c3",

    /* 数据透传串口 */
    .uart_fc = {
        .pin_txd = {21, _GPIO_DIR_OUT, _GPIO_PUD_PULL_UP},
        .pin_rxd = {20, _GPIO_DIR_IN, _GPIO_PUD_PULL_UP},
        .id = UART_NUM_1,
        .irq_prior = 24,
        .br = 115200,
    },

    /* ISP 控制脚 */
    .io_isp = {
        .nrst = 4,  // 复位控制引脚
        .boot0 = 5, // boot0 控制引脚
    },

    .led_spi = {
        .bat_led_pin[0] = 8,
        .bat_led_pin[1] = 2,
    },

    .led_total = {
        .rgb_one_led[0].pin = 8,
        .rgb_one_led[0].led_count = 2,  // 无线状态灯

        .rgb_one_pin_count = 1,
    },
    .key_mode_switch = {.pin  = 0,.en_lev = 1},
    .fc_boot = {.pin = 0, .en_lev = 0},  
    .fc_reset = {.pin = ~0, .en_lev = 1}, 

    .usb_switch = {.pin = 0, .en_lev = 1},

    .fc_reset_mode = 0,
};

#endif
