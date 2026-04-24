/**
 * @file ads1115.c
 * @brief ADS1115 16位 ADC 驱动实现
 * @version 1.0
 * @date 2026-03-31
 */

#include "ads1115.h"
#include "ads1115_priv.h"
#include "driver/i2c.h"
#include "driver/gpio.h"
#include "esp_err.h"
#include "sys_log.h"
#include "os/os_thread.h"
#include <stdlib.h>
#include <string.h>

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
#undef SYS_LOG_DOMAIN
#define SYS_LOG_DOMAIN "ADS1115"

/* ============================================================================
 * 内部数据结构定义
 * ============================================================================ */

/**
 * @brief ADS1115 设备实例结构
 */
struct ads1115_device_s {
    uint8_t device_id;              /* 设备 ID */
    bool is_initialized;            /* 初始化标志 */

    /* 配置参数 */
    ads1115_config_t config;

    /* 状态数据 */
    bool is_busy;                   /* 转换忙标志 */
    int16_t last_raw_value;         /* 最后一次原始值 */
    float last_voltage;             /* 最后一次电压值 */
    bool data_valid;                /* 数据有效标志 */

    /* 内部数据 */
    ads1115_internal_t *internal;   /* 内部数据指针 */
};

/* ============================================================================
 * 设备管理器
 * ============================================================================ */

/**
 * @brief 设备管理器结构
 */
typedef struct {
    ads1115_device_t *devices[ADS1115_MAX_DEVICES];
    uint8_t device_count;
    os_mutex_t lock;
    bool is_initialized;
} ads1115_device_manager_t;

static ads1115_device_manager_t s_manager = {
    .is_initialized = false,
};

/* ============================================================================
 * 内部函数声明
 * ============================================================================ */

static int _ads1115_write_reg(ads1115_device_t *device, uint8_t reg, uint16_t value);
static int _ads1115_read_reg(ads1115_device_t *device, uint8_t reg, uint16_t *value);
static bool _check_device_valid(ads1115_device_t *device);
static float _get_lsb_size(ads1115_pga_t pga);
static int _ads1115_recover_conversion(ads1115_device_t *device);

/* ============================================================================
 * I2C 底层操作
 * ============================================================================ */

/**
 * @brief 写入寄存器
 */
static int _ads1115_write_reg(ads1115_device_t *device, uint8_t reg, uint16_t value)
{
    if (!device || !device->internal) {
        return ADS1115_ERR_INVALID_ARG;
    }

    ads1115_internal_t *internal = device->internal;

    SYS_LOG_DBG("Write reg 0x%02X: 0x%04X", reg, value);

    os_mutex_lock(&internal->lock, OS_WAIT_FOREVER);

    /* 创建命令链 */
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (internal->dev_addr << 1) | I2C_MASTER_WRITE, true);
    i2c_master_write_byte(cmd, reg, true);
    i2c_master_write_byte(cmd, (value >> 8) & 0xFF, true);
    i2c_master_write_byte(cmd, value & 0xFF, true);
    i2c_master_stop(cmd);

    esp_err_t ret = i2c_master_cmd_begin(internal->i2c_num, cmd, 1000 / portTICK_PERIOD_MS);
    i2c_cmd_link_delete(cmd);

    os_mutex_unlock(&internal->lock);

    if (ret != ESP_OK) {
        SYS_LOG_WRN("I2C write failed: 0x%x", ret);
        return ADS1115_ERR_I2C;
    }

    /* 保存配置寄存器值 */
    if (reg == ADS1115_REG_CONFIG) {
        internal->last_config = value;
    }

    return ADS1115_OK;
}

/**
 * @brief 读取寄存器
 */
