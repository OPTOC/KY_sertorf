/**
 * @file ring_buff_example.c
 * @brief 环形缓冲区使用示例
 * @note 此文件展示如何使用环形缓冲区
 */

#include "ring_buff.h"
#include <stdio.h>

/*============================================================================
 * 示例1: 基本使用 - 静态内存分配
 *============================================================================*/

void example_basic_usage(void)
{
    printf("\n========== Example 1: Basic Usage ==========\n");

    // 定义缓冲区(静态分配)
    uint8_t buffer[64];
    ring_buff_t rb;

    // 初始化环形缓冲区(不允许溢出覆盖)
    int ret = ring_buff_init(&rb, buffer, sizeof(buffer), false);
    if (ret != 0) {
        printf("Failed to initialize ring buffer!\n");
        return;
    }

    // 写入单字节数据
    for (uint8_t i = 0; i < 10; i++) {
        if (ring_buff_write_byte(&rb, i) == 0) {
            printf("Write byte: %d\n", i);
        }
    }

    // 查询缓冲区状态
    printf("Buffer count: %u\n", ring_buff_get_count(&rb));
    printf("Buffer free: %u\n", ring_buff_get_free(&rb));
    printf("Buffer is empty: %s\n", ring_buff_is_empty(&rb) ? "true" : "false");
    printf("Buffer is full: %s\n", ring_buff_is_full(&rb) ? "true" : "false");

    // 读取单字节数据
    uint8_t data;
    while (ring_buff_read_byte(&rb, &data) == 0) {
        printf("Read byte: %d\n", data);
    }

    printf("After reading, buffer count: %u\n", ring_buff_get_count(&rb));
}

/*============================================================================
 * 示例2: 多字节读写
 *============================================================================*/

