/**
 * @file ring_buff.c
 * @brief 环形缓冲区驱动实现 - 支持单字节/多字节读写、溢出覆盖控制
 * @version 1.0
 * @date 2025-01-22
 *
 * @copyright Copyright (c) 2025
 */

#include "ring_buff.h"
#include <string.h>
#include <stdlib.h>

/*============================================================================
 * 内部宏定义
 *============================================================================*/

// 最小缓冲区大小
#define RING_BUFF_MIN_SIZE    16

/*============================================================================
 * 内部函数
 *============================================================================*/

/**
 * @brief 计算下一个写指针位置
 */
static inline size_t next_head(ring_buff_t *rb, size_t pos)
{
    return (pos + 1) % rb->size;
}

/**
 * @brief 计算下一个读指针位置
 */
static inline size_t next_tail(ring_buff_t *rb, size_t pos)
{
    return (pos + 1) % rb->size;
}

/**
 * @brief 计算从当前位置到缓冲区末尾的连续空间
 */
static inline size_t linear_space(ring_buff_t *rb, size_t pos)
{
    return (pos >= rb->tail) ? (rb->size - pos) : (rb->tail - pos);
}

/*============================================================================
 * API函数实现
 *============================================================================*/

/**
 * @brief 初始化环形缓冲区(静态内存)
 */
int ring_buff_init(ring_buff_t *rb, uint8_t *buffer, size_t size, bool allow_overflow)
{
    if (rb == NULL || buffer == NULL) {
        return -1;
    }

    if (size < RING_BUFF_MIN_SIZE || size > RING_BUFF_MAX_SIZE) {
        return -2;
    }

    // 检查size是否为2的幂次方(优化性能，可选)
    // if (size & (size - 1)) {
    //     return -3;
    // }

    memset(rb, 0, sizeof(ring_buff_t));
    rb->buffer = buffer;
    rb->size = size;
    rb->head = 0;
    rb->tail = 0;
    rb->count = 0;
    rb->overflow = false;
    rb->allow_overflow = allow_overflow;
    rb->is_dynamic = false;

    return 0;
}

/**
 * @brief 初始化环形缓冲区(动态内存)
 */
int ring_buff_init_dynamic(ring_buff_t *rb, size_t size, bool allow_overflow)
{
    if (rb == NULL) {
        return -1;
    }

    if (size < RING_BUFF_MIN_SIZE || size > RING_BUFF_MAX_SIZE) {
        return -2;
    }

    uint8_t *buffer = (uint8_t *)malloc(size);
    if (buffer == NULL) {
        return -3;
    }

    int ret = ring_buff_init(rb, buffer, size, allow_overflow);
    if (ret != 0) {
        free(buffer);
        return ret;
    }

    rb->is_dynamic = true;
    return 0;
}

/**
 * @brief 反初始化环形缓冲区
 */
int ring_buff_deinit(ring_buff_t *rb)
{
    if (rb == NULL) {
        return -1;
    }

    // 如果是动态分配的内存,释放它
    if (rb->is_dynamic && rb->buffer != NULL) {
        free(rb->buffer);
    }

    // 清空结构体
    memset(rb, 0, sizeof(ring_buff_t));

    return 0;
}

/**
 * @brief 清空环形缓冲区
 */
void ring_buff_clear(ring_buff_t *rb)
{
    if (rb == NULL) {
        return;
    }

    rb->head = 0;
    rb->tail = 0;
    rb->count = 0;
}

/**
 * @brief 重置环形缓冲区(包括溢出标志)
 */
void ring_buff_reset(ring_buff_t *rb)
{
    if (rb == NULL) {
        return;
    }

    rb->head = 0;
    rb->tail = 0;
    rb->count = 0;
    rb->overflow = false;
}

/**
 * @brief 写入单字节数据
 */
int ring_buff_write_byte(ring_buff_t *rb, uint8_t data)
{
    if (rb == NULL) {
        return -1;
    }

    // 检查缓冲区是否已满
    if (rb->count >= rb->size) {
        if (!rb->allow_overflow) {
            return -1; // 缓冲区满且不允许溢出
        }

        // 允许溢出,覆盖最旧的数据
        rb->tail = next_head(rb, rb->tail);
        rb->count--;
        rb->overflow = true;
    }

    // 写入数据
    rb->buffer[rb->head] = data;
    rb->head = next_head(rb, rb->head);
    rb->count++;

    return 0;
}

/**
 * @brief 写入多字节数据
 */
size_t ring_buff_write(ring_buff_t *rb, const uint8_t *data, size_t len)
{
    if (rb == NULL || data == NULL || len == 0) {
        return 0;
    }

    size_t free_space = rb->size - rb->count;
    size_t write_len = (len < free_space) ? len : free_space;

    if (write_len == 0) {
        return 0;
    }

    // 计算可以连续写入的空间
    size_t linear_len = (rb->head >= rb->tail) ?
                        (rb->size - rb->head) : (rb->tail - rb->head);

    if (write_len <= linear_len) {
        // 一次性写入
        memcpy(&rb->buffer[rb->head], data, write_len);
        rb->head = (rb->head + write_len) % rb->size;
    } else {
        // 分两次写入
        memcpy(&rb->buffer[rb->head], data, linear_len);
        memcpy(rb->buffer, &data[linear_len], write_len - linear_len);
        rb->head = write_len - linear_len;
    }

    rb->count += write_len;
    return write_len;
}

/**
 * @brief 强制写入多字节数据(如果空间不足,覆盖旧数据)
 */
