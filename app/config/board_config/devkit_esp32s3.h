#if (CONFIG_BOARD_NAME_DEVKIT_ESP32S3)

#define CONFIG_IDF_TARGET "esp32s3" /* 警告：请使用命令 idf.py set-target <参数> 选择对应的平台 */

static cfg_board_t const s_cfg_board_default = {
    /* 控制台串口 */
    .uart_console = {
        .pin_txd = {255, _GPIO_DIR_OUT, _GPIO_PUD_PULL_UP},
        .pin_rxd = {255, _GPIO_DIR_IN, _GPIO_PUD_PULL_UP},
        .id = UART_NUM_0,
        .irq_prior = 0,
        .br = 115200,
    },

    /* 启动按键 */
    .key_boot = {
        .pin = 0,    // 用于切换灯效
        .en_lev = 0, // 用于切换灯效
    },
};

#endif
