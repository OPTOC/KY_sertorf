/**
 * @file ch9434.c
 * @brief CH9434 核心驱动实现 - 初始化、芯片检测
 */

#include "ch9434.h"
#include "ch9434_priv.h"
#include "sys_log.h"
#include "os/os.h"

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
#undef SYS_LOG_DOMAIN
#define SYS_LOG_DOMAIN "CH9434"

/* ============================================================================
 * 内部变量
 * ============================================================================ */

static bool s_is_ready = false;

/* ============================================================================
 * 内部函数
 * ============================================================================ */

/**
 * @brief 等待芯片稳定
 */
static void _wait_chip_ready(void)
{
    /* CH9434上电需要稳定时间，但不能用阻塞delay，否则WDT超时 */
    /* 使用多次短yield代替 */
    for (int i = 0; i < 5; i++) {
        os_thread_sleep(10);  /* 5ms总延迟，每次yield让WDT有机会喂狗 */
    }
}

/**
 * @brief 检测芯片是否正常响应
 * 通过写入SCR并读回来验证
 * @return true=正常，false=异常
 */
static bool _check_chip_communication(void)
{
    uint8_t uart_idx = 0;

    /* 测试SCR暂存寄存器读写一致性 */
    uint8_t scr_orig = 0;
    int ret = ch9434_reg_read(uart_idx, CH9434_REG_SCR, &scr_orig);
    CH9434_DBG("SCR read: ret=%d val=0x%02X", ret, scr_orig);
    if (ret != CH9434_OK) {
        SYS_LOG_WRN("SCR read failed, SPI communication error");
        return false;
    }
    if (scr_orig == 0xFF) {
        /* 0xFF 表示 CH9434 SDO (MISO) 没有正确上拉到高电平
         * CH9434 的 SDO 引脚实际为开漏输出，必须外接上拉电阻 (4.7kΩ)
         * ESP32 内部上拉 (~45kΩ) 太弱，无法有效拉高
         * 否则 SDO 无法拉高，导致 ESP32 读到浮动低电平（显示为 0xFF）
         *
         * 解决方案: 在 MISO (GPIO16) 与 CH9434 SDO 之间串联 4.7kΩ 上拉电阻到 3.3V
         */
        SYS_LOG_WRN("========================================");
        SYS_LOG_WRN("[CH9434] FATAL: All SPI reads return 0xFF");
        SYS_LOG_WRN("========================================");
        SYS_LOG_WRN("[CH9434] Root cause: CH9434 SDO (MISO) is open-drain");
        SYS_LOG_WRN("[CH9434] ESP32 internal pull-up (~45kR) is too weak");
        SYS_LOG_WRN("[CH9434] Fix: Add 4.7kOhm EXTERNAL pull-up resistor on MISO to 3.3V");
        SYS_LOG_WRN("[CH9434] Internal pull-up alone is NOT sufficient");
        SYS_LOG_WRN("========================================");
        return false;
    }

    /* 写入测试值 0x5A 到 SCR */
    ret = ch9434_reg_write(uart_idx, CH9434_REG_SCR, 0x5A);
    CH9434_DBG("SCR write 0x5A: ret=%d", ret);
    if (ret != CH9434_OK) {
        return false;
    }

    /* 读回验证 */
    uint8_t scr_read = 0;
    ret = ch9434_reg_read(uart_idx, CH9434_REG_SCR, &scr_read);
    CH9434_DBG("SCR read back: ret=%d val=0x%02X", ret, scr_read);
    if (ret != CH9434_OK || scr_read != 0x5A) {
        SYS_LOG_WRN("SCR mismatch: wrote=0x5A read=0x%02X", scr_read);
        /* 恢复原始值 */
        ch9434_reg_write(uart_idx, CH9434_REG_SCR, scr_orig);
        return false;
    }

    /* 写入测试值 0xA5 */
    ret = ch9434_reg_write(uart_idx, CH9434_REG_SCR, 0xA5);
    if (ret != CH9434_OK) {
        ch9434_reg_write(uart_idx, CH9434_REG_SCR, scr_orig);
        return false;
    }

    ret = ch9434_reg_read(uart_idx, CH9434_REG_SCR, &scr_read);
    if (ret != CH9434_OK || scr_read != 0xA5) {
        SYS_LOG_WRN("SCR mismatch: wrote=0xA5 read=0x%02X", scr_read);
        ch9434_reg_write(uart_idx, CH9434_REG_SCR, scr_orig);
        return false;
    }

    /* 恢复原始值 */
    ret = ch9434_reg_write(uart_idx, CH9434_REG_SCR, scr_orig);
    if (ret != CH9434_OK) {
        return false;
    }

    SYS_LOG_INF("SCR verify: OK (0x%02X -> 0x5A -> 0xA5 -> 0x%02X)", scr_orig, scr_read);
    return true;
}

