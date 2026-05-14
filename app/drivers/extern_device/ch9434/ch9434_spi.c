/**
 * @file ch9434_spi.c
 * @brief CH9434 SPI总线 - GPIO Bit-Bang实现
 *
 * 硬件SPI外设与CH9434不兼容，改用GPIO软件模拟SPI
 * 引脚: CS=18, SCK=17, MOSI(GPIO16->SDI)=16, MISO(GPIO15->SDO)=15
 */

#include "ch9434.h"
#include "ch9434_priv.h"
#include "os/os.h"
#include "os/os_mutex.h"

#include "driver/gpio.h"
#include "esp_rom_sys.h"  /* esp_rom_delay_us */

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
#undef SYS_LOG_DOMAIN
#define SYS_LOG_DOMAIN "CH9434_SPI"

/* ============================================================================
 * 硬件配置 (用户确认的引脚)
 * ============================================================================ */

/** @brief 软件CS GPIO */
#define CH9434_SPI_CS_GPIO       18

/** @brief SCK GPIO */
#define CH9434_SPI_SCK_GPIO      17

/** @brief MOSI (ESP32 -> CH9434 SDI) GPIO */
#define CH9434_SPI_MOSI_GPIO     16

/** @brief MISO (CH9434 SDO -> ESP32) GPIO */
#define CH9434_SPI_MISO_GPIO     15

/** @brief 每bit之间的额外延迟(nop数) - 平衡速度和可靠性 */
#define BIT_DELAY_NOP  1

/* ============================================================================
 * 模块状态
 * ============================================================================ */

bool s_is_initialized = false;

/** @brief SPI互斥锁(供外部模块诊断使用) */
os_mutex_t s_ch9434_lock;

/* 前向声明 */
static uint8_t _build_spi_cmd(uint8_t addr, uint8_t rw_bit);

/* ============================================================================
 * GPIO初始化
 * ============================================================================ */

static int _gpio_init(void)
{
    /* 配置CS为输出，初始为高 */
    gpio_config_t io_cs = {
        .intr_type = GPIO_INTR_DISABLE,
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = (1ULL << CH9434_SPI_CS_GPIO),
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
    };
    esp_err_t ret = gpio_config(&io_cs);
    if (ret != ESP_OK) {
        SYS_LOG_ERR("CS GPIO config failed: %d", ret);
        return CH9434_ERR_SPI;
    }
    gpio_set_level(CH9434_SPI_CS_GPIO, 1);

    /* 配置SCK为输出，初始为低 */
    gpio_config_t io_sck = {
        .intr_type = GPIO_INTR_DISABLE,
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = (1ULL << CH9434_SPI_SCK_GPIO),
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
    };
    ret = gpio_config(&io_sck);
    if (ret != ESP_OK) {
        SYS_LOG_ERR("SCK GPIO config failed: %d", ret);
        return CH9434_ERR_SPI;
    }
    gpio_set_level(CH9434_SPI_SCK_GPIO, 0);

    /* 配置MOSI为输出，初始为低 */
    gpio_config_t io_mosi = {
        .intr_type = GPIO_INTR_DISABLE,
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = (1ULL << CH9434_SPI_MOSI_GPIO),
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
    };
    ret = gpio_config(&io_mosi);
    if (ret != ESP_OK) {
        SYS_LOG_ERR("MOSI GPIO config failed: %d", ret);
        return CH9434_ERR_SPI;
    }
    gpio_set_level(CH9434_SPI_MOSI_GPIO, 0);

    /* 配置MISO为输入+上拉
     * CH9434的SDO引脚为开漏输出，必须依赖外部上拉才能拉高
     * ESP32内部上拉电阻(~45kΩ)足以满足SPI通讯需求
     */
    gpio_config_t io_miso = {
        .intr_type = GPIO_INTR_DISABLE,
        .mode = GPIO_MODE_INPUT,
        .pin_bit_mask = (1ULL << CH9434_SPI_MISO_GPIO),
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
    };
    ret = gpio_config(&io_miso);
    if (ret != ESP_OK) {
        SYS_LOG_ERR("MISO GPIO config failed: %d", ret);
        return CH9434_ERR_SPI;
    }

    SYS_LOG_INF("GPIO init OK (CS=%d SCK=%d MOSI=%d MISO=%d pull-up)",
                CH9434_SPI_CS_GPIO, CH9434_SPI_SCK_GPIO,
                CH9434_SPI_MOSI_GPIO, CH9434_SPI_MISO_GPIO);
    return CH9434_OK;
}

/* ============================================================================
 * SPI传输 (GPIO Bit-Bang)
 * ============================================================================ */

/**
 * @brief 构建SPI命令字节
 * 格式: addr | R/W (R/W at bit7)
 * 验证:
 *   全局寄存器 addr=0x41: write=0x41, read=0xC1
 *   全局寄存器 addr=0x48: write=0x48, read=0xC8
 *   UART寄存器 addr=0x07: write=0x87, read=0x07
 *   UART寄存器 addr=0x03(LCR): write=0x83, read=0x03
 */