static int _ads1115_read_reg(ads1115_device_t *device, uint8_t reg, uint16_t *value)
{
    if (!device || !device->internal || !value) {
        return ADS1115_ERR_INVALID_ARG;
    }

    ads1115_internal_t *internal = device->internal;
    uint8_t data[2];

    os_mutex_lock(&internal->lock, OS_WAIT_FOREVER);

    /* 创建命令链 */
    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (internal->dev_addr << 1) | I2C_MASTER_WRITE, true);
    i2c_master_write_byte(cmd, reg, true);
    i2c_master_start(cmd);
    i2c_master_write_byte(cmd, (internal->dev_addr << 1) | I2C_MASTER_READ, true);
    i2c_master_read_byte(cmd, &data[0], I2C_MASTER_ACK);
    i2c_master_read_byte(cmd, &data[1], I2C_MASTER_NACK);
    i2c_master_stop(cmd);

    esp_err_t ret = i2c_master_cmd_begin(internal->i2c_num, cmd, 1000 / portTICK_PERIOD_MS);
    i2c_cmd_link_delete(cmd);

    os_mutex_unlock(&internal->lock);

    if (ret != ESP_OK) {
        SYS_LOG_WRN("I2C read failed: 0x%x", ret);
        return ADS1115_ERR_I2C;
    }

    *value = (data[0] << 8) | data[1];

    SYS_LOG_DBG("Read reg 0x%02X: 0x%04X", reg, *value);

    return ADS1115_OK;
}

/**
 * @brief 检查设备是否有效
 */
static bool _check_device_valid(ads1115_device_t *device)
{
    return (device != NULL && device->is_initialized);
}

/**
 * @brief 获取 LSB 大小
 */
static float _get_lsb_size(ads1115_pga_t pga)
{
    static const float lsb_table[] = {
        ADS1115_LSB_6_144V,   /* PGA_6_144V */
        ADS1115_LSB_4_096V,   /* PGA_4_096V */
        ADS1115_LSB_2_048V,   /* PGA_2_048V */
        ADS1115_LSB_1_024V,   /* PGA_1_024V */
        ADS1115_LSB_0_512V,   /* PGA_0_512V */
        ADS1115_LSB_0_256V,   /* PGA_0_256V */
    };

    if (pga > ADS1115_PGA_0_256V) {
        return ADS1115_LSB_2_048V;  /* 默认值 */
    }

    return lsb_table[pga];
}

/* ============================================================================
 * 设备管理器实现
 * ============================================================================ */

void ads1115_manager_init(void)
{
    if (s_manager.is_initialized) {
        return;
    }

    memset(&s_manager, 0, sizeof(s_manager));
    os_mutex_create(&s_manager.lock);
    s_manager.is_initialized = true;

    SYS_LOG_INF("ADS1115 manager initialized");
}

int ads1115_manager_register_device(const ads1115_config_t *config)
{
    if (!config) {
        SYS_LOG_WRN("Invalid config");
        return ADS1115_ERR_INVALID_ARG;
    }

    if (!s_manager.is_initialized) {
        ads1115_manager_init();
    }

    /* 验证 I2C 地址范围 */
    if (config->dev_addr < 0x48 || config->dev_addr > 0x4B) {
        SYS_LOG_WRN("Invalid I2C address: 0x%02X", config->dev_addr);
        return ADS1115_ERR_INVALID_ARG;
    }

    os_mutex_lock(&s_manager.lock, OS_WAIT_FOREVER);

    /* 查找空闲槽位 */
    int device_id = -1;
    for (int i = 0; i < ADS1115_MAX_DEVICES; i++) {
        if (s_manager.devices[i] == NULL) {
            device_id = i;
            break;
        }
    }

    if (device_id < 0) {
        os_mutex_unlock(&s_manager.lock);
        SYS_LOG_WRN("No free device slot");
        return ADS1115_ERR_MAX_DEVICES;
    }

    /* 分配设备实例 */
    ads1115_device_t *device = (ads1115_device_t *)calloc(1, sizeof(ads1115_device_t));
    if (!device) {
        os_mutex_unlock(&s_manager.lock);
        SYS_LOG_WRN("Memory allocation failed");
        return ADS1115_ERR_NO_DEVICE;
    }

    /* 分配内部数据 */
    device->internal = (ads1115_internal_t *)calloc(1, sizeof(ads1115_internal_t));
    if (!device->internal) {
        free(device);
        os_mutex_unlock(&s_manager.lock);
        SYS_LOG_WRN("Internal data allocation failed");
        return ADS1115_ERR_NO_DEVICE;
    }

    device->device_id = device_id;

    /* 初始化设备 */
    int ret = ads1115_init(device, config);
    if (ret != ADS1115_OK) {
        free(device->internal);
        free(device);
        os_mutex_unlock(&s_manager.lock);
        SYS_LOG_WRN("Device initialization failed: %d", ret);
        return ret;
    }

    s_manager.devices[device_id] = device;
    s_manager.device_count++;

    os_mutex_unlock(&s_manager.lock);

    SYS_LOG_INF("Device %d registered (I2C%d, 0x%02X)", device_id, config->i2c_num, config->dev_addr);

    return device_id;
}

