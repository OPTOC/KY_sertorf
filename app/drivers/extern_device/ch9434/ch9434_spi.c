/**
 * @file ch9434_spi.c
 * @brief CH9434M SPI 底层通信实现
 * @version 1.0
 * @date 2026-05-14
 *
 * 实现 SPI 总线初始化、寄存器读写操作
 * 参考 CH9434.C 中的 SPI 通信模式: CS 低有效、MSB first、Mode 0
 */

#include "ch9434_priv.h"
#include "ch9434.h"
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_rom_sys.h"
#include "sys_log.h"
#include "os/os.h"

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
#undef SYS_LOG_DOMAIN
#define SYS_LOG_DOMAIN "CH9434_SPI"

/* ============================================================================
 * 静态变量
 * ============================================================================ */

/** @brief 全局设备管理器实例 */
static struct {
    ch9434_device_t *devices[CH9434_MAX_DEVICES];
    uint8_t device_count;
    os_mutex_t lock;
    bool is_initialized;
    uint32_t sys_frequency;    /* 系统主频 (Hz)，根据时钟配置计算 */
    uint32_t osc_xt_frequency; /* 外部晶振频率 (Hz) */
} s_manager = {
    .is_initialized = false,
    .sys_frequency = CH9434_SYS_FREQUENCY,
    .osc_xt_frequency = CH9434_DEFAULT_XT_FREQ,
};

/** @brief SPI 传输事务配置 */
static spi_device_interface_config_t s_spi_dev_cfg = {
    .clock_speed_hz = CH9434_DEFAULT_SPI_FREQ,
    .mode = CH9434_DEFAULT_SPI_MODE,
    .spics_io_num = -1,  /* CS 由软件控制 */
    .queue_size = 7,
    .flags = SPI_DEVICE_NO_DUMMY,
};

/** @brief 当前设备的 SPI 句柄 (单设备模式下) */
static spi_device_handle_t s_spi_hdl = NULL;

/** @brief SPI 总线是否已初始化 */
static bool s_spi_bus_initialized = false;

/** @brief 当前设备的 CS GPIO 引脚 */
static int s_cs_gpio = -1;

/* ============================================================================
 * 内部函数声明
 * ============================================================================ */

static int _check_device_valid(ch9434_device_t *device);
static int _device_manager_lock(void);
static int _device_manager_unlock(void);

/* ============================================================================
 * US 延时实现
 * ============================================================================ */

/**
 * @brief US 延时函数
 * @note 参考 CH9434.C 中的 CH9434_US_DELAY() 实现
 *       使用 esp_rom_delay_us 实现精确延时
 */
void ch9434_us_delay(void)
{
    /* 延时约 1.5us，参考 CH9434.C 中的实现 */
    esp_rom_delay_us(2);
}

/* ============================================================================
 * SPI 片选控制
 * ============================================================================ */

/**
 * @brief SPI 片选拉低 (使能 CH9434 芯片)
 */
void ch9434_spi_cs_low(void)
{
    if (s_cs_gpio >= 0) {
        gpio_set_level(s_cs_gpio, 0);
    }
}

/**
 * @brief SPI 片选拉高 (禁用 CH9434 芯片)
 */
void ch9434_spi_cs_high(void)
{
    if (s_cs_gpio >= 0) {
        gpio_set_level(s_cs_gpio, 1);
    }
}

/**
 * @brief SPI 单字节传输
 * @param tx_data 发送的数据
 * @return 接收到的数据
 */
uint8_t ch9434_spi_transfer_byte(uint8_t tx_data)
{
    if (!s_spi_hdl) {
        return 0xFF;
    }

    spi_transaction_t t = {
        .flags = 0,
        .cmd = 0,
        .addr = 0,
        .length = 8,
        .rxlength = 8,
        .tx_buffer = &tx_data,
        .rx_buffer = &tx_data,
    };

    spi_device_transmit(s_spi_hdl, &t);

    /* 参考 CH9434.C，在每个字节传输后插入 US 延时 */
    ch9434_us_delay();

    return tx_data;
}

