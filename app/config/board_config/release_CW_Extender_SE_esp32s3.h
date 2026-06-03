#if (CONFIG_BOARD_NAME_EXTESE_ESP32S3)

#define CONFIG_IDF_TARGET "esp32s3" /* 警告：请使用命令 idf.py set-target <参数> 选择对应的平台 */

static cfg_board_t const s_cfg_board_default = {
    .firmware_str = PRODUCT_ID,
    .platform_str = CONFIG_IDF_TARGET,
    .board_name = "CoreWing_Extender_SE",

    /* 数据透传串口 */
    .uart_fc = {
        .pin_txd = {8, _GPIO_DIR_OUT, _GPIO_PUD_PULL_UP},
        .pin_rxd = {21, _GPIO_DIR_IN, _GPIO_PUD_PULL_UP},
        .id = UART_NUM_1,
        .irq_prior = 24,
        .br = 115200,
    },

    .led_spi = {
        .bat_led_pin[0] = 9,
        .bat_led_pin[1] = 1,
    },

    .led_total = {
        .rgb_one_led[0].pin = 9,
        .rgb_one_led[0].led_count = 2,  // 无线状态灯

        .rgb_one_led[1].pin = 4,
        .rgb_one_led[1].led_count = 4,  // 飞控电源状态灯

        .rgb_one_pin_count = 2,
    },

    .key_mode_switch = {.pin  = 0,.en_lev = 1},
    .fc_boot = {.pin = 0, .en_lev = 0},
    .fc_reset = {.pin = ~0, .en_lev = 1},

    .usb_switch = {.pin = 0, .en_lev = 1},

    .fc_reset_mode = 0,

    .hardware_version = 0x01,
    .software_version = 0x02,
    .product_identification = 0xc3,
    .equipment_manufacturer = 0x32,

    .enableModuleTerminal = 0, // 关闭 shell 终端功能
};

#endif