static uint8_t _build_spi_cmd(uint8_t addr, uint8_t rw_bit)
{
    return addr | rw_bit;
}

/**
 * @brief 执行SPI传输 (GPIO Bit-Bang)
 *
 * CH9434时序要求 (Mode 0: CPOL=0, CPHA=0):
 *   - 时钟空闲为低电平
 *   - 数据在时钟上升沿采样 (第一个边沿)
 *   - 在时钟下降沿后数据变化
 *
 * 流程:
 *   1. CS拉低
 *   2. MOSI设置数据位
 *   3. 短延时
 *   4. SCK拉高 (上升沿，CH9434采样MOSI)
 *   5. 短延时
 *   6. 读取MISO
 *   7. SCK拉低
 *   8. 重复直到所有位传输完毕
 *   9. CS拉高
 *
 * @param tx_buf 发送数据
 * @param rx_buf 接收数据
 * @param len 数据长度
 * @return 0=成功，负值=失败
 */
static int _spi_transfer(const uint8_t *tx_buf, uint8_t *rx_buf, size_t len)
{
    if (!s_is_initialized) {
        return CH9434_ERR_NOT_INIT;
    }

    if (tx_buf == NULL || rx_buf == NULL || len == 0) {
        return CH9434_ERR_INVALID_ARG;
    }

    os_mutex_lock(&s_ch9434_lock, OS_WAIT_FOREVER);

    /* 拉低CS，启动传输 */
    gpio_set_level(CH9434_SPI_CS_GPIO, 0);

    for (size_t b = 0; b < len; b++) {
        uint8_t tx_byte = tx_buf[b];
        uint8_t rx_byte = 0;

        for (int bit = 7; bit >= 0; bit--) {
            /* MOSI设置数据位 */
            gpio_set_level(CH9434_SPI_MOSI_GPIO, (tx_byte >> bit) & 1);

            /* SCK拉高 - CH9434在上升沿采样 */
            gpio_set_level(CH9434_SPI_SCK_GPIO, 1);

            /* 至少一个nop确保时钟稳定 */
            __asm__ __volatile__("nop");

            /* 读取MISO */
            if (gpio_get_level(CH9434_SPI_MISO_GPIO)) {
                rx_byte |= (1U << bit);
            }

            /* SCK拉低 */
            gpio_set_level(CH9434_SPI_SCK_GPIO, 0);

            /* bit间隔额外延时 */
            for (int d = 0; d < BIT_DELAY_NOP; d++) {
                __asm__ __volatile__("nop");
            }
        }

        rx_buf[b] = rx_byte;

        /* 每字节后微秒级延时，让WDT有机会喂狗（不触发任务调度，避免调度器状态被频繁切换破坏） */
        os_thread_sleep(1);
    }

    /* 拉高CS，结束传输 */
    gpio_set_level(CH9434_SPI_CS_GPIO, 1);

    os_mutex_unlock(&s_ch9434_lock);

    return CH9434_OK;
}

/* ============================================================================
 * 公共SPI函数
 * ============================================================================ */

int ch9434_spi_init(uint32_t spi_freq)
{
    (void)spi_freq;  /* bit-bang不使用预设频率 */

    if (s_is_initialized) {
        SYS_LOG_WRN("CH9434 already initialized");
        return CH9434_OK;
    }

    /* GPIO初始化 */
    int ret = _gpio_init();
    if (ret != CH9434_OK) {
        return ret;
    }

    /* 创建互斥锁 */
    if (!os_mutex_is_valid(&s_ch9434_lock)) {
        os_mutex_create(&s_ch9434_lock);
    }

    s_is_initialized = true;

    SYS_LOG_INF("Bit-Bang SPI init OK (CS=%d SCK=%d MOSI=%d MISO=%d)",
                CH9434_SPI_CS_GPIO, CH9434_SPI_SCK_GPIO,
                CH9434_SPI_MOSI_GPIO, CH9434_SPI_MISO_GPIO);

    return CH9434_OK;
}

int ch9434_spi_deinit(void)
{
    if (!s_is_initialized) {
        return CH9434_OK;
    }

    /* 释放GPIO */
    gpio_reset_pin(CH9434_SPI_CS_GPIO);
    gpio_reset_pin(CH9434_SPI_SCK_GPIO);
    gpio_reset_pin(CH9434_SPI_MOSI_GPIO);
    gpio_reset_pin(CH9434_SPI_MISO_GPIO);

    if (os_mutex_is_valid(&s_ch9434_lock)) {
        os_mutex_delete(&s_ch9434_lock);
    }

    s_is_initialized = false;

    return CH9434_OK;
}

/* ============================================================================
 * 寄存器操作
 * ============================================================================ */

/**
 * @brief 写入单个寄存器
 * @note CH9434要求: 命令字节 + 数据字节在同一CS脉冲内完成
 */