/* ============================================================================
 * 设备管理器实现
 * ============================================================================ */

/**
 * @brief 设备管理器加锁
 */
static int _device_manager_lock(void)
{
    if (!s_manager.is_initialized) {
        return CH9434_ERR_NOT_INIT;
    }
    os_mutex_lock(&s_manager.lock, OS_WAIT_FOREVER);
    return CH9434_OK;
}

/**
 * @brief 设备管理器解锁
 */
static int _device_manager_unlock(void)
{
    if (!s_manager.is_initialized) {
        return CH9434_ERR_NOT_INIT;
    }
    os_mutex_unlock(&s_manager.lock);
    return CH9434_OK;
}

/**
 * @brief 检查设备是否有效
 */
static int _check_device_valid(ch9434_device_t *device)
{
    if (!device) {
        return CH9434_ERR_INVALID_ARG;
    }
    if (!device->is_initialized) {
        return CH9434_ERR_NOT_INIT;
    }
    return CH9434_OK;
}

void ch9434_manager_init(void)
{
    if (s_manager.is_initialized) {
        return;
    }

    memset(&s_manager, 0, sizeof(s_manager));
    os_mutex_create(&s_manager.lock);
    s_manager.sys_frequency = CH9434_SYS_FREQUENCY;
    s_manager.osc_xt_frequency = CH9434_DEFAULT_XT_FREQ;
    s_manager.is_initialized = true;

    SYS_LOG_INF("CH9434 manager initialized");
}

int ch9434_manager_register(const ch9434_spi_config_t *spi_config)
{
    if (!spi_config) {
        SYS_LOG_WRN("Invalid SPI config");
        return CH9434_ERR_INVALID_ARG;
    }

    if (!s_manager.is_initialized) {
        ch9434_manager_init();
    }

    os_mutex_lock(&s_manager.lock, OS_WAIT_FOREVER);

    /* 查找空闲槽位 */
    int device_id = -1;
    for (int i = 0; i < CH9434_MAX_DEVICES; i++) {
        if (s_manager.devices[i] == NULL) {
            device_id = i;
            break;
        }
    }

    if (device_id < 0) {
        os_mutex_unlock(&s_manager.lock);
        SYS_LOG_WRN("No free device slot");
        return CH9434_ERR_MAX_DEVICES;
    }

    /* 分配设备实例 */
    ch9434_device_t *device = (ch9434_device_t *)calloc(1, sizeof(ch9434_device_t));
    if (!device) {
        os_mutex_unlock(&s_manager.lock);
        SYS_LOG_WRN("Memory allocation failed");
        return CH9434_ERR_NO_MEM;
    }

    /* 分配内部数据 */
    device->internal = (ch9434_internal_t *)calloc(1, sizeof(ch9434_internal_t));
    if (!device->internal) {
        free(device);
        os_mutex_unlock(&s_manager.lock);
        SYS_LOG_WRN("Internal data allocation failed");
        return CH9434_ERR_NO_MEM;
    }

    device->device_id = device_id;

    /* 初始化设备 */
    int ret = ch9434_init(device, spi_config);
    if (ret != CH9434_OK) {
        free(device->internal);
        free(device);
        os_mutex_unlock(&s_manager.lock);
        SYS_LOG_WRN("Device initialization failed: %d", ret);
        return ret;
    }

    s_manager.devices[device_id] = device;
    s_manager.device_count++;

    os_mutex_unlock(&s_manager.lock);

    SYS_LOG_INF("Device %d registered (SPI%d, CS=%d)", device_id,
                spi_config->spi_host, spi_config->cs_gpio);

    return device_id;
}

