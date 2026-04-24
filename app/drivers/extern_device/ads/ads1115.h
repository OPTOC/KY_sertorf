/**
 * @file ads1115.h
 * @brief ADS1115 16位 ADC 驱动
 * @version 1.0
 * @date 2026-03-31
 *
 * ADS1115 是一款 16 位精度、基于 I2C 接口的模数转换器。
 * 支持多设备管理、4通道单端/2通道差分输入、可编程增益放大器。
 */

#ifndef _ADS1115_H_
#define _ADS1115_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>
#include "os/os.h"

/* ============================================================================
 * 常量定义
 * ============================================================================ */

#define ADS1115_MAX_DEVICES        4       /* 最大支持设备数 */

/* ============================================================================
 * 错误码定义
 * ============================================================================ */

#define ADS1115_OK                  0       /* 成功 */
#define ADS1115_ERR_INVALID_ARG    -1       /* 无效参数 */
#define ADS1115_ERR_I2C            -2       /* I2C 通信错误 */
#define ADS1115_ERR_TIMEOUT        -3       /* 操作超时 */
#define ADS1115_ERR_NO_DEVICE      -4       /* 无可用设备资源 */
#define ADS1115_ERR_MAX_DEVICES    -5       /* 已达到最大设备数 */
#define ADS1115_ERR_NOT_INIT       -6       /* 设备未初始化 */
#define ADS1115_ERR_BUSY           -7       /* 设备忙 */

/* ============================================================================
 * 枚举类型定义
 * ============================================================================ */

/**
 * @brief 输入多路复用器配置
 */
typedef enum {
    ADS1115_MUX_0_GND       = 0x4,   /* AIN0 - GND (单端) */
    ADS1115_MUX_1_GND       = 0x5,   /* AIN1 - GND (单端) */
    ADS1115_MUX_2_GND       = 0x6,   /* AIN2 - GND (单端) */
    ADS1115_MUX_3_GND       = 0x7,   /* AIN3 - GND (单端) */
    ADS1115_MUX_0_1         = 0x0,   /* AIN0 - AIN1 (差分) */
    ADS1115_MUX_0_3         = 0x1,   /* AIN0 - AIN3 (差分专用) */
    ADS1115_MUX_1_3         = 0x2,   /* AIN1 - AIN3 (差分专用) */
    ADS1115_MUX_2_3         = 0x3,   /* AIN2 - AIN3 (差分) */
} ads1115_mux_t;

/**
 * @brief 可编程增益放大器配置 (满量程范围)
 */
typedef enum {
    ADS1115_PGA_6_144V      = 0x0,   /* ±6.144V */
    ADS1115_PGA_4_096V      = 0x1,   /* ±4.096V */
    ADS1115_PGA_2_048V      = 0x2,   /* ±2.048V */
    ADS1115_PGA_1_024V      = 0x3,   /* ±1.024V */
    ADS1115_PGA_0_512V      = 0x4,   /* ±0.512V */
    ADS1115_PGA_0_256V      = 0x5,   /* ±0.256V */
} ads1115_pga_t;

/**
 * @brief 数据速率配置
 */
typedef enum {
    ADS1115_DR_8SPS         = 0x0,   /* 8 SPS */
    ADS1115_DR_16SPS        = 0x1,   /* 16 SPS */
    ADS1115_DR_32SPS        = 0x2,   /* 32 SPS */
    ADS1115_DR_64SPS        = 0x3,   /* 64 SPS */
    ADS1115_DR_128SPS       = 0x4,   /* 128 SPS */
    ADS1115_DR_250SPS       = 0x5,   /* 250 SPS */
    ADS1115_DR_475SPS       = 0x6,   /* 475 SPS */
    ADS1115_DR_860SPS       = 0x7,   /* 860 SPS */
} ads1115_dr_t;

/* ============================================================================
 * 数据结构定义
 * ============================================================================ */

/**
 * @brief ADS1115 配置结构
 */
typedef struct {
    uint8_t i2c_num;                /* I2C 端口编号 (0 或 1) */
    uint8_t dev_addr;               /* I2C 设备地址 (0x48-0x4B) */
    int sda_gpio;                   /* SDA 引脚号 (-1 表示使用默认或已初始化的总线) */
    int scl_gpio;                   /* SCL 引脚号 (-1 表示使用默认或已初始化的总线) */
    ads1115_mux_t mux;              /* 输入通道配置 */
    ads1115_pga_t pga;              /* PGA 增益配置 */
    ads1115_dr_t dr;                /* 数据速率配置 */
    bool continuous_mode;           /* true=连续转换, false=单次转换 */
} ads1115_config_t;

/**
 * @brief ADS1115 设备结构 (不透明指针)
 */
typedef struct ads1115_device_s ads1115_device_t;

/**
 * @brief 设备状态结构
 */
typedef struct {
    bool is_initialized;            /* 是否已初始化 */
    bool is_busy;                   /* 是否正在转换 */
    bool data_valid;                /* 数据是否有效 */
    int16_t last_raw_value;         /* 最后一次原始 ADC 值 */
    float last_voltage;             /* 最后一次电压值 (V) */
    ads1115_mux_t current_mux;      /* 当前输入通道 */
    ads1115_pga_t current_pga;      /* 当前 PGA 增益 */
    ads1115_dr_t current_dr;        /* 当前数据速率 */
    bool continuous_mode;           /* 当前转换模式 */
} ads1115_status_t;

/* ============================================================================
 * 设备管理器接口
 * ============================================================================ */

/**
 * @brief 初始化 ADS1115 设备管理器
 * @note 必须在使用任何 ADS1115 功能之前调用
 */
void ads1115_manager_init(void);