int ch9434_reg_write(uint8_t uart_idx, uint8_t reg_offset, uint8_t value)
{
    uint8_t addr = CH9434_UART_BASE(uart_idx) | (reg_offset & 0x0F);
    uint8_t cmd = _build_spi_cmd(addr, CH9434_REG_OP_WRITE);
    uint8_t tx_buf[2] = {cmd, value};
    uint8_t rx_buf[2] = {0};

    int ret = _spi_transfer(tx_buf, rx_buf, 2);
    (void)rx_buf;
    return ret;
}

/**
 * @brief 读取单个寄存器
 * @note CH9434要求: 命令字节 + 伪字节在同一CS脉冲内完成
 */
int ch9434_reg_read(uint8_t uart_idx, uint8_t reg_offset, uint8_t *value)
{
    if (value == NULL) {
        return CH9434_ERR_INVALID_ARG;
    }

    uint8_t addr = CH9434_UART_BASE(uart_idx) | (reg_offset & 0x0F);
    uint8_t cmd = _build_spi_cmd(addr, CH9434_REG_OP_READ);
    uint8_t tx_buf[2] = {cmd, 0x00};
    uint8_t rx_buf[2] = {0};

    int ret = _spi_transfer(tx_buf, rx_buf, 2);
    if (ret == CH9434_OK) {
        *value = rx_buf[1];
    }
    return ret;
}

/**
 * @brief Burst写入多个连续寄存器（原子操作，CS保持低）
 */
int ch9434_reg_burst_write(uint8_t uart_idx, uint8_t start_reg, const uint8_t *data, uint8_t len)
{
    if (data == NULL || len == 0) {
        return CH9434_ERR_INVALID_ARG;
    }

    uint8_t *tx_buf = (uint8_t *)os_malloc(len + 1);
    uint8_t *rx_buf = (uint8_t *)os_malloc(len + 1);
    if (tx_buf == NULL || rx_buf == NULL) {
        os_free(tx_buf);
        os_free(rx_buf);
        return CH9434_ERR_SPI;
    }

    uint8_t addr = CH9434_UART_BASE(uart_idx) | (start_reg & 0x0F);
    tx_buf[0] = _build_spi_cmd(addr, CH9434_REG_OP_WRITE);
    for (uint8_t i = 0; i < len; i++) {
        tx_buf[i + 1] = data[i];
    }

    int ret = _spi_transfer(tx_buf, rx_buf, len + 1);

    os_free(tx_buf);
    os_free(rx_buf);

    return ret;
}

/**
 * @brief Burst读取多个连续寄存器
 */
int ch9434_reg_burst_read(uint8_t uart_idx, uint8_t start_reg, uint8_t *buf, uint8_t len)
{
    if (buf == NULL || len == 0) {
        return CH9434_ERR_INVALID_ARG;
    }

    uint8_t *tx_buf = (uint8_t *)os_malloc(len + 1);
    uint8_t *rx_buf = (uint8_t *)os_malloc(len + 1);
    if (tx_buf == NULL || rx_buf == NULL) {
        os_free(tx_buf);
        os_free(rx_buf);
        return CH9434_ERR_SPI;
    }

    uint8_t addr = CH9434_UART_BASE(uart_idx) | (start_reg & 0x0F);
    tx_buf[0] = _build_spi_cmd(addr, CH9434_REG_OP_READ);
    for (uint8_t i = 1; i < len + 1; i++) {
        tx_buf[i] = 0x00;
    }

    int ret = _spi_transfer(tx_buf, rx_buf, len + 1);

    if (ret == CH9434_OK) {
        for (uint8_t i = 0; i < len; i++) {
            buf[i] = rx_buf[i + 1];
        }
    }

    os_free(tx_buf);
    os_free(rx_buf);

    return ret;
}

/* ============================================================================
 * 全局寄存器访问（0x40-0x7F）
 * ============================================================================ */

/**
 * @brief 直接SPI传输（用于全局寄存器访问）
 */
static uint8_t _spi_transfer_raw(uint8_t cmd, uint8_t data)
{
    if (!s_is_initialized) {
        return 0xFF;
    }

    uint8_t tx_buf[2] = {cmd, data};
    uint8_t rx_buf[2] = {0};

    _spi_transfer(tx_buf, rx_buf, 2);

    return rx_buf[1];
}

int ch9434_global_reg_write(uint8_t addr, uint8_t value)
{
    uint8_t cmd = _build_spi_cmd(addr, CH9434_REG_OP_WRITE);
    _spi_transfer_raw(cmd, value);
    return CH9434_OK;
}

int ch9434_global_reg_read(uint8_t addr, uint8_t *value)
{
    if (value == NULL) {
        return CH9434_ERR_INVALID_ARG;
    }
    uint8_t cmd = _build_spi_cmd(addr, CH9434_REG_OP_READ);
    *value = _spi_transfer_raw(cmd, 0x00);
    return CH9434_OK;
}