int ch9434_manager_unregister(uint8_t device_id)
{
    if (device_id >= CH9434_MAX_DEVICES) {
        return CH9434_ERR_INVALID_ARG;
    }

    os_mutex_lock(&s_manager.lock, OS_WAIT_FOREVER);

    ch9434_device_t *device = s_manager.devices[device_id];
    if (!device) {
        os_mutex_unlock(&s_manager.lock);
        SYS_LOG_WRN("Device %d not found", device_id);
        return CH9434_ERR_NOT_INIT;
    }

    /* 反初始化设备 */
    ch9434_deinit(device);

    /* 释放内存 */
    if (device->internal) {
        free(device->internal);
    }
    free(device);

    s_manager.devices[device_id] = NULL;
    s_manager.device_count--;

    os_mutex_unlock(&s_manager.lock);

    SYS_LOG_INF("Device %d unregistered", device_id);

    return CH9434_OK;
}

ch9434_device_t* ch9434_manager_get_device(uint8_t device_id)
{
    if (device_id >= CH9434_MAX_DEVICES) {
        return NULL;
    }
    return s_manager.devices[device_id];
}

uint8_t ch9434_manager_get_device_count(void)
{
    return s_manager.device_count;
}

/* ============================================================================
 * SPI 总线初始化
 * ============================================================================ */

/**
 * @brief 初始化 SPI 总线和设备
 * @param device 设备实例
 * @param spi_config SPI 配置
 * @return 成功返回 CH9434_OK
 */
int ch9434_init(ch9434_device_t *device, const ch9434_spi_config_t *spi_config)
{
    if (!device || !spi_config) {
        return CH9434_ERR_INVALID_ARG;
    }

    ch9434_internal_t *internal = device->internal;
    if (!internal) {
        return CH9434_ERR_NO_MEM;
    }

    /* 保存配置 */
    internal->spi_host = spi_config->spi_host;
    internal->cs_gpio = spi_config->cs_gpio;
    s_cs_gpio = spi_config->cs_gpio;

    /* 初始化 CS 引脚为输出，初始高电平 */
    gpio_config_t cs_conf = {
        .pin_bit_mask = (1ULL << spi_config->cs_gpio),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cs_conf);
    gpio_set_level(spi_config->cs_gpio, 1);  /* CS 默认高电平 */

    /* 初始化互斥锁 */
    os_mutex_create(&internal->lock);

    /* 配置 SPI 总线 */
    spi_bus_config_t buscfg = {
        .mosi_io_num = spi_config->mosi_gpio,
        .miso_io_num = spi_config->miso_gpio,
        .sclk_io_num = spi_config->sck_gpio,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 256,
    };

    esp_err_t ret;
    if (!s_spi_bus_initialized) {
        ret = spi_bus_initialize(spi_config->spi_host, &buscfg, SPI_DMA_CH_AUTO);
        if (ret != ESP_OK) {
            SYS_LOG_WRN("SPI bus init failed: 0x%x", ret);
            return CH9434_ERR_INIT_FAILED;
        }
        s_spi_bus_initialized = true;
        internal->driver_installed = true;
    } else {
        /* SPI 总线已初始化，直接添加设备 */
        internal->driver_installed = false;
    }

    /* 配置 SPI 设备 */
    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = spi_config->spi_freq ? spi_config->spi_freq : CH9434_DEFAULT_SPI_FREQ,
        .mode = spi_config->spi_mode < 4 ? spi_config->spi_mode : CH9434_DEFAULT_SPI_MODE,
        .spics_io_num = -1,  /* CS 由软件控制 */
        .queue_size = 7,
        .flags = SPI_DEVICE_NO_DUMMY,
    };

    ret = spi_bus_add_device(spi_config->spi_host, &devcfg, &s_spi_hdl);
    if (ret != ESP_OK) {
        SYS_LOG_WRN("SPI device add failed: 0x%x", ret);
        return CH9434_ERR_INIT_FAILED;
    }

    /* 初始化统计计数器 */
    internal->tx_count = 0;
    internal->rx_count = 0;
    internal->error_count = 0;
    internal->comm_fail_count = 0;

    device->is_initialized = true;
    device->is_comm_ok = false;

    SYS_LOG_INF("CH9434 initialized (SPI%d, CS=%d, freq=%d)",
                spi_config->spi_host, spi_config->cs_gpio,
                spi_config->spi_freq ? spi_config->spi_freq : CH9434_DEFAULT_SPI_FREQ);

    return CH9434_OK;
}

