/**
 * @file ads1115_priv.h
 * @brief ADS1115 ADC 驱动私有定义
 * @version 1.0
 * @date 2026-03-31
 */

#ifndef _ADS1115_PRIV_H_
#define _ADS1115_PRIV_H_

#ifdef __cplusplus
extern "C" {
#endif

#include "driver/i2c.h"
#include "os/os.h"

/* ============================================================================
 * 寄存器地址定义
 * ============================================================================ */

#define ADS1115_REG_CONVERT         0x00    /* 转换结果寄存器 */
#define ADS1115_REG_CONFIG          0x01    /* 配置寄存器 */
#define ADS1115_REG_LO_THRESH       0x02    /* 阈值低寄存器 */
#define ADS1115_REG_HI_THRESH       0x03    /* 阈值高寄存器 */

/* ============================================================================
 * 配置寄存器位域定义
 * ============================================================================ */

/* OS: 操作状态 (Bit 15) */
#define ADS1115_CFG_OS_SHIFT        15
#define ADS1115_CFG_OS_MASK         (0x1 << ADS1115_CFG_OS_SHIFT)
#define ADS1115_CFG_OS_IDLE         (0x0 << ADS1115_CFG_OS_SHIFT)   /* 设备处于全关机或当没有有效的转换时 */
#define ADS1115_CFG_OS_BUSY         (0x1 << ADS1115_CFG_OS_SHIFT)   /* 设备正在进行转换 */

/* MUX: 输入多路复用器配置 (Bits 14:12) */
#define ADS1115_CFG_MUX_SHIFT       12
#define ADS1115_CFG_MUX_MASK        (0x7 << ADS1115_CFG_MUX_SHIFT)
#define ADS1115_CFG_MUX_0_3         (0x0 << ADS1115_CFG_MUX_SHIFT)  /* AIN0 = P, AIN3 = N (专用) */
#define ADS1115_CFG_MUX_1_3         (0x1 << ADS1115_CFG_MUX_SHIFT)  /* AIN1 = P, AIN3 = N (专用) */
#define ADS1115_CFG_MUX_0_1         (0x2 << ADS1115_CFG_MUX_SHIFT)  /* AIN0 = P, AIN1 = N (差分) */
#define ADS1115_CFG_MUX_2_3         (0x3 << ADS1115_CFG_MUX_SHIFT)  /* AIN2 = P, AIN3 = N (差分) */
#define ADS1115_CFG_MUX_0_GND       (0x4 << ADS1115_CFG_MUX_SHIFT)  /* AIN0 = P, GND = N (单端) */
#define ADS1115_CFG_MUX_1_GND       (0x5 << ADS1115_CFG_MUX_SHIFT)  /* AIN1 = P, GND = N (单端) */
#define ADS1115_CFG_MUX_2_GND       (0x6 << ADS1115_CFG_MUX_SHIFT)  /* AIN2 = P, GND = N (单端) */
#define ADS1115_CFG_MUX_3_GND       (0x7 << ADS1115_CFG_MUX_SHIFT)  /* AIN3 = P, GND = N (单端) */

/* PGA: 可编程增益放大器 (Bits 11:9) */
#define ADS1115_CFG_PGA_SHIFT       9
#define ADS1115_CFG_PGA_MASK        (0x7 << ADS1115_CFG_PGA_SHIFT)
#define ADS1115_CFG_PGA_6_144V      (0x0 << ADS1115_CFG_PGA_SHIFT)  /* FSR = ±6.144V */
#define ADS1115_CFG_PGA_4_096V      (0x1 << ADS1115_CFG_PGA_SHIFT)  /* FSR = ±4.096V */
#define ADS1115_CFG_PGA_2_048V      (0x2 << ADS1115_CFG_PGA_SHIFT)  /* FSR = ±2.048V (默认) */
#define ADS1115_CFG_PGA_1_024V      (0x3 << ADS1115_CFG_PGA_SHIFT)  /* FSR = ±1.024V */
#define ADS1115_CFG_PGA_0_512V      (0x4 << ADS1115_CFG_PGA_SHIFT)  /* FSR = ±0.512V */
#define ADS1115_CFG_PGA_0_256V      (0x5 << ADS1115_CFG_PGA_SHIFT)  /* FSR = ±0.256V */

/* MODE: 转换模式 (Bit 8) */
#define ADS1115_CFG_MODE_SHIFT      8
#define ADS1115_CFG_MODE_MASK       (0x1 << ADS1115_CFG_MODE_SHIFT)
#define ADS1115_CFG_MODE_CONTINUOUS (0x0 << ADS1115_CFG_MODE_SHIFT)  /* 连续转换模式 */
#define ADS1115_CFG_MODE_SINGLE     (0x1 << ADS1115_CFG_MODE_SHIFT)  /* 单次转换模式 (默认) */

/* DR: 数据速率 (Bits 7:5) */
#define ADS1115_CFG_DR_SHIFT        5
#define ADS1115_CFG_DR_MASK         (0x7 << ADS1115_CFG_DR_SHIFT)
#define ADS1115_CFG_DR_8SPS         (0x0 << ADS1115_CFG_DR_SHIFT)   /* 8 SPS */
#define ADS1115_CFG_DR_16SPS        (0x1 << ADS1115_CFG_DR_SHIFT)   /* 16 SPS */
#define ADS1115_CFG_DR_32SPS        (0x2 << ADS1115_CFG_DR_SHIFT)   /* 32 SPS */
#define ADS1115_CFG_DR_64SPS        (0x3 << ADS1115_CFG_DR_SHIFT)   /* 64 SPS */
#define ADS1115_CFG_DR_128SPS       (0x4 << ADS1115_CFG_DR_SHIFT)   /* 128 SPS (默认) */
#define ADS1115_CFG_DR_250SPS       (0x5 << ADS1115_CFG_DR_SHIFT)   /* 250 SPS */
#define ADS1115_CFG_DR_475SPS       (0x6 << ADS1115_CFG_DR_SHIFT)   /* 475 SPS */
#define ADS1115_CFG_DR_860SPS       (0x7 << ADS1115_CFG_DR_SHIFT)   /* 860 SPS */

/* COMP_MODE: 比较器模式 (Bit 4) */
#define ADS1115_CFG_COMP_MODE_SHIFT 4
#define ADS1115_CFG_COMP_MODE_MASK  (0x1 << ADS1115_CFG_COMP_MODE_SHIFT)
#define ADS1115_CFG_COMP_MODE_HYST  (0x0 << ADS1115_CFG_COMP_MODE_SHIFT)  /* 迟滞模式 (传统) */
#define ADS1115_CFG_COMP_MODE_WIN   (0x1 << ADS1115_CFG_COMP_MODE_SHIFT)  /* 窗口模式 */

/* COMP_POL: 比较器极性 (Bit 3) */
#define ADS1115_CFG_COMP_POL_SHIFT  3
#define ADS1115_CFG_COMP_POL_MASK   (0x1 << ADS1115_CFG_COMP_POL_SHIFT)
#define ADS1115_CFG_COMP_POL_LOW    (0x0 << ADS1115_CFG_COMP_POL_SHIFT)  /* 低电平有效 (默认) */
#define ADS1115_CFG_COMP_POL_HIGH   (0x1 << ADS1115_CFG_COMP_POL_SHIFT)  /* 高电平有效 */

/* COMP_LAT: 比较器锁存 (Bit 2) */
#define ADS1115_CFG_COMP_LAT_SHIFT  2
#define ADS1115_CFG_COMP_LAT_MASK   (0x1 << ADS1115_CFG_COMP_LAT_SHIFT)
#define ADS1115_CFG_COMP_LAT_NON    (0x0 << ADS1115_CFG_COMP_LAT_SHIFT)  /* 非锁存 (默认) */
#define ADS1115_CFG_COMP_LAT_LATCH  (0x1 << ADS1115_CFG_COMP_LAT_SHIFT)  /* 锁存 */

/* COMP_QUE: 比较器队列和禁用 (Bits 1:0) */
#define ADS1115_CFG_COMP_QUE_SHIFT  0
#define ADS1115_CFG_COMP_QUE_MASK   (0x3 << ADS1115_CFG_COMP_QUE_SHIFT)
#define ADS1115_CFG_COMP_QUE_1      (0x0 << ADS1115_CFG_COMP_QUE_SHIFT)  /* 在 1 次转换后置位 ALERT */
#define ADS1115_CFG_COMP_QUE_2      (0x1 << ADS1115_CFG_COMP_QUE_SHIFT)  /* 在 2 次转换后置位 ALERT */
#define ADS1115_CFG_COMP_QUE_4      (0x2 << ADS1115_CFG_COMP_QUE_SHIFT)  /* 在 4 次转换后置位 ALERT */
#define ADS1115_CFG_COMP_QUE_DIS    (0x3 << ADS1115_CFG_COMP_QUE_SHIFT)  /* 禁用比较器，置位高阻抗 (默认) */

/* ============================================================================
 * PGA 满量程范围 (FSR) 常量表 (单位: V)
 * ============================================================================ */

#define ADS1115_FSR_6_144V          6.144f
#define ADS1115_FSR_4_096V          4.096f
#define ADS1115_FSR_2_048V          2.048f
#define ADS1115_FSR_1_024V          1.024f
#define ADS1115_FSR_0_512V          0.512f
#define ADS1115_FSR_0_256V          0.256f

/* LSB 大小 (每个计数的电压) */
#define ADS1115_LSB_6_144V          (ADS1115_FSR_6_144V / 32768.0f)  /* 0.0001875V */
#define ADS1115_LSB_4_096V          (ADS1115_FSR_4_096V / 32768.0f)  /* 0.000125V */
#define ADS1115_LSB_2_048V          (ADS1115_FSR_2_048V / 32768.0f)  /* 0.0000625V */
#define ADS1115_LSB_1_024V          (ADS1115_FSR_1_024V / 32768.0f)  /* 0.00003125V */
#define ADS1115_LSB_0_512V          (ADS1115_FSR_0_512V / 32768.0f)  /* 0.000015625V */
#define ADS1115_LSB_0_256V          (ADS1115_FSR_0_256V / 32768.0f)  /* 0.0000078125V */

/* ============================================================================
 * 默认配置
 * ============================================================================ */

#define ADS1115_DEFAULT_I2C_ADDR    0x48    /* 默认 I2C 地址 */
#define ADS1115_DEFAULT_FREQ        100000  /* 默认 I2C 频率 100kHz */
#define ADS1115_DEFAULT_MUX         ADS1115_CFG_MUX_0_GND  /* 默认 AIN0 */
#define ADS1115_DEFAULT_PGA         ADS1115_CFG_PGA_4_096V /* 默认 ±4.096V */
#define ADS1115_DEFAULT_DR          ADS1115_CFG_DR_128SPS  /* 默认 128 SPS */
#define ADS1115_DEFAULT_MODE        ADS1115_CFG_MODE_SINGLE /* 默认单次转换 */

/* 转换超时时间 (根据不同采样率的最大等待时间) */
#define ADS1115_TIMEOUT_MS(dr)      (1000 / (8 << (dr)))   /* 粗略估算 */

/* ============================================================================
 * 内部数据结构
 * ============================================================================ */

/**
 * @brief ADS1115 内部数据结构
 */
typedef struct {
    i2c_port_t i2c_num;             /* I2C 端口号 */
    uint8_t dev_addr;               /* I2C 设备地址 */
    bool driver_installed;          /* 驱动是否已安装 */
    os_mutex_t lock;                /* 互斥锁保护 I2C 访问 */
    uint16_t last_config;           /* 最后写入的配置值 */
} ads1115_internal_t;

#ifdef __cplusplus
}
#endif

#endif /* _ADS1115_PRIV_H_ */