int ads1115_manager_unregister_device(uint8_t device_id)
{
    if (device_id >= ADS1115_MAX_DEVICES) {
        return ADS1115_ERR_INVALID_ARG;
    }

    os_mutex_lock(&s_manager.lock, OS_WAIT_FOREVER);

    ads1115_device_t *device = s_manager.devices[device_id];
    if (!device) {
        os_mutex_unlock(&s_manager.lock);
        SYS_LOG_WRN("Device %d not found", device_id);
        return ADS1115_ERR_NOT_INIT;
    }

    /* 反初始化设备 */
    ads1115_deinit(device);

    /* 释放内存 */
    if (device->internal) {
        free(device->internal);
    }
    free(device);

    s_manager.devices[device_id] = NULL;
    s_manager.device_count--;

    os_mutex_unlock(&s_manager.lock);

    SYS_LOG_INF("Device %d unregistered", device_id);

    return ADS1115_OK;
}

ads1115_device_t* ads1115_manager_get_device(uint8_t device_id)
{
    if (device_id >= ADS1115_MAX_DEVICES) {
        return NULL;
    }

    return s_manager.devices[device_id];
}

uint8_t ads1115_manager_get_device_count(void)
{
    return s_manager.device_count;
}

/* ============================================================================
 * 设备操作实现
 * ============================================================================ */

