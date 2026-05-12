/**
 * @file ch9434_priv.h
 * @brief CH9434 内部私有声明
 */

#ifndef __CH9434_PRIV_H__
#define __CH9434_PRIV_H__

#include "ch9434.h"
#include "os/os_mutex.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * SPI底层操作函数(由ch9434_spi.c实现)
 * ============================================================================ */

/**
 * @brief SPI总线初始化
 */
int ch9434_spi_init(uint32_t spi_freq);

/**
 * @brief SPI总线反初始化
 */
int ch9434_spi_deinit(void);

/**
 * @brief 写入单个寄存器
 * @param uart_idx UART索引(0-3)
 * @param reg_offset 寄存器偏移
 * @param value 要写入的值
 * @return 0=成功，负值=失败
 */
int ch9434_reg_write(uint8_t uart_idx, uint8_t reg_offset, uint8_t value);

/**
 * @brief 读取单个寄存器
 * @param uart_idx UART索引(0-3)
 * @param reg_offset 寄存器偏移
 * @param value[out] 读取的值
 * @return 0=成功，负值=失败
 */
int ch9434_reg_read(uint8_t uart_idx, uint8_t reg_offset, uint8_t *value);

/**
 * @brief Burst写入多个连续寄存器（原子操作，CS保持低）
 * @param uart_idx UART索引(0-3)
 * @param start_reg 起始寄存器偏移
 * @param data 数据缓存
 * @param len 数据长度（字节数）
 * @return 0=成功，负值=失败
 */
int ch9434_reg_burst_write(uint8_t uart_idx, uint8_t start_reg, const uint8_t *data, uint8_t len);

/**
 * @brief Burst读取多个连续寄存器
 * @param uart_idx UART索引(0-3)
 * @param start_reg 起始寄存器偏移
 * @param buf 数据缓存
 * @param len 数据长度（字节数）
 * @return 0=成功，负值=失败
 */
int ch9434_reg_burst_read(uint8_t uart_idx, uint8_t start_reg, uint8_t *buf, uint8_t len);

/* ============================================================================
 * 模块状态(内部使用)
 * ============================================================================ */

/* ============================================================================
 * SPI内部符号(由ch9434_spi.c实现，供其他模块使用)
 * ============================================================================ */

/** @brief SPI互斥锁(内部) */
extern os_mutex_t s_ch9434_lock;

/**
 * @brief 写入全局寄存器（地址 0x40-0x7F）
 * @param addr 全局寄存器地址（如 CH9434_REG_CLK_CTRL = 0x48）
 * @param value 要写入的值
 * @return 0=成功，负值=失败
 */
int ch9434_global_reg_write(uint8_t addr, uint8_t value);

/**
 * @brief 读取全局寄存器（地址 0x40-0x7F）
 * @param addr 全局寄存器地址
 * @param value[out] 读取的值
 * @return 0=成功，负值=失败
 */
int ch9434_global_reg_read(uint8_t addr, uint8_t *value);

#ifdef __cplusplus
}
#endif

#endif /* __CH9434_PRIV_H__ */