/**
 * @brief 反初始化设备
 */
void ch9434_deinit(ch9434_device_t *device)
{
    if (!device || !device->internal) {
        return;
    }

    ch9434_internal_t *internal = device->internal;

    if (s_spi_hdl && internal->driver_installed) {
        spi_bus_remove_device(s_spi_hdl);
        s_spi_hdl = NULL;
    }

    if (s_spi_bus_initialized && internal->driver_installed) {
        spi_bus_free(internal->spi_host);
        s_spi_bus_initialized = false;
    }

    os_mutex_delete(&internal->lock);

    device->is_initialized = false;
    device->is_comm_ok = false;

    SYS_LOG_INF("CH9434 deinitialized");
}

/**
 * @brief 检查设备通信是否正常
 */
bool ch9434_is_comm_ok(ch9434_device_t *device)
{
    if (!device || !device->is_initialized) {
        return false;
    }
    return device->is_comm_ok;
}

/* ============================================================================
 * 寄存器读写操作
 * ============================================================================ */

/**
 * @brief 读取寄存器
 * @param device 设备实例
 * @param addr 寄存器地址
 * @return 读取的数据
 */
uint8_t ch9434_reg_read(ch9434_device_t *device, uint8_t addr)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return 0xFF;
    }

    ch9434_internal_t *internal = device->internal;
    os_mutex_lock(&internal->lock, OS_WAIT_FOREVER);

    ch9434_spi_cs_low();
    uint8_t cmd = CH9434_REG_OP_READ | (addr & 0x7F);
    ch9434_us_delay();
    uint8_t ret_data = ch9434_spi_transfer_byte(cmd);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    uint8_t read_val = ch9434_spi_transfer_byte(0xFF);
    ch9434_us_delay();
    ch9434_spi_cs_high();

    os_mutex_unlock(&internal->lock);

    return read_val;
}

/**
 * @brief 写入寄存器
 * @param device 设备实例
 * @param addr 寄存器地址
 * @param data 写入的数据
 */
void ch9434_reg_write(ch9434_device_t *device, uint8_t addr, uint8_t data)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return;
    }

    ch9434_internal_t *internal = device->internal;
    os_mutex_lock(&internal->lock, OS_WAIT_FOREVER);

    ch9434_spi_cs_low();
    uint8_t cmd = CH9434_REG_OP_WRITE | (addr & 0x7F);
    ch9434_us_delay();
    ch9434_spi_transfer_byte(cmd);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(data);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();

    os_mutex_unlock(&internal->lock);
}

/**
 * @brief 读取连续寄存器 (内部使用)
 * @param device 设备实例
 * @param addr 起始寄存器地址
 * @param buf 数据缓冲区
 * @param len 读取长度
 */
void ch9434_reg_read_n(ch9434_device_t *device, uint8_t addr, uint8_t *buf, uint16_t len)
{
    if (_check_device_valid(device) != CH9434_OK || !buf || len == 0) {
        return;
    }

    ch9434_internal_t *internal = device->internal;
    os_mutex_lock(&internal->lock, OS_WAIT_FOREVER);

    ch9434_spi_cs_low();
    uint8_t cmd = CH9434_REG_OP_READ | (addr & 0x7F);
    ch9434_us_delay();
    ch9434_spi_transfer_byte(cmd);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();

    for (uint16_t i = 0; i < len; i++) {
        buf[i] = ch9434_spi_transfer_byte(0xFF);
        ch9434_us_delay();
    }

    ch9434_spi_cs_high();

    os_mutex_unlock(&internal->lock);
}