int ads1115_init(ads1115_device_t *device, const ads1115_config_t *config)
{
    if (!device || !config) {
        return ADS1115_ERR_INVALID_ARG;
    }

    ads1115_internal_t *internal = device->internal;
    if (!internal) {
        return ADS1115_ERR_NO_DEVICE;
    }

    /* 保存配置 */
    memcpy(&device->config, config, sizeof(ads1115_config_t));

    /* 初始化内部数据 */
    internal->i2c_num = config->i2c_num;
    internal->dev_addr = config->dev_addr;
    internal->driver_installed = false;
    os_mutex_create(&internal->lock);

    /* 配置 I2C */
    i2c_config_t conf = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = config->sda_gpio,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_io_num = config->scl_gpio,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = ADS1115_DEFAULT_FREQ,
    };

    esp_err_t ret = i2c_param_config(config->i2c_num, &conf);
    if (ret != ESP_OK) {
        SYS_LOG_WRN("I2C param config failed: 0x%x", ret);
        return ADS1115_ERR_I2C;
    }

    ret = i2c_driver_install(config->i2c_num, conf.mode, 0, 0, 0);
    if (ret != ESP_OK) {
        /* 驱动可能已经安装 */
        if (ret == ESP_ERR_INVALID_STATE) {
            SYS_LOG_WRN("I2C driver already installed");
        } else {
            SYS_LOG_WRN("I2C driver install failed: 0x%x", ret);
            return ADS1115_ERR_I2C;
        }
    } else {
        internal->driver_installed = true;
    }

    /* 构造初始配置寄存器值 */
    uint16_t reg_config = 0;

    /* 设置 MUX */
    reg_config |= ((uint16_t)config->mux & 0x07) << ADS1115_CFG_MUX_SHIFT;

    /* 设置 PGA */
    reg_config |= ((uint16_t)config->pga & 0x07) << ADS1115_CFG_PGA_SHIFT;

    /* 设置 MODE */
    reg_config |= (config->continuous_mode ?
                   ADS1115_CFG_MODE_CONTINUOUS :
                   ADS1115_CFG_MODE_SINGLE);

    /* 设置数据速率 */
    reg_config |= ((uint16_t)config->dr & 0x07) << ADS1115_CFG_DR_SHIFT;

    /* 设置比较器模式 (禁用) */
    reg_config |= ADS1115_CFG_COMP_QUE_DIS;

    /* 设置 OS 位启动转换 */
    reg_config |= ADS1115_CFG_OS_BUSY;

    /* 写入配置寄存器 */
    int iret = _ads1115_write_reg(device, ADS1115_REG_CONFIG, reg_config);
    if (iret != ADS1115_OK) {
        SYS_LOG_WRN("Config write failed: %d", iret);
        return iret;
    }

    /* 等待第一次转换完成 */
    if (!config->continuous_mode) {
        /* 单次转换模式：等待 OS 位变为 0 */
        iret = ads1115_wait_for_conversion(device, 100);
        if (iret != ADS1115_OK) {
            SYS_LOG_WRN("First conversion wait failed: %d (continuing anyway)", iret);
        }
    } else {
        /* 连续转换模式：只等待固定时间，不检查 OS 位 */
        uint32_t delay_ms = 10;  /* 128 SPS 约需 8ms */
        os_thread_sleep(delay_ms);
        SYS_LOG_DBG("Continuous mode: waited %d ms for first conversion", delay_ms);
    }

    device->is_initialized = true;
    device->is_busy = false;
    device->data_valid = false;

    SYS_LOG_INF("Device initialized (mux=%d, pga=%d, dr=%d, mode=%s)",
                config->mux, config->pga, config->dr,
                config->continuous_mode ? "Continuous" : "Single-shot");

    return ADS1115_OK;
}

int ads1115_deinit(ads1115_device_t *device)
{
    if (!device) {
        return ADS1115_ERR_INVALID_ARG;
    }

    ads1115_internal_t *internal = device->internal;
    if (internal) {
        /* 卸载 I2C 驱动 (如果是本设备安装的) */
        if (internal->driver_installed) {
            i2c_driver_delete(internal->i2c_num);
        }

        os_mutex_delete(&internal->lock);
    }

    device->is_initialized = false;

    return ADS1115_OK;
}

int ads1115_read_raw(ads1115_device_t *device, int16_t *value)
{
    if (!_check_device_valid(device) || !value) {
        return ADS1115_ERR_INVALID_ARG;
    }

    /* 如果是单次转换模式，需要触发转换 */
    if (!device->config.continuous_mode) {
        int ret = ads1115_trigger_conversion(device);
        if (ret != ADS1115_OK) {
            return ret;
        }

        /* 等待转换完成 */
        ret = ads1115_wait_for_conversion(device, 1000);
        if (ret != ADS1115_OK) {
            return ret;
        }
    } else {
        /* 连续模式下，等待转换完成 */
        int ret = ads1115_wait_for_conversion(device, 1000);
        if (ret != ADS1115_OK) {
            return ret;
        }
    }

    /* 读取转换结果 */
    uint16_t raw_value;
    int ret = _ads1115_read_reg(device, ADS1115_REG_CONVERT, &raw_value);
    if (ret != ADS1115_OK) {
        return ret;
    }

    SYS_LOG_DBG("Raw conversion value: 0x%04X (%d)", raw_value, (int16_t)raw_value);

    *value = (int16_t)raw_value;
    device->last_raw_value = *value;
    device->data_valid = true;

    return ADS1115_OK;
}

