/**
 * @file ads1115_shell.c
 * @brief ADS1115 Shell 命令实现
 * @version 1.0
 * @date 2026-03-31
 *
 * Shell命令结构:
 * ads1115 <sub-command> [arguments...]
 *
 * 子命令列表:
 *   init <i2c> <addr>         - 初始化设备
 *   deinit <id>               - 反初始化设备
 *   read <id>                 - 读取电压值
 *   read-raw <id>             - 读取原始 ADC 值
 *   set-mux <id> <mux>        - 设置输入通道
 *   set-pga <id> <pga>        - 设置 PGA 增益
 *   set-rate <id> <rate>      - 设置采样率
 *   status <id>               - 显示设备状态
 *   list                      - 列出所有设备
 */

#include "ads1115_shell.h"
#include "ads1115.h"
#include "shell/sh.h"
#include "sys_log.h"
#include "os/os_thread.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
#undef SYS_LOG_DOMAIN
#define SYS_LOG_DOMAIN "ADS1115_SH"

/* ============================================================================
 * 内部函数
 * ============================================================================ */

/**
 * @brief 从设备ID字符串获取设备指针
 */
static ads1115_device_t* _get_device_by_id(const char *id_str, sh_t *sh_hdl)
{
    if (!id_str) {
        sh_echo(sh_hdl, "Missing device ID\r\n");
        return NULL;
    }

    sh_parse_t pv = sh_parse_value(id_str);
    if (pv.type != _PARSE_TYPE_UNSIGNED && pv.type != _PARSE_TYPE_INTEGER) {
        sh_echo(sh_hdl, "Invalid device ID\r\n");
        return NULL;
    }

    uint8_t device_id = (uint8_t)pv.value.val_unsigned;
    ads1115_device_t *device = ads1115_manager_get_device(device_id);

    if (!device) {
        sh_echo(sh_hdl, "Device %d not found\r\n", device_id);
        return NULL;
    }

    return device;
}

/**
 * @brief 获取 MUX 名称
 */
static const char* _get_mux_name(ads1115_mux_t mux)
{
    static const char *mux_names[] = {
        "AIN0-AIN3", "AIN1-AIN3", "AIN0-AIN1", "AIN2-AIN3",
        "AIN0", "AIN1", "AIN2", "AIN3"
    };
    if (mux <= ADS1115_MUX_3_GND) {
        return mux_names[mux];
    }
    return "Unknown";
}

/**
 * @brief 获取 PGA 名称
 */
static const char* _get_pga_name(ads1115_pga_t pga)
{
    static const char *pga_names[] = {
        "±6.144V", "±4.096V", "±2.048V", "±1.024V", "±0.512V", "±0.256V"
    };
    if (pga <= ADS1115_PGA_0_256V) {
        return pga_names[pga];
    }
    return "Unknown";
}

/**
 * @brief 获取数据速率名称
 */
static const char* _get_dr_name(ads1115_dr_t dr)
{
    static const char *dr_names[] = {
        "8", "16", "32", "64", "128", "250", "475", "860"
    };
    if (dr <= ADS1115_DR_860SPS) {
        return dr_names[dr];
    }
    return "Unknown";
}

/* ============================================================================
 * Shell 命令函数
 * ============================================================================ */

/**
 * @brief 初始化设备
 * 用法: ads1115 init <i2c_num> <dev_addr> <sda> <scl>
 * 示例: ads1115 init 0 0x48 6 7
 */