/**
 * @brief 写入连续寄存器 (内部使用)
 * @param device 设备实例
 * @param addr 起始寄存器地址
 * @param data 数据指针
 * @param len 写入长度
 */
void ch9434_reg_write_n(ch9434_device_t *device, uint8_t addr, const uint8_t *data, uint16_t len)
{
    if (_check_device_valid(device) != CH9434_OK || !data || len == 0) {
        return;
    }

    ch9434_internal_t *internal = device->internal;
    os_mutex_lock(&internal->lock, OS_WAIT_FOREVER);

    ch9434_spi_cs_low();
    uint8_t cmd = CH9434_REG_OP_WRITE | (addr & 0x7F);
    ch9434_us_delay();
    ch9434_spi_transfer_byte(cmd);
    ch9434_us_delay();
    ch9434_us_delay();

    for (uint16_t i = 0; i < len; i++) {
        ch9434_spi_transfer_byte(data[i]);
        ch9434_us_delay();
        ch9434_us_delay();
    }

    ch9434_spi_cs_high();

    os_mutex_unlock(&internal->lock);
}

/* ============================================================================
 * 设备探测
 * ============================================================================ */

/**
 * @brief 探测 CH9434 芯片是否存在
 * @param device 设备实例
 * @return 存在返回 CH9434_OK，不存在返回 CH9434_ERR_NOT_FOUND
 * @note 通过读取时钟控制寄存器验证通信
 */
int ch9434_probe(ch9434_device_t *device)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return CH9434_ERR_INVALID_ARG;
    }

    /* 读取时钟控制寄存器，如果通信正常应返回有效值 */
    uint8_t clk_ctrl = ch9434_reg_read(device, CH9434_CLK_CTRL_CFG_ADD);

    SYS_LOG_DBG("Probe: CLK_CTRL = 0x%02X", clk_ctrl);

    /* 检查是否为有效值 (0x00-0xFF 范围内，排除明显的通信故障) */
    if (clk_ctrl == 0xFF || clk_ctrl == 0x00) {
        device->is_comm_ok = false;
        SYS_LOG_WRN("CH9434 not found or communication error");
        return CH9434_ERR_NOT_FOUND;
    }

    device->is_comm_ok = true;
    SYS_LOG_INF("CH9434 found, CLK_CTRL: 0x%02X", clk_ctrl);

    return CH9434_OK;
}

/* ============================================================================
 * 时钟初始化 (来自 CH9434.C:CH9434InitClkMode)
 * ============================================================================ */

/**
 * @brief 设置外部晶振频率
 * @param x_freq 晶振频率 (Hz)
 * @note 默认值: 32000000 (32MHz)
 */
void ch9434_osc_xt_freq_set(uint32_t x_freq)
{
    s_manager.osc_xt_frequency = x_freq;
}

/**
 * @brief 获取系统主频
 * @return 系统主频 (Hz)
 */
uint32_t ch9434_get_sys_frequency(void)
{
    return s_manager.sys_frequency;
}

/**
 * @brief 初始化芯片时钟模式
 * @param xt_en 外部晶振使能 (1=使能)
 * @param pll_en PLL 倍频使能 (1=使能)
 * @param div_num 分频系数 (0-31)
 * @note 推荐配置: xt_en=1, pll_en=1, div_num=13
 *       系统主频 = osc_freq * 15 / div_num (PLL 固定 15 倍)
 */