int ads1115_read_voltage(ads1115_device_t *device, float *voltage)
{
    if (!voltage) {
        return ADS1115_ERR_INVALID_ARG;
    }

    int16_t raw_value;
    int ret = ads1115_read_raw(device, &raw_value);
    if (ret != ADS1115_OK) {
        return ret;
    }

    *voltage = ads1115_raw_to_voltage(raw_value, device->config.pga);
    device->last_voltage = *voltage;

    return ADS1115_OK;
}

float ads1115_raw_to_voltage(int16_t raw, ads1115_pga_t pga)
{
    return (float)raw * _get_lsb_size(pga);
}

int ads1115_set_mux(ads1115_device_t *device, ads1115_mux_t mux)
{
    if (!_check_device_valid(device)) {
        return ADS1115_ERR_INVALID_ARG;
    }

    if (mux > ADS1115_MUX_3_GND) {
        return ADS1115_ERR_INVALID_ARG;
    }

    /* 读取当前配置 */
    uint16_t config;
    int ret = _ads1115_read_reg(device, ADS1115_REG_CONFIG, &config);
    if (ret != ADS1115_OK) {
        return ret;
    }

    /* 更新 MUX 位，保持 OS=1 以启动转换 */
    config = (config & ~ADS1115_CFG_MUX_MASK) |
             (((uint16_t)mux & 0x07) << ADS1115_CFG_MUX_SHIFT);
    config |= ADS1115_CFG_OS_BUSY;

    /* 写回配置 */
    ret = _ads1115_write_reg(device, ADS1115_REG_CONFIG, config);
    if (ret == ADS1115_OK) {
        device->config.mux = mux;
    }

    return ret;
}

int ads1115_set_pga(ads1115_device_t *device, ads1115_pga_t pga)
{
    if (!_check_device_valid(device)) {
        return ADS1115_ERR_INVALID_ARG;
    }

    if (pga > ADS1115_PGA_0_256V) {
        return ADS1115_ERR_INVALID_ARG;
    }

    /* 读取当前配置 */
    uint16_t config;
    int ret = _ads1115_read_reg(device, ADS1115_REG_CONFIG, &config);
    if (ret != ADS1115_OK) {
        return ret;
    }

    /* 更新 PGA 位，保持 OS=1 以启动转换 */
    config = (config & ~ADS1115_CFG_PGA_MASK) |
             (((uint16_t)pga & 0x07) << ADS1115_CFG_PGA_SHIFT);
    config |= ADS1115_CFG_OS_BUSY;

    /* 写回配置 */
    ret = _ads1115_write_reg(device, ADS1115_REG_CONFIG, config);
    if (ret == ADS1115_OK) {
        device->config.pga = pga;
    }

    return ret;
}

int ads1115_set_rate(ads1115_device_t *device, ads1115_dr_t dr)
{
    if (!_check_device_valid(device)) {
        return ADS1115_ERR_INVALID_ARG;
    }

    if (dr > ADS1115_DR_860SPS) {
        return ADS1115_ERR_INVALID_ARG;
    }

    /* 读取当前配置 */
    uint16_t config;
    int ret = _ads1115_read_reg(device, ADS1115_REG_CONFIG, &config);
    if (ret != ADS1115_OK) {
        return ret;
    }

    /* 更新 DR 位，保持 OS=1 以启动转换 */
    config = (config & ~ADS1115_CFG_DR_MASK) |
             (((uint16_t)dr & 0x07) << ADS1115_CFG_DR_SHIFT);
    config |= ADS1115_CFG_OS_BUSY;

    /* 写回配置 */
    ret = _ads1115_write_reg(device, ADS1115_REG_CONFIG, config);
    if (ret == ADS1115_OK) {
        device->config.dr = dr;
    }

    return ret;
}

int ads1115_trigger_conversion(ads1115_device_t *device)
{
    if (!_check_device_valid(device)) {
        return ADS1115_ERR_INVALID_ARG;
    }

    /* 读取当前配置 */
    uint16_t config;
    int ret = _ads1115_read_reg(device, ADS1115_REG_CONFIG, &config);
    if (ret != ADS1115_OK) {
        return ret;
    }

    /* 设置 OS 位启动转换 */
    /* 注意：在单次转换模式下，写入 OS=1 会触发新转换 */
    config |= ADS1115_CFG_OS_BUSY;

    SYS_LOG_DBG("Trigger conversion with config: 0x%04X", config);

    return _ads1115_write_reg(device, ADS1115_REG_CONFIG, config);
}