/**
 * @brief 配置芯片时钟模式
 * @note 使用外部晶振32MHz配置，CLK_CTRL = 0xCD (MOD=01外部晶振, XT_EN=1, DIV=0)
 *      时钟频率 = 32MHz / (DIV+1) = 32MHz
 *      波特率除数: divisor = 32000000 / (baud * 16)
 *      例如 115200: divisor = 32000000 / 1843200 ≈ 17
 */
static int _init_clk_mode(void)
{
    /* CH9434上电默认使用内部振荡器，不需要显式配置时钟模式
     * 外部晶振模式需要芯片已上电且晶振已连接
     * 本驱动先使用内部振荡器，确保芯片能正常通讯
     *
     * CLK_CTRL (0x48) 寄存器:
     *   bit7 = 是否启用倍频率
     *   bit6 = XT_EN: 外部晶振使能
     *   bit4:0 = DIV: 分频系数
     *
     * 上电默认: MOD=00(内部振荡器, ~48MHz), DIV=0
     * 内部振荡器波特率: divisor = 48000000 / (baud * 16)
     *
     * 注意: 配置外部晶振需要先确保晶振已连接并稳定
     * 本函数不修改时钟模式，保持芯片默认配置
     */
    uint8_t clk_val = 0;
    int ret = ch9434_global_reg_read(CH9434_REG_CLK_CTRL, &clk_val);
    CH9434_DBG("CLK_CTRL read: ret=%d val=0x%02X", ret, clk_val);
    if (ret != CH9434_OK) {
        SYS_LOG_WRN("CLK_CTRL read failed: %d", ret);
        return ret;
    }

    SYS_LOG_INF("Clock mode: 0x%02X (default internal oscillator)", clk_val);

    /* 等待芯片内部时钟稳定 */
    os_thread_sleep(10);

    return CH9434_OK;
}

/* ============================================================================
 * 公共API
 * ============================================================================ */

int ch9434_init(uint32_t spi_freq)
{
    if (spi_freq == 0) {
        spi_freq = CH9434_SPI_DEFAULT_FREQ;
    }

    /* 初始化SPI总线 */
    int ret = ch9434_spi_init(spi_freq);
    if (ret != CH9434_OK) {
        return ret;
    }

    /* 等待芯片稳定 */
    _wait_chip_ready();

    // /* 初始化时钟模式 (默认使用内部振荡器) */
    // ret = _init_clk_mode();
    // if (ret != CH9434_OK) {
    //     SYS_LOG_WRN("Clock mode init warning: %d", ret);
    // }
    /* 初始化时钟模式 （开启外部晶振）*/
    ret = _init_clk_mode();
    if (ret != CH9434_OK) {
        SYS_LOG_WRN("Clock mode init warning: %d", ret);
    }
    /* 检测芯片通讯 */
    s_is_ready = _check_chip_communication();
    if (!s_is_ready) {
        s_is_ready = false;
        return CH9434_ERR_NOT_READY;
    }

    SYS_LOG_INF("CH9434 init OK");
    return CH9434_OK;
}

int ch9434_deinit(void)
{
    s_is_ready = false;
    return ch9434_spi_deinit();
}

bool ch9434_is_ready(void)
{
    return s_is_ready;
}