void ch9434_init_clk_mode(uint8_t xt_en, uint8_t pll_en, uint8_t div_num)
{
    uint8_t clk_ctrl_reg = 0;

    /* 构建时钟控制寄存器值 */
    if (pll_en) {
        clk_ctrl_reg |= CH9434_CLK_CTRL_PLL_EN;
    }
    if (xt_en) {
        clk_ctrl_reg |= CH9434_CLK_CTRL_XT_EN;
    }
    clk_ctrl_reg |= (div_num & CH9434_CLK_DIV_MASK);

    /* 计算系统主频 */
    switch (clk_ctrl_reg & 0xC0) {
        case 0x00:  /* 内部 32MHz 作为系统时钟 */
            s_manager.sys_frequency = 32000000;
            break;
        case 0x40:  /* 外部晶振作为系统时钟 */
            if (s_manager.osc_xt_frequency > 36000000 || s_manager.osc_xt_frequency < 24000000) {
                SYS_LOG_WRN("Invalid XT frequency, keeping default");
                return;
            }
            s_manager.sys_frequency = s_manager.osc_xt_frequency;
            break;
        case 0x80:  /* 使用内部 32MHz + PLL */
            s_manager.sys_frequency = 480000000 / (div_num & CH9434_CLK_DIV_MASK);
            if (s_manager.sys_frequency > 40000000) {
                s_manager.sys_frequency = 32000000;
                SYS_LOG_WRN("System frequency exceeds limit, using default 32MHz");
                return;
            }
            break;
        case 0xC0:  /* 使用外部晶振 + PLL */
            if (s_manager.osc_xt_frequency > 36000000 || s_manager.osc_xt_frequency < 24000000) {
                SYS_LOG_WRN("Invalid XT frequency, keeping default");
                return;
            }
            s_manager.sys_frequency = s_manager.osc_xt_frequency * 15 / (div_num & CH9434_CLK_DIV_MASK);
            if (s_manager.sys_frequency > 40000000) {
                s_manager.sys_frequency = 32000000;
                SYS_LOG_WRN("System frequency exceeds limit, using default 32MHz");
                return;
            }
            break;
    }

    /* 写入时钟控制寄存器 */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_CLK_CTRL_CFG_ADD);
    ch9434_us_delay();
    ch9434_spi_transfer_byte(clk_ctrl_reg);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();

    /* 等待时钟稳定 (参考 CH9434.C 中的延时) */
    os_thread_sleep(50);

    SYS_LOG_INF("Clock mode set: XT_EN=%d, PLL_EN=%d, DIV=%d, sys_freq=%lu Hz",
                xt_en, pll_en, div_num, (unsigned long)s_manager.sys_frequency);
}

/* ============================================================================
 * 统计信息
 * ============================================================================ */

/**
 * @brief 获取设备统计信息
 */
void ch9434_get_stats(ch9434_device_t *device, ch9434_stats_t *stats)
{
    if (!device || !device->internal || !stats) {
        return;
    }

    ch9434_internal_t *internal = device->internal;

    stats->tx_count = internal->tx_count;
    stats->rx_count = internal->rx_count;
    stats->error_count = internal->error_count;
    stats->comm_fail_count = internal->comm_fail_count;
}

/**
 * @brief 更新发送计数
 */
void ch9434_inc_tx_count(ch9434_device_t *device, uint32_t count)
{
    if (device && device->internal) {
        device->internal->tx_count += count;
    }
}

/**
 * @brief 更新接收计数
 */
void ch9434_inc_rx_count(ch9434_device_t *device, uint32_t count)
{
    if (device && device->internal) {
        device->internal->rx_count += count;
    }
}

/**
 * @brief 增加错误计数
 */
void ch9434_inc_error_count(ch9434_device_t *device)
{
    if (device && device->internal) {
        device->internal->error_count++;
        device->internal->comm_fail_count++;
        if (device->internal->comm_fail_count >= 3) {
            device->is_comm_ok = false;
        }
    }
}

/**
 * @brief 重置错误计数
 */
void ch9434_reset_error_count(ch9434_device_t *device)
{
    if (device && device->internal) {
        device->internal->comm_fail_count = 0;
        device->is_comm_ok = true;
    }
}