int ads1115_wait_for_conversion(ads1115_device_t *device, uint32_t timeout_ms)
{
    if (!_check_device_valid(device)) {
        return ADS1115_ERR_INVALID_ARG;
    }

    /* 根据采样率计算轮询间隔 */
    uint32_t poll_ms;
    switch (device->config.dr) {
        case ADS1115_DR_8SPS:    poll_ms = 150; break;
        case ADS1115_DR_16SPS:   poll_ms = 80; break;
        case ADS1115_DR_32SPS:   poll_ms = 40; break;
        case ADS1115_DR_64SPS:   poll_ms = 20; break;
        case ADS1115_DR_128SPS:  poll_ms = 10; break;
        case ADS1115_DR_250SPS:  poll_ms = 5; break;
        case ADS1115_DR_475SPS:  poll_ms = 3; break;
        case ADS1115_DR_860SPS:  poll_ms = 2; break;
        default:                 poll_ms = 10; break;
    }

    if (poll_ms > timeout_ms) {
        poll_ms = timeout_ms;
    }

    /* 等待转换完成 - 轮询检查 OS 位 */
    uint32_t elapsed = 0;
    int consecutive_errors = 0;

    while (elapsed < timeout_ms) {
        os_thread_sleep(poll_ms);
        elapsed += poll_ms;

        /* 检查 OS 位 (0 = 转换完成) */
        uint16_t config;
        int ret = _ads1115_read_reg(device, ADS1115_REG_CONFIG, &config);
        if (ret != ADS1115_OK) {
            /* I2C 错误：可能是断线重连后总线暂时不稳定 */
            consecutive_errors++;
            SYS_LOG_DBG("I2C error during wait (attempt %d): %d", consecutive_errors, ret);

            if (consecutive_errors >= 3) {
                /* 连续 3 次 I2C 错误，认为总线可能断开 */
                SYS_LOG_WRN("I2C bus unstable after %d attempts", consecutive_errors);
                return ADS1115_ERR_I2C;
            }
            /* 继续等待，给总线恢复时间 */
            continue;
        }

        consecutive_errors = 0;
        SYS_LOG_DBG("Config after wait: 0x%04X, OS bit: %d", config, (config >> 15) & 1);

        if (!(config & ADS1115_CFG_OS_MASK)) {
            /* OS 位为 0，转换完成 */
            device->is_busy = false;
            return ADS1115_OK;
        }
    }

    /* 超时：尝试重新触发转换（可能是断线重连后芯片 POR 状态） */
    SYS_LOG_WRN("Conversion timeout after %d ms, attempting recovery...", timeout_ms);

    int ret = _ads1115_recover_conversion(device);
    if (ret == ADS1115_OK) {
        /* 恢复触发成功，重新等待转换完成 */
        ret = ads1115_wait_for_conversion(device, 2000);
        if (ret == ADS1115_OK) {
            SYS_LOG_INF("Conversion recovered after timeout");
            return ADS1115_OK;
        }
    }

    SYS_LOG_WRN("Conversion recovery failed: %d", ret);
    return ADS1115_ERR_TIMEOUT;
}

bool ads1115_is_conversion_ready(ads1115_device_t *device)
{
    if (!_check_device_valid(device)) {
        return false;
    }

    uint16_t config;
    int ret = _ads1115_read_reg(device, ADS1115_REG_CONFIG, &config);
    if (ret != ADS1115_OK) {
        return false;
    }

    /* OS 位为 0 表示转换完成 */
    return !(config & ADS1115_CFG_OS_MASK);
}

/* ============================================================================
 * 状态查询实现
 * ============================================================================ */

uint8_t ads1115_get_device_id(ads1115_device_t *device)
{
    if (!device) {
        return 0xFF;
    }
    return device->device_id;
}

