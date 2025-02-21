#if (CONFIG_BOARD_NAME_DEVKIT_ESP32S3)

#define CONFIG_IDF_TARGET "esp32s3" /* 警告：请使用命令 idf.py set-target <参数> 选择对应的平台 */

static cfg_board_t const s_cfg_board_default = {
    .firmware_str = PRODUCT_ID,
    .platform_str = CONFIG_IDF_TARGET,
    .board_name = "ESP32-S3-Devkitc",
    /* 控制台串口 */
    .uart_console = {
        .pin_txd = {255, _GPIO_DIR_OUT, _GPIO_PUD_PULL_UP},
        .pin_rxd = {255, _GPIO_DIR_IN, _GPIO_PUD_PULL_UP},
        .id = UART_NUM_0,
        .irq_prior = 0,
        .br = 115200,
    },

    /* 启动按键 */
    .key_reset = {
        .pin = 0,    // 用于切换灯效
        .en_lev = 0, // 用于切换灯效
    },

    .led_spi = {
        .spi_id = SPI2_HOST,           // 模拟 PWM 用的 SPI
        .strip_pin = {18, ~0, ~0, ~0}, // 用于驱动灯带的输出引脚
        .bat_led_pin = ~0,             // 用于指示电池电量的 LED 灯，非 ~0 表示有效
        .rf_status_pin = ~0,           // 板上用于指示状态的 RGB 灯珠，非 ~0 表示有效
    },
};

#endif
