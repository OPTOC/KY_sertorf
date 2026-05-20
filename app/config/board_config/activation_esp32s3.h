#if (CONFIG_BOARD_NAME_ACTIVATION_ESP32S3)

#define CONFIG_IDF_TARGET "esp32s3" /* 警告：请使用命令 idf.py set-target <参数> 选择对应的平台 */

static cfg_board_t const s_cfg_board_default = {
    .firmware_str = PRODUCT_ID,
    .platform_str = CONFIG_IDF_TARGET,
    .board_name = "sertrf_esp32s3",

    /* 数据透传串口 */
    .uart_fc = {
        .pin_txd = {8, _GPIO_DIR_OUT, _GPIO_PUD_PULL_UP},
        .pin_rxd = {21, _GPIO_DIR_IN, _GPIO_PUD_PULL_UP},
        .id = UART_NUM_1,
        .irq_prior = 24,
        .br = 115200,
    },

    /* QC 测试串口（ACTIVATOR 协议） */
    .uart_qc = {
        .pin_txd = {17, _GPIO_DIR_OUT, _GPIO_PUD_PULL_UP},
        .pin_rxd = {18, _GPIO_DIR_IN, _GPIO_PUD_PULL_UP},
        .id = UART_NUM_2,
        .irq_prior = 20,
        .br = 115200,
    },

    /* ISP 控制脚 */
    .io_isp = {
        .nrst = 4,  // 复位控制引脚
        .boot0 = 5, // boot0 控制引脚
    },

    .led_spi = {
        .bat_led_pin[0] = 9,
        .bat_led_pin[1] = 1,
    },

    .led_total = {
        .rgb_one_led[0].pin = 48,
        .rgb_one_led[0].led_count = 1,  // 无线状态灯
        .rgb_one_led[1].pin = 4,
        .rgb_one_led[1].led_count = 4,  // 飞控电源状态灯

        .rgb_one_pin_count = 2,
    },

    .key_mode_switch = {.pin  = 35,.en_lev = 1},
    .fc_boot = {.pin = 6, .en_lev = 0},  
    .fc_reset = {.pin = ~0, .en_lev = 0}, 
    .usb_switch = {.pin = 18, .en_lev = 1},

    .fc_reset_mode = 0, // 飞控复位模式，0表示软复位 1表示硬复位
    .enableModuleTerminal = 1,  // 0表示不开启，1表示开启
};

#endif