bool ads1115_is_initialized(ads1115_device_t *device)
{
    return (device != NULL && device->is_initialized);
}

int ads1115_get_status(ads1115_device_t *device, ads1115_status_t *status)
{
    if (!_check_device_valid(device) || !status) {
        return ADS1115_ERR_INVALID_ARG;
    }

    status->is_initialized = device->is_initialized;
    status->is_busy = device->is_busy;
    status->data_valid = device->data_valid;
    status->last_raw_value = device->last_raw_value;
    status->last_voltage = device->last_voltage;
    status->current_mux = device->config.mux;
    status->current_pga = device->config.pga;
    status->current_dr = device->config.dr;
    status->continuous_mode = device->config.continuous_mode;

    return ADS1115_OK;
}

/* ============================================================================
 * 诊断函数
 * ============================================================================ */

/**
 * @brief 重新触发一次转换（用于断线重连后恢复）
 */
static int _ads1115_recover_conversion(ads1115_device_t *device)
{
    /* 读取当前配置 */
    uint16_t config;
    int ret = _ads1115_read_reg(device, ADS1115_REG_CONFIG, &config);
    if (ret != ADS1115_OK) {
        /* I2C 总线可能还不稳定，再试一次 */
        os_thread_sleep(10);
        ret = _ads1115_read_reg(device, ADS1115_REG_CONFIG, &config);
        if (ret != ADS1115_OK) {
            SYS_LOG_WRN("Recover: I2C read still failed");
            return ret;
        }
    }

    /* 设置 OS 位启动转换 */
    config |= ADS1115_CFG_OS_BUSY;
    ret = _ads1115_write_reg(device, ADS1115_REG_CONFIG, config);
    if (ret != ADS1115_OK) {
        SYS_LOG_WRN("Recover: failed to trigger conversion");
        return ret;
    }

    SYS_LOG_INF("Recover: triggered conversion (config=0x%04X)", config);
    return ADS1115_OK;
}

int ads1115_recover(ads1115_device_t *device)
{
    if (!_check_device_valid(device)) {
        return ADS1115_ERR_INVALID_ARG;
    }

    SYS_LOG_INF("Attempting to recover device...");

    /* 尝试重新触发转换 */
    int ret = _ads1115_recover_conversion(device);
    if (ret != ADS1115_OK) {
        return ret;
    }

    /* 等待恢复后的转换完成 */
    ret = ads1115_wait_for_conversion(device, 2000);
    if (ret == ADS1115_OK) {
        device->data_valid = true;
        SYS_LOG_INF("Device recovered successfully");
    } else {
        SYS_LOG_WRN("Device recovery failed: %d", ret);
    }

    return ret;
}

int ads1115_probe(ads1115_device_t *device, int16_t *value)
{
    if (!_check_device_valid(device) || !value) {
        return ADS1115_ERR_INVALID_ARG;
    }

    /* 直接读取转换寄存器，不检查 OS 位 */
    uint16_t raw_value;
    int ret = _ads1115_read_reg(device, ADS1115_REG_CONVERT, &raw_value);
    if (ret != ADS1115_OK) {
        SYS_LOG_WRN("Probe failed to read convert register");
        return ret;
    }

    *value = (int16_t)raw_value;
    SYS_LOG_INF("Probe: convert register = 0x%04X (%d)", raw_value, *value);

    return ADS1115_OK;
}

int ads1115_read_config(ads1115_device_t *device, uint16_t *config)
{
    if (!_check_device_valid(device) || !config) {
        return ADS1115_ERR_INVALID_ARG;
    }

    return _ads1115_read_reg(device, ADS1115_REG_CONFIG, config);
}

int ads1115_write_config(ads1115_device_t *device, uint16_t config)
{
    if (!_check_device_valid(device)) {
        return ADS1115_ERR_INVALID_ARG;
    }

    return _ads1115_write_reg(device, ADS1115_REG_CONFIG, config);
}