SH_CMD_FN(_cmd_init)
{
    if (argc < 4) {
        sh_echo(sh_hdl, "Usage: ads1115 init <i2c_num> <dev_addr> <sda> <scl>\r\n");
        sh_echo(sh_hdl, "Example: ads1115 init 0 0x48 6 7\r\n");
        sh_echo(sh_hdl, "\r\n");
        sh_echo(sh_hdl, "Arguments:\r\n");
        sh_echo(sh_hdl, "  i2c_num   - I2C port number (0 or 1)\r\n");
        sh_echo(sh_hdl, "  dev_addr  - I2C device address (0x48-0x4B)\r\n");
        sh_echo(sh_hdl, "  sda       - SDA GPIO pin number\r\n");
        sh_echo(sh_hdl, "  scl       - SCL GPIO pin number\r\n");
        return -1;
    }

    /* 解析 I2C 端口号 */
    sh_parse_t pv_i2c = sh_parse_value(argv[0]);
    if (pv_i2c.type != _PARSE_TYPE_UNSIGNED && pv_i2c.type != _PARSE_TYPE_INTEGER) {
        sh_echo(sh_hdl, "Invalid I2C port number\r\n");
        return -1;
    }

    /* 解析设备地址 */
    uint8_t dev_addr;
    if (strncmp(argv[1], "0x", 2) == 0 || strncmp(argv[1], "0X", 2) == 0) {
        dev_addr = (uint8_t)strtol(argv[1], NULL, 16);
    } else {
        sh_parse_t pv_addr = sh_parse_value(argv[1]);
        if (pv_addr.type != _PARSE_TYPE_UNSIGNED && pv_addr.type != _PARSE_TYPE_INTEGER) {
            sh_echo(sh_hdl, "Invalid device address\r\n");
            return -1;
        }
        dev_addr = (uint8_t)pv_addr.value.val_unsigned;
    }

    /* 解析 SDA 引脚 */
    sh_parse_t pv_sda = sh_parse_value(argv[2]);
    if (pv_sda.type != _PARSE_TYPE_UNSIGNED && pv_sda.type != _PARSE_TYPE_INTEGER) {
        sh_echo(sh_hdl, "Invalid SDA pin\r\n");
        return -1;
    }

    /* 解析 SCL 引脚 */
    sh_parse_t pv_scl = sh_parse_value(argv[3]);
    if (pv_scl.type != _PARSE_TYPE_UNSIGNED && pv_scl.type != _PARSE_TYPE_INTEGER) {
        sh_echo(sh_hdl, "Invalid SCL pin\r\n");
        return -1;
    }

    /* 配置设备 */
    ads1115_config_t config = {
        .i2c_num = (uint8_t)pv_i2c.value.val_unsigned,
        .dev_addr = dev_addr,
        .sda_gpio = (int)pv_sda.value.val_integer,
        .scl_gpio = (int)pv_scl.value.val_integer,
        .mux = ADS1115_MUX_0_GND,
        .pga = ADS1115_PGA_4_096V,
        .dr = ADS1115_DR_128SPS,
        .continuous_mode = true,  /* 使用连续转换模式 */
    };

    /* 注册设备 */
    int device_id = ads1115_manager_register_device(&config);
    if (device_id < 0) {
        sh_echo(sh_hdl, "Failed to register device: %d\r\n", device_id);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d initialized (I2C%d, 0x%02X, SDA=%d, SCL=%d)\r\n",
            device_id, config.i2c_num, config.dev_addr, config.sda_gpio, config.scl_gpio);
    return 0;
}

/**
 * @brief 反初始化设备
 * 用法: ads1115 deinit <device_id>
 */