/**
 * @brief 注册 ADS1115 设备
 * @param config 设备配置
 * @return 成功返回设备 ID (0-ADS1115_MAX_DEVICES-1)，失败返回负错误码
 */
int ads1115_manager_register_device(const ads1115_config_t *config);

/**
 * @brief 注销 ADS1115 设备
 * @param device_id 设备 ID
 * @return 成功返回 ADS1115_OK，失败返回负错误码
 */
int ads1115_manager_unregister_device(uint8_t device_id);

/**
 * @brief 获取设备实例
 * @param device_id 设备 ID
 * @return 成功返回设备指针，失败返回 NULL
 */
ads1115_device_t* ads1115_manager_get_device(uint8_t device_id);

/**
 * @brief 获取当前设备数量
 * @return 当前已注册的设备数量
 */
uint8_t ads1115_manager_get_device_count(void);

/* ============================================================================
 * 设备操作接口
 * ============================================================================ */

/**
 * @brief 初始化设备
 * @param device 设备指针
 * @param config 设备配置
 * @return 成功返回 ADS1115_OK，失败返回负错误码
 */
int ads1115_init(ads1115_device_t *device, const ads1115_config_t *config);

/**
 * @brief 反初始化设备
 * @param device 设备指针
 * @return 成功返回 ADS1115_OK，失败返回负错误码
 */
int ads1115_deinit(ads1115_device_t *device);

/**
 * @brief 读取原始 ADC 值
 * @param device 设备指针
 * @param value 输出：16位有符号 ADC 值
 * @return 成功返回 ADS1115_OK，失败返回负错误码
 */
int ads1115_read_raw(ads1115_device_t *device, int16_t *value);

/**
 * @brief 读取电压值
 * @param device 设备指针
 * @param voltage 输出：电压值 (V)
 * @return 成功返回 ADS1115_OK，失败返回负错误码
 */
int ads1115_read_voltage(ads1115_device_t *device, float *voltage);

/**
 * @brief 将原始 ADC 值转换为电压
 * @param raw 原始 ADC 值
 * @param pga PGA 增益配置
 * @return 电压值 (V)
 */
float ads1115_raw_to_voltage(int16_t raw, ads1115_pga_t pga);

/**
 * @brief 探测设备 - 直接读取转换寄存器（绕过 OS 位检查）
 * @param device 设备指针
 * @param value 输出：16位有符号 ADC 值
 * @return 成功返回 ADS1115_OK，失败返回负错误码
 */
int ads1115_probe(ads1115_device_t *device, int16_t *value);

/**
 * @brief 读取配置寄存器原始值
 * @param device 设备指针
 * @param config 输出：16位配置值
 * @return 成功返回 ADS1115_OK，失败返回负错误码
 */
int ads1115_read_config(ads1115_device_t *device, uint16_t *config);

/**
 * @brief 写入配置寄存器原始值
 * @param device 设备指针
 * @param config 16位配置值
 * @return 成功返回 ADS1115_OK，失败返回负错误码
 */
int ads1115_write_config(ads1115_device_t *device, uint16_t config);

/**
 * @brief 设置输入通道
 * @param device 设备指针
 * @param mux 输入通道配置
 * @return 成功返回 ADS1115_OK，失败返回负错误码
 */
int ads1115_set_mux(ads1115_device_t *device, ads1115_mux_t mux);

/**
 * @brief 设置 PGA 增益
 * @param device 设备指针
 * @param pga PGA 增益配置
 * @return 成功返回 ADS1115_OK，失败返回负错误码
 */
int ads1115_set_pga(ads1115_device_t *device, ads1115_pga_t pga);

/**
 * @brief 设置数据速率
 * @param device 设备指针
 * @param dr 数据速率配置
 * @return 成功返回 ADS1115_OK，失败返回负错误码
 */
int ads1115_set_rate(ads1115_device_t *device, ads1115_dr_t dr);

/**
 * @brief 触发单次转换
 * @param device 设备指针
 * @return 成功返回 ADS1115_OK，失败返回负错误码
 * @note 仅在单次转换模式下有效
 */
int ads1115_trigger_conversion(ads1115_device_t *device);

/**
 * @brief 等待转换完成
 * @param device 设备指针
 * @param timeout_ms 超时时间 (毫秒)
 * @return 成功返回 ADS1115_OK，超时返回 ADS1115_ERR_TIMEOUT
 */
int ads1115_wait_for_conversion(ads1115_device_t *device, uint32_t timeout_ms);

/**
 * @brief 尝试从断线重连后恢复设备
 * @param device 设备指针
 * @return 成功返回 ADS1115_OK，失败返回负错误码
 * @note 当 ADC 断开重连后出现 Conversion timeout 时可调用此函数尝试恢复
 */
int ads1115_recover(ads1115_device_t *device);

/**
 * @brief 检查转换是否完成
 * @param device 设备指针
 * @return true=转换完成, false=转换进行中
 */
bool ads1115_is_conversion_ready(ads1115_device_t *device);

/* ============================================================================
 * 状态查询接口
 * ============================================================================ */

/**
 * @brief 获取设备 ID
 * @param device 设备指针
 * @return 设备 ID
 */
uint8_t ads1115_get_device_id(ads1115_device_t *device);

/**
 * @brief 检查设备是否已初始化
 * @param device 设备指针
 * @return true=已初始化, false=未初始化
 */
bool ads1115_is_initialized(ads1115_device_t *device);

/**
 * @brief 获取设备状态
 * @param device 设备指针
 * @param status 输出：状态结构
 * @return 成功返回 ADS1115_OK，失败返回负错误码
 */
int ads1115_get_status(ads1115_device_t *device, ads1115_status_t *status);

#ifdef __cplusplus
}
#endif

#endif /* _ADS1115_H_ */