size_t ring_buff_write_force(ring_buff_t *rb, const uint8_t *data, size_t len)
{
    if (rb == NULL || data == NULL || len == 0) {
        return 0;
    }

    size_t write_len = len;

    // 如果数据量超过缓冲区大小,只保留最后的数据
    if (write_len > rb->size) {
        data = &data[write_len - rb->size];
        write_len = rb->size;
        rb->tail = rb->head; // 清空旧数据
        rb->count = 0;
        rb->overflow = true;
    } else if (write_len > (rb->size - rb->count)) {
        // 空间不足,需要丢弃部分旧数据
        size_t drop_count = write_len - (rb->size - rb->count);
        ring_buff_drop(rb, drop_count);
        rb->overflow = true;
    }

    // 写入数据
    return ring_buff_write(rb, data, write_len);
}

/**
 * @brief 读取单字节数据
 */
int ring_buff_read_byte(ring_buff_t *rb, uint8_t *data)
{
    if (rb == NULL || data == NULL) {
        return -1;
    }

    // 检查缓冲区是否为空
    if (rb->count == 0) {
        return -1;
    }

    // 读取数据
    *data = rb->buffer[rb->tail];
    rb->tail = next_tail(rb, rb->tail);
    rb->count--;

    return 0;
}

/**
 * @brief 读取多字节数据
 */
size_t ring_buff_read(ring_buff_t *rb, uint8_t *data, size_t len)
{
    if (rb == NULL || data == NULL || len == 0) {
        return 0;
    }

    size_t read_len = (len < rb->count) ? len : rb->count;

    if (read_len == 0) {
        return 0;
    }

    // 计算可以连续读取的空间
    size_t linear_len = (rb->tail >= rb->head) ?
                        (rb->size - rb->tail) : (rb->head - rb->tail);

    if (read_len <= linear_len) {
        // 一次性读取
        memcpy(data, &rb->buffer[rb->tail], read_len);
        rb->tail = (rb->tail + read_len) % rb->size;
    } else {
        // 分两次读取
        memcpy(data, &rb->buffer[rb->tail], linear_len);
        memcpy(&data[linear_len], rb->buffer, read_len - linear_len);
        rb->tail = read_len - linear_len;
    }

    rb->count -= read_len;
    return read_len;
}

/**
 * @brief 查看数据(不移动读指针)
 */
size_t ring_buff_peek(ring_buff_t *rb, uint8_t *data, size_t len)
{
    if (rb == NULL || data == NULL || len == 0) {
        return 0;
    }

    size_t peek_len = (len < rb->count) ? len : rb->count;

    if (peek_len == 0) {
        return 0;
    }

    // 计算可以连续查看的空间
    size_t linear_len = (rb->tail >= rb->head) ?
                        (rb->size - rb->tail) : (rb->head - rb->tail);

    if (peek_len <= linear_len) {
        // 一次性查看
        memcpy(data, &rb->buffer[rb->tail], peek_len);
    } else {
        // 分两次查看
        memcpy(data, &rb->buffer[rb->tail], linear_len);
        memcpy(&data[linear_len], rb->buffer, peek_len - linear_len);
    }

    return peek_len;
}

/**
 * @brief 查看单字节数据(不移动读指针)
 */
int ring_buff_peek_byte(ring_buff_t *rb, uint8_t *data)
{
    if (rb == NULL || data == NULL) {
        return -1;
    }

    if (rb->count == 0) {
        return -1;
    }

    *data = rb->buffer[rb->tail];
    return 0;
}

/**
 * @brief 丢弃指定字节数(移动读指针但不返回数据)
 */
size_t ring_buff_drop(ring_buff_t *rb, size_t len)
{
    if (rb == NULL || len == 0) {
        return 0;
    }

    size_t drop_len = (len < rb->count) ? len : rb->count;

    rb->tail = (rb->tail + drop_len) % rb->size;
    rb->count -= drop_len;

    return drop_len;
}

/**
 * @brief 获取环形缓冲区中的数据量
 */
size_t ring_buff_get_count(ring_buff_t *rb)
{
    if (rb == NULL) {
        return 0;
    }

    return rb->count;
}

/**
 * @brief 获取环形缓冲区的空闲空间
 */
size_t ring_buff_get_free(ring_buff_t *rb)
{
    if (rb == NULL) {
        return 0;
    }

    return rb->size - rb->count;
}

/**
 * @brief 检查环形缓冲区是否为空
 */
bool ring_buff_is_empty(ring_buff_t *rb)
{
    if (rb == NULL) {
        return true;
    }

    return (rb->count == 0);
}

/**
 * @brief 检查环形缓冲区是否已满
 */
bool ring_buff_is_full(ring_buff_t *rb)
{
    if (rb == NULL) {
        return true;
    }

    return (rb->count >= rb->size);
}

/**
 * @brief 检查是否发生过溢出
 */
bool ring_buff_is_overflow(ring_buff_t *rb)
{
    if (rb == NULL) {
        return false;
    }

    return rb->overflow;
}

/**
 * @brief 清除溢出标志
 */
void ring_buff_clear_overflow(ring_buff_t *rb)
{
    if (rb == NULL) {
        return;
    }

    rb->overflow = false;
}

/**
 * @brief 设置是否允许溢出覆盖
 */
void ring_buff_set_overflow_allow(ring_buff_t *rb, bool allow)
{
    if (rb == NULL) {
        return;
    }

    rb->allow_overflow = allow;
}

/**
 * @brief 获取环形缓冲区总大小
 */
size_t ring_buff_get_size(ring_buff_t *rb)
{
    if (rb == NULL) {
        return 0;
    }

    return rb->size;
}
