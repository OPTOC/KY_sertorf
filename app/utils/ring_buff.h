/**
 * @file ring_buff.h
 * @brief 环形缓冲区驱动 - 支持单字节/多字节读写、溢出覆盖控制
 * @version 1.0
 * @date 2025-01-22
 *
 * @copyright Copyright (c) 2025
 */

#ifndef __RING_BUFF_H__
#define __RING_BUFF_H__

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*============================================================================
 * 宏定义
 *============================================================================*/

// 环形缓冲区默认大小
#define RING_BUFF_DEFAULT_SIZE    256

// 环形缓冲区最大大小
#define RING_BUFF_MAX_SIZE        65536

/*============================================================================
 * 数据结构定义
 *============================================================================*/

/**
 * @brief 环形缓冲区结构体
 */
typedef struct {
    uint8_t *buffer;              // 缓冲区指针
    size_t size;                  // 缓冲区总大小
    size_t head;                  // 写指针位置
    size_t tail;                  // 读指针位置
    size_t count;                 // 当前数据量
    bool overflow;                // 溢出标志(是否发生过数据覆盖)
    bool allow_overflow;          // 是否允许溢出覆盖
    bool is_dynamic;              // 是否动态分配内存
} ring_buff_t;

/*============================================================================
 * API函数声明
 *============================================================================*/

/**
 * @brief 初始化环形缓冲区(静态内存)
 * @param rb 环形缓冲区结构体指针
 * @param buffer 缓冲区指针
 * @param size 缓冲区大小
 * @param allow_overflow 是否允许溢出覆盖(true=允许, false=禁止)
 * @return 0=成功, <0=失败
 */
int ring_buff_init(ring_buff_t *rb, uint8_t *buffer, size_t size, bool allow_overflow);

/**
 * @brief 初始化环形缓冲区(动态内存)
 * @param rb 环形缓冲区结构体指针
 * @param size 缓冲区大小
 * @param allow_overflow 是否允许溢出覆盖(true=允许, false=禁止)
 * @return 0=成功, <0=失败
 */
int ring_buff_init_dynamic(ring_buff_t *rb, size_t size, bool allow_overflow);

/**
 * @brief 反初始化环形缓冲区
 * @param rb 环形缓冲区结构体指针
 * @return 0=成功, <0=失败
 */
int ring_buff_deinit(ring_buff_t *rb);

/**
 * @brief 清空环形缓冲区
 * @param rb 环形缓冲区结构体指针
 */
void ring_buff_clear(ring_buff_t *rb);

/**
 * @brief 重置环形缓冲区(包括溢出标志)
 * @param rb 环形缓冲区结构体指针
 */
void ring_buff_reset(ring_buff_t *rb);

/**
 * @brief 写入单字节数据
 * @param rb 环形缓冲区结构体指针
 * @param data 要写入的数据
 * @return 0=成功, -1=失败(缓冲区满且不允许溢出)
 */
int ring_buff_write_byte(ring_buff_t *rb, uint8_t data);

/**
 * @brief 写入多字节数据
 * @param rb 环形缓冲区结构体指针
 * @param data 要写入的数据指针
 * @param len 要写入的数据长度
 * @return 实际写入的字节数(可能小于len)
 */
size_t ring_buff_write(ring_buff_t *rb, const uint8_t *data, size_t len);

/**
 * @brief 强制写入多字节数据(如果空间不足,覆盖旧数据)
 * @param rb 环形缓冲区结构体指针
 * @param data 要写入的数据指针
 * @param len 要写入的数据长度
 * @return 实际写入的字节数
 */
size_t ring_buff_write_force(ring_buff_t *rb, const uint8_t *data, size_t len);

/**
 * @brief 读取单字节数据
 * @param rb 环形缓冲区结构体指针
 * @param data 存储读取数据的指针
 * @return 0=成功, -1=失败(缓冲区空)
 */
int ring_buff_read_byte(ring_buff_t *rb, uint8_t *data);

/**
 * @brief 读取多字节数据
 * @param rb 环形缓冲区结构体指针
 * @param data 存储读取数据的缓冲区指针
 * @param len 要读取的数据长度
 * @return 实际读取的字节数(可能小于len)
 */
size_t ring_buff_read(ring_buff_t *rb, uint8_t *data, size_t len);

/**
 * @brief 查看数据(不移动读指针)
 * @param rb 环形缓冲区结构体指针
 * @param data 存储查看数据的缓冲区指针
 * @param len 要查看的数据长度
 * @return 实际查看的字节数(可能小于len)
 */
size_t ring_buff_peek(ring_buff_t *rb, uint8_t *data, size_t len);

/**
 * @brief 查看单字节数据(不移动读指针)
 * @param rb 环形缓冲区结构体指针
 * @param data 存储查看数据的指针
 * @return 0=成功, -1=失败(缓冲区空)
 */
int ring_buff_peek_byte(ring_buff_t *rb, uint8_t *data);

/**
 * @brief 丢弃指定字节数(移动读指针但不返回数据)
 * @param rb 环形缓冲区结构体指针
 * @param len 要丢弃的字节数
 * @return 实际丢弃的字节数(可能小于len)
 */
size_t ring_buff_drop(ring_buff_t *rb, size_t len);

/**
 * @brief 获取环形缓冲区中的数据量
 * @param rb 环形缓冲区结构体指针
 * @return 当前缓冲区中的数据字节数
 */
size_t ring_buff_get_count(ring_buff_t *rb);

/**
 * @brief 获取环形缓冲区的空闲空间
 * @param rb 环形缓冲区结构体指针
 * @return 当前缓冲区的空闲字节数
 */
size_t ring_buff_get_free(ring_buff_t *rb);

/**
 * @brief 检查环形缓冲区是否为空
 * @param rb 环形缓冲区结构体指针
 * @return true=空, false=非空
 */
bool ring_buff_is_empty(ring_buff_t *rb);

/**
 * @brief 检查环形缓冲区是否已满
 * @param rb 环形缓冲区结构体指针
 * @return true=满, false=未满
 */
bool ring_buff_is_full(ring_buff_t *rb);

/**
 * @brief 检查是否发生过溢出
 * @param rb 环形缓冲区结构体指针
 * @return true=发生过溢出, false=未发生
 */
bool ring_buff_is_overflow(ring_buff_t *rb);

/**
 * @brief 清除溢出标志
 * @param rb 环形缓冲区结构体指针
 */
void ring_buff_clear_overflow(ring_buff_t *rb);

/**
 * @brief 设置是否允许溢出覆盖
 * @param rb 环形缓冲区结构体指针
 * @param allow true=允许, false=禁止
 */
void ring_buff_set_overflow_allow(ring_buff_t *rb, bool allow);

/**
 * @brief 获取环形缓冲区总大小
 * @param rb 环形缓冲区结构体指针
 * @return 缓冲区总大小(字节)
 */
size_t ring_buff_get_size(ring_buff_t *rb);

#ifdef __cplusplus
}
#endif

#endif /* __RING_BUFF_H__ */