SH_CMD_FN(_cmd_deinit)
{
    if (argc < 1) {
        sh_echo(sh_hdl, "Usage: ads1115 deinit <device_id>\r\n");
        return -1;
    }

    sh_parse_t pv = sh_parse_value(argv[0]);
    if (pv.type != _PARSE_TYPE_UNSIGNED && pv.type != _PARSE_TYPE_INTEGER) {
        sh_echo(sh_hdl, "Invalid device ID\r\n");
        return -1;
    }

    uint8_t device_id = (uint8_t)pv.value.val_unsigned;
    int ret = ads1115_manager_unregister_device(device_id);

    if (ret != ADS1115_OK) {
        sh_echo(sh_hdl, "Failed to unregister device %d: %d\r\n", device_id, ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d deinitialized\r\n", device_id);
    return 0;
}

/**
 * @brief 读取电压值
 * 用法: ads1115 read <device_id>
 */
SH_CMD_FN(_cmd_read)
{
    ads1115_device_t *device = _get_device_by_id(argc > 0 ? argv[0] : NULL, sh_hdl);
    if (!device) {
        return -1;
    }

    float voltage;
    int ret = ads1115_read_voltage(device, &voltage);
    if (ret != ADS1115_OK) {
        sh_echo(sh_hdl, "Failed to read voltage: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d: %.6f V\r\n", ads1115_get_device_id(device), voltage);
    return 0;
}

/**
 * @brief 读取原始 ADC 值
 * 用法: ads1115 read-raw <device_id>
 */
SH_CMD_FN(_cmd_read_raw)
{
    ads1115_device_t *device = _get_device_by_id(argc > 0 ? argv[0] : NULL, sh_hdl);
    if (!device) {
        return -1;
    }

    int16_t raw_value;
    int ret = ads1115_read_raw(device, &raw_value);
    if (ret != ADS1115_OK) {
        sh_echo(sh_hdl, "Failed to read raw value: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d: Raw = %d (0x%04X)\r\n",
            ads1115_get_device_id(device), raw_value, (uint16_t)raw_value);

    /* 同时显示电压值 - 从状态获取 PGA */
    ads1115_status_t status;
    ret = ads1115_get_status(device, &status);
    if (ret == ADS1115_OK) {
        float voltage = ads1115_raw_to_voltage(raw_value, status.current_pga);
        sh_echo(sh_hdl, "Voltage = %.6f V\r\n", voltage);
    }

    return 0;
}

/**
 * @brief 设置输入通道
 * 用法: ads1115 set-mux <device_id> <mux>
 *
 * MUX 值:
 *   4 - AIN0 (单端)
 *   5 - AIN1 (单端)
 *   6 - AIN2 (单端)
 *   7 - AIN3 (单端)
 *   0 - AIN0-AIN1 (差分)
 *   1 - AIN0-AIN3 (差分专用)
 *   2 - AIN1-AIN3 (差分专用)
 *   3 - AIN2-AIN3 (差分)
 */
SH_CMD_FN(_cmd_set_mux)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: ads1115 set-mux <device_id> <mux>\r\n");
        sh_echo(sh_hdl, "\r\nMUX values:\r\n");
        sh_echo(sh_hdl, "  4 - AIN0 (single-ended)\r\n");
        sh_echo(sh_hdl, "  5 - AIN1 (single-ended)\r\n");
        sh_echo(sh_hdl, "  6 - AIN2 (single-ended)\r\n");
        sh_echo(sh_hdl, "  7 - AIN3 (single-ended)\r\n");
        sh_echo(sh_hdl, "  0 - AIN0-AIN1 (differential)\r\n");
        sh_echo(sh_hdl, "  1 - AIN0-AIN3 (differential)\r\n");
        sh_echo(sh_hdl, "  2 - AIN1-AIN3 (differential)\r\n");
        sh_echo(sh_hdl, "  3 - AIN2-AIN3 (differential)\r\n");
        return -1;
    }

    ads1115_device_t *device = _get_device_by_id(argv[0], sh_hdl);
    if (!device) {
        return -1;
    }

    sh_parse_t pv = sh_parse_value(argv[1]);
    if (pv.type != _PARSE_TYPE_UNSIGNED && pv.type != _PARSE_TYPE_INTEGER) {
        sh_echo(sh_hdl, "Invalid MUX value\r\n");
        return -1;
    }

    ads1115_mux_t mux = (ads1115_mux_t)pv.value.val_unsigned;
    int ret = ads1115_set_mux(device, mux);
    if (ret != ADS1115_OK) {
        sh_echo(sh_hdl, "Failed to set MUX: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d: MUX set to %s\r\n",
            ads1115_get_device_id(device), _get_mux_name(mux));
    return 0;
}

/**
 * @brief 设置 PGA 增益
 * 用法: ads1115 set-pga <device_id> <pga>
 *
 * PGA 值:
 *   0 - ±6.144V
 *   1 - ±4.096V
 *   2 - ±2.048V (默认)
 *   3 - ±1.024V
 *   4 - ±0.512V
 *   5 - ±0.256V
 */
SH_CMD_FN(_cmd_set_pga)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: ads1115 set-pga <device_id> <pga>\r\n");
        sh_echo(sh_hdl, "\r\nPGA values:\r\n");
        sh_echo(sh_hdl, "  0 - ±6.144V\r\n");
        sh_echo(sh_hdl, "  1 - ±4.096V\r\n");
        sh_echo(sh_hdl, "  2 - ±2.048V (default)\r\n");
        sh_echo(sh_hdl, "  3 - ±1.024V\r\n");
        sh_echo(sh_hdl, "  4 - ±0.512V\r\n");
        sh_echo(sh_hdl, "  5 - ±0.256V\r\n");
        return -1;
    }

    ads1115_device_t *device = _get_device_by_id(argv[0], sh_hdl);
    if (!device) {
        return -1;
    }

    sh_parse_t pv = sh_parse_value(argv[1]);
    if (pv.type != _PARSE_TYPE_UNSIGNED && pv.type != _PARSE_TYPE_INTEGER) {
        sh_echo(sh_hdl, "Invalid PGA value\r\n");
        return -1;
    }

    ads1115_pga_t pga = (ads1115_pga_t)pv.value.val_unsigned;
    int ret = ads1115_set_pga(device, pga);
    if (ret != ADS1115_OK) {
        sh_echo(sh_hdl, "Failed to set PGA: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d: PGA set to %s\r\n",
            ads1115_get_device_id(device), _get_pga_name(pga));
    return 0;
}

/**
 * @brief 设置采样率
 * 用法: ads1115 set-rate <device_id> <rate>
 *
 * Rate 值:
 *   0 - 8 SPS
 *   1 - 16 SPS
 *   2 - 32 SPS
 *   3 - 64 SPS
 *   4 - 128 SPS (默认)
 *   5 - 250 SPS
 *   6 - 475 SPS
 *   7 - 860 SPS
 */
SH_CMD_FN(_cmd_set_rate)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: ads1115 set-rate <device_id> <rate>\r\n");
        sh_echo(sh_hdl, "\r\nRate values:\r\n");
        sh_echo(sh_hdl, "  0 - 8 SPS\r\n");
        sh_echo(sh_hdl, "  1 - 16 SPS\r\n");
        sh_echo(sh_hdl, "  2 - 32 SPS\r\n");
        sh_echo(sh_hdl, "  3 - 64 SPS\r\n");
        sh_echo(sh_hdl, "  4 - 128 SPS (default)\r\n");
        sh_echo(sh_hdl, "  5 - 250 SPS\r\n");
        sh_echo(sh_hdl, "  6 - 475 SPS\r\n");
        sh_echo(sh_hdl, "  7 - 860 SPS\r\n");
        return -1;
    }

    ads1115_device_t *device = _get_device_by_id(argv[0], sh_hdl);
    if (!device) {
        return -1;
    }

    sh_parse_t pv = sh_parse_value(argv[1]);
    if (pv.type != _PARSE_TYPE_UNSIGNED && pv.type != _PARSE_TYPE_INTEGER) {
        sh_echo(sh_hdl, "Invalid rate value\r\n");
        return -1;
    }

    ads1115_dr_t dr = (ads1115_dr_t)pv.value.val_unsigned;
    int ret = ads1115_set_rate(device, dr);
    if (ret != ADS1115_OK) {
        sh_echo(sh_hdl, "Failed to set rate: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d: Rate set to %s SPS\r\n",
            ads1115_get_device_id(device), _get_dr_name(dr));
    return 0;
}

/**
 * @brief 显示设备状态
 * 用法: ads1115 status <device_id>
 */
SH_CMD_FN(_cmd_status)
{
    ads1115_device_t *device = _get_device_by_id(argc > 0 ? argv[0] : NULL, sh_hdl);
    if (!device) {
        return -1;
    }

    ads1115_status_t status;
    int ret = ads1115_get_status(device, &status);
    if (ret != ADS1115_OK) {
        sh_echo(sh_hdl, "Failed to get status: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "\r\n");
    sh_echo(sh_hdl, "========== ADS1115 Device %d Status ==========\r\n", ads1115_get_device_id(device));
    sh_echo(sh_hdl, "State:\r\n");
    sh_echo(sh_hdl, "  Initialized: %s\r\n", status.is_initialized ? "Yes" : "No");
    sh_echo(sh_hdl, "  Busy:        %s\r\n", status.is_busy ? "Yes" : "No");
    sh_echo(sh_hdl, "  Data Valid:  %s\r\n", status.data_valid ? "Yes" : "No");

    sh_echo(sh_hdl, "\r\nConfiguration:\r\n");
    sh_echo(sh_hdl, "  MUX:     %s\r\n", _get_mux_name(status.current_mux));
    sh_echo(sh_hdl, "  PGA:     %s\r\n", _get_pga_name(status.current_pga));
    sh_echo(sh_hdl, "  Rate:    %s SPS\r\n", _get_dr_name(status.current_dr));
    sh_echo(sh_hdl, "  Mode:    %s\r\n", status.continuous_mode ? "Continuous" : "Single-shot");

    if (status.data_valid) {
        sh_echo(sh_hdl, "\r\nLast Reading:\r\n");
        sh_echo(sh_hdl, "  Raw:     %d (0x%04X)\r\n", status.last_raw_value, (uint16_t)status.last_raw_value);
        sh_echo(sh_hdl, "  Voltage: %.6f V\r\n", status.last_voltage);
    }

    sh_echo(sh_hdl, "=============================================\r\n");
    sh_echo(sh_hdl, "\r\n");

    return 0;
}

/**
 * @brief 列出所有设备
 * 用法: ads1115 list
 */
SH_CMD_FN(_cmd_list)
{
    uint8_t count = ads1115_manager_get_device_count();

    sh_echo(sh_hdl, "\r\n");
    sh_echo(sh_hdl, "========== ADS1115 Device List ==========\r\n");
    sh_echo(sh_hdl, "Total devices: %d / %d\r\n", count, ADS1115_MAX_DEVICES);
    sh_echo(sh_hdl, "\r\n");

    for (int i = 0; i < ADS1115_MAX_DEVICES; i++) {
        ads1115_device_t *device = ads1115_manager_get_device(i);
        if (device && ads1115_is_initialized(device)) {
            ads1115_status_t status;
            int ret = ads1115_get_status(device, &status);

            sh_echo(sh_hdl, "Device %d:\r\n", i);

            if (ret == ADS1115_OK) {
                sh_echo(sh_hdl, "  MUX:   %s\r\n", _get_mux_name(status.current_mux));
                sh_echo(sh_hdl, "  PGA:   %s\r\n", _get_pga_name(status.current_pga));
                sh_echo(sh_hdl, "  Rate:  %s SPS\r\n", _get_dr_name(status.current_dr));

                if (status.data_valid) {
                    sh_echo(sh_hdl, "  Last:  %.6f V\r\n", status.last_voltage);
                }
            }
            sh_echo(sh_hdl, "\r\n");
        }
    }

    sh_echo(sh_hdl, "=========================================\r\n");
    sh_echo(sh_hdl, "\r\n");

    return 0;
}

/**
 * @brief 读取所有设备的电压值
 * 用法: ads1115 read-all
 */
SH_CMD_FN(_cmd_read_all)
{
    uint8_t count = ads1115_manager_get_device_count();

    sh_echo(sh_hdl, "\r\n");
    sh_echo(sh_hdl, "========== ADS1115 All Devices Read ==========\r\n");
    sh_echo(sh_hdl, "\r\n");

    for (int i = 0; i < ADS1115_MAX_DEVICES; i++) {
        ads1115_device_t *device = ads1115_manager_get_device(i);
        if (device && ads1115_is_initialized(device)) {
            sh_echo(sh_hdl, "Device %d: ", i);

            float voltage;
            int ret = ads1115_read_voltage(device, &voltage);
            if (ret == ADS1115_OK) {
                sh_echo(sh_hdl, "%.6f V\r\n", voltage);
            } else {
                sh_echo(sh_hdl, "Read failed (%d)\r\n", ret);
            }
        }
    }

    sh_echo(sh_hdl, "\r\n==============================================\r\n");
    sh_echo(sh_hdl, "\r\n");

    return 0;
}

/**
 * @brief 探测设备 - 直接读取转换寄存器
 * 用法: ads1115 probe <id>
 */
SH_CMD_FN(_cmd_probe)
{
    ads1115_device_t *device = _get_device_by_id(argc > 0 ? argv[0] : NULL, sh_hdl);
    if (!device) {
        return -1;
    }

    int16_t value;
    int ret = ads1115_probe(device, &value);
    if (ret != ADS1115_OK) {
        sh_echo(sh_hdl, "Probe failed: %d\r\n", ret);
        return -1;
    }

    /* 获取 PGA 来计算电压 */
    ads1115_status_t status;
    ads1115_get_status(device, &status);

    sh_echo(sh_hdl, "Device %d: Raw = 0x%04X (%d)\r\n",
            ads1115_get_device_id(device), (uint16_t)value, value);
    sh_echo(sh_hdl, "Voltage = %.6f V (PGA=%s)\r\n",
            ads1115_raw_to_voltage(value, status.current_pga),
            _get_pga_name(status.current_pga));

    return 0;
}

/**
 * @brief 读取配置寄存器
 * 用法: ads1115 read-reg <id>
 */
SH_CMD_FN(_cmd_read_reg)
{
    ads1115_device_t *device = _get_device_by_id(argc > 0 ? argv[0] : NULL, sh_hdl);
    if (!device) {
        return -1;
    }

    uint16_t config;
    int ret = ads1115_read_config(device, &config);
    if (ret != ADS1115_OK) {
        sh_echo(sh_hdl, "Read config failed: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d: Config = 0x%04X\r\n", ads1115_get_device_id(device), config);
    sh_echo(sh_hdl, "  OS bit: %d\r\n", (config >> 15) & 1);
    sh_echo(sh_hdl, "  MUX: %d\r\n", (config >> 12) & 0x7);
    sh_echo(sh_hdl, "  PGA: %d\r\n", (config >> 9) & 0x7);
    sh_echo(sh_hdl, "  MODE: %d (%s)\r\n", (config >> 8) & 1,
            ((config >> 8) & 1) ? "Single" : "Continuous");
    sh_echo(sh_hdl, "  DR: %d\r\n", (config >> 5) & 0x7);

    return 0;
}

/**
 * @brief 读取指定通道的电压值
 * 用法: ads1115 read-channel <id> <channel>
 * 示例: ads1115 read-channel 0 1   # 读取设备0的AIN1通道
 */
SH_CMD_FN(_cmd_read_channel)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: ads1115 read-channel <id> <channel>\r\n");
        sh_echo(sh_hdl, "\r\n");
        sh_echo(sh_hdl, "Channel values (single-ended):\r\n");
        sh_echo(sh_hdl, "  0 - AIN0\r\n");
        sh_echo(sh_hdl, "  1 - AIN1\r\n");
        sh_echo(sh_hdl, "  2 - AIN2\r\n");
        sh_echo(sh_hdl, "  3 - AIN3\r\n");
        sh_echo(sh_hdl, "\r\n");
        sh_echo(sh_hdl, "Channel values (differential):\r\n");
        sh_echo(sh_hdl, "  10 - AIN0-AIN1\r\n");
        sh_echo(sh_hdl, "  11 - AIN0-AIN3\r\n");
        sh_echo(sh_hdl, "  12 - AIN1-AIN3\r\n");
        sh_echo(sh_hdl, "  13 - AIN2-AIN3\r\n");
        return -1;
    }

    ads1115_device_t *device = _get_device_by_id(argv[0], sh_hdl);
    if (!device) {
        return -1;
    }

    /* 解析通道参数 */
    sh_parse_t pv_ch = sh_parse_value(argv[1]);
    int channel;
    const char *channel_name;

    if (pv_ch.type == _PARSE_TYPE_UNSIGNED || pv_ch.type == _PARSE_TYPE_INTEGER) {
        channel = pv_ch.value.val_integer;
        /* 0-3 是单端，需要转换为 MUX 值 */
        if (channel >= 0 && channel <= 3) {
            channel = channel + 4;  /* AIN0=4, AIN1=5, AIN2=6, AIN3=7 */
            static const char *names[] = {"AIN0", "AIN1", "AIN2", "AIN3"};
            channel_name = names[channel - 4];
        } else {
            sh_echo(sh_hdl, "Invalid channel: %d\r\n", channel);
            return -1;
        }
    } else {
        /* 尝试解析为字符串名称 */
        if (strcmp(argv[1], "AIN0") == 0 || strcmp(argv[1], "ain0") == 0) {
            channel = ADS1115_MUX_0_GND;
            channel_name = "AIN0";
        } else if (strcmp(argv[1], "AIN1") == 0 || strcmp(argv[1], "ain1") == 0) {
            channel = ADS1115_MUX_1_GND;
            channel_name = "AIN1";
        } else if (strcmp(argv[1], "AIN2") == 0 || strcmp(argv[1], "ain2") == 0) {
            channel = ADS1115_MUX_2_GND;
            channel_name = "AIN2";
        } else if (strcmp(argv[1], "AIN3") == 0 || strcmp(argv[1], "ain3") == 0) {
            channel = ADS1115_MUX_3_GND;
            channel_name = "AIN3";
        } else {
            sh_echo(sh_hdl, "Unknown channel: %s\r\n", argv[1]);
            return -1;
        }
    }

    /* 切换通道 */
    int ret = ads1115_set_mux(device, (ads1115_mux_t)channel);
    if (ret != ADS1115_OK) {
        sh_echo(sh_hdl, "Failed to set MUX: %d\r\n", ret);
        return -1;
    }

    /* 等待转换完成 */
    os_thread_sleep(20);

    /* 读取电压 */
    float voltage;
    ret = ads1115_read_voltage(device, &voltage);
    if (ret != ADS1115_OK) {
        sh_echo(sh_hdl, "Failed to read voltage: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d, %s: %.6f V\r\n",
            ads1115_get_device_id(device), channel_name, voltage);

    return 0;
}

/* ============================================================================
 * Shell 命令注册
 * ============================================================================ */

/* 子命令定义 */
SH_DEF_SUB_CMD(
    sub_ads1115,
    SH_SETUP_CMD("init", "初始化设备 <i2c> <addr> <sda> <scl>", _cmd_init, NULL),
    SH_SETUP_CMD("deinit", "反初始化设备 <id>", _cmd_deinit, NULL),
    SH_SETUP_CMD("read", "读取电压值 <id>", _cmd_read, NULL),
    SH_SETUP_CMD("read-raw", "读取原始 ADC 值 <id>", _cmd_read_raw, NULL),
    SH_SETUP_CMD("read-all", "读取所有设备电压", _cmd_read_all, NULL),
    SH_SETUP_CMD("read-channel", "读取指定通道 <id> <channel>", _cmd_read_channel, NULL),
    SH_SETUP_CMD("probe", "探测设备/直接读取转换寄存器 <id>", _cmd_probe, NULL),
    SH_SETUP_CMD("read-reg", "读取配置寄存器 <id>", _cmd_read_reg, NULL),
    SH_SETUP_CMD("set-mux", "设置输入通道 <id> <mux>", _cmd_set_mux, NULL),
    SH_SETUP_CMD("set-pga", "设置 PGA 增益 <id> <pga>", _cmd_set_pga, NULL),
    SH_SETUP_CMD("set-rate", "设置采样率 <id> <rate>", _cmd_set_rate, NULL),
    SH_SETUP_CMD("status", "显示设备状态 <id>", _cmd_status, NULL),
    SH_SETUP_CMD("list", "列出所有设备", _cmd_list, NULL),
);

/* 主命令定义 */
SH_DEF_CMD(
    _register_cmd_ads1115,
    SH_SETUP_CMD("ads1115", "ADS1115 ADC 控制命令", NULL, sub_ads1115),
);

/* 注册函数 */
void ads1115_shell_register(void)
{
    /* 初始化设备管理器 */
    ads1115_manager_init();

    sh_register_cmd(&_register_cmd_ads1115);
    SYS_LOG_INF("ADS1115 shell commands registered");
}

/* 注销函数 */
void ads1115_shell_unregister(void)
{
    sh_unregister_cmd(&_register_cmd_ads1115);
    SYS_LOG_INF("ADS1115 shell commands unregistered");
}