void example_multi_byte_io(void)
{
    printf("\n========== Example 2: Multi-byte I/O ==========\n");

    uint8_t buffer[128];
    ring_buff_t rb;

    // 初始化环形缓冲区
    ring_buff_init(&rb, buffer, sizeof(buffer), false);

    // 写入多字节数据
    uint8_t write_data[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    size_t written = ring_buff_write(&rb, write_data, sizeof(write_data));
    printf("Written %u bytes\n", written);

    // 读取多字节数据
    uint8_t read_data[20];
    size_t read_count = ring_buff_read(&rb, read_data, 5);
    printf("Read %u bytes: ", read_count);
    for (size_t i = 0; i < read_count; i++) {
        printf("%d ", read_data[i]);
    }
    printf("\n");

    // 查看数据(不移动读指针)
    uint8_t peek_data[20];
    size_t peek_count = ring_buff_peek(&rb, peek_data, 3);
    printf("Peek %u bytes: ", peek_count);
    for (size_t i = 0; i < peek_count; i++) {
        printf("%d ", peek_data[i]);
    }
    printf("\n");

    // 再次读取,验证peek不会移动读指针
    read_count = ring_buff_read(&rb, read_data, sizeof(read_data));
    printf("Read again %u bytes: ", read_count);
    for (size_t i = 0; i < read_count; i++) {
        printf("%d ", read_data[i]);
    }
    printf("\n");
}

/*============================================================================
 * 示例3: 溢出覆盖控制
 *============================================================================*/

void example_overflow_control(void)
{
    printf("\n========== Example 3: Overflow Control ==========\n");

    uint8_t buffer[16];
    ring_buff_t rb;

    // 初始化环形缓冲区(不允许溢出覆盖)
    ring_buff_init(&rb, buffer, sizeof(buffer), false);

    // 尝试写入超过缓冲区大小的数据
    printf("Writing 20 bytes to 16-byte buffer (overflow not allowed)...\n");
    for (uint8_t i = 0; i < 20; i++) {
        if (ring_buff_write_byte(&rb, i) == 0) {
            printf("Write byte %d: Success\n", i);
        } else {
            printf("Write byte %d: Failed (buffer full)\n", i);
        }
    }

    printf("Buffer count: %u\n", ring_buff_get_count(&rb));
    printf("Buffer is overflow: %s\n", ring_buff_is_overflow(&rb) ? "true" : "false");

    // 清空缓冲区
    ring_buff_clear(&rb);

    // 允许溢出覆盖
    printf("\nWriting 20 bytes to 16-byte buffer (overflow allowed)...\n");
    ring_buff_set_overflow_allow(&rb, true);

    for (uint8_t i = 0; i < 20; i++) {
        if (ring_buff_write_byte(&rb, i) == 0) {
            printf("Write byte %d: Success\n", i);
        }
    }

    printf("Buffer count: %u\n", ring_buff_get_count(&rb));
    printf("Buffer is overflow: %s\n", ring_buff_is_overflow(&rb) ? "true" : "false");

    // 读取剩余数据
    uint8_t data;
    printf("Remaining data: ");
    while (ring_buff_read_byte(&rb, &data) == 0) {
        printf("%d ", data);
    }
    printf("\n");
}

/*============================================================================
 * 示例4: 动态内存分配
 *============================================================================*/

void example_dynamic_allocation(void)
{
    printf("\n========== Example 4: Dynamic Allocation ==========\n");

    ring_buff_t rb;

    // 动态初始化环形缓冲区
    int ret = ring_buff_init_dynamic(&rb, 256, false);
    if (ret != 0) {
        printf("Failed to initialize ring buffer!\n");
        return;
    }

    printf("Dynamic buffer size: %u bytes\n", ring_buff_get_size(&rb));

    // 写入一些数据
    for (uint16_t i = 0; i < 100; i++) {
        ring_buff_write_byte(&rb, i & 0xFF);
    }

    printf("Written 100 bytes\n");
    printf("Buffer count: %u\n", ring_buff_get_count(&rb));

    // 反初始化(会释放动态分配的内存)
    ring_buff_deinit(&rb);
    printf("Buffer deinitialized\n");
}

/*============================================================================
 * 示例5: 强制写入
 *============================================================================*/

void example_force_write(void)
{
    printf("\n========== Example 5: Force Write ==========\n");

    uint8_t buffer[16];
    ring_buff_t rb;

    // 初始化环形缓冲区(不允许溢出覆盖)
    ring_buff_init(&rb, buffer, sizeof(buffer), false);

    // 先写入10个字节
    for (uint8_t i = 0; i < 10; i++) {
        ring_buff_write_byte(&rb, i);
    }
    printf("Initial count: %u\n", ring_buff_get_count(&rb));

    // 强制写入20个字节(会覆盖旧数据)
    uint8_t force_data[20];
    for (uint8_t i = 0; i < 20; i++) {
        force_data[i] = 100 + i;
    }

    size_t written = ring_buff_write_force(&rb, force_data, sizeof(force_data));
    printf("Force written %u bytes\n", written);
    printf("Buffer count: %u\n", ring_buff_get_count(&rb));
    printf("Buffer is overflow: %s\n", ring_buff_is_overflow(&rb) ? "true" : "false");

    // 读取数据
    uint8_t data;
    printf("Data in buffer: ");
    while (ring_buff_read_byte(&rb, &data) == 0) {
        printf("%d ", data);
    }
    printf("\n");
}

/*============================================================================
 * 示例6: 数据丢弃
 *============================================================================*/

void example_data_drop(void)
{
    printf("\n========== Example 6: Data Drop ==========\n");

    uint8_t buffer[64];
    ring_buff_t rb;

    ring_buff_init(&rb, buffer, sizeof(buffer), false);

    // 写入20个字节
    for (uint8_t i = 0; i < 20; i++) {
        ring_buff_write_byte(&rb, i);
    }
    printf("Initial count: %u\n", ring_buff_get_count(&rb));

    // 丢弃前5个字节
    size_t dropped = ring_buff_drop(&rb, 5);
    printf("Dropped %u bytes\n", dropped);
    printf("Current count: %u\n", ring_buff_get_count(&rb));

    // 读取剩余数据
    uint8_t data;
    printf("Remaining data: ");
    while (ring_buff_read_byte(&rb, &data) == 0) {
        printf("%d ", data);
    }
    printf("\n");
}

/*============================================================================
 * 主函数 - 运行所有示例
 *============================================================================*/

int main(void)
{
    printf("========================================\n");
    printf("   Ring Buffer Usage Examples\n");
    printf("========================================\n");

    example_basic_usage();
    example_multi_byte_io();
    example_overflow_control();
    example_dynamic_allocation();
    example_force_write();
    example_data_drop();

    printf("\n========== All Examples Completed ==========\n");

    return 0;
}
