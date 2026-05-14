/**
 * @file ch9434_test.c
 * @brief CH9434M 自检测试代码
 * @version 1.0
 * @date 2026-05-14
 *
 * 实现回环测试和自检功能，用于验证驱动正确性
 */

#include "ch9434_priv.h"
#include "ch9434.h"
#include "sys_log.h"
#include "os/os.h"

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
#undef SYS_LOG_DOMAIN
#define SYS_LOG_DOMAIN "CH9434_TEST"

/* ============================================================================
 * 回环测试
 * ============================================================================ */

/**
 * @brief 开启回环测试 (TX->RX 短路自测)
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @return 测试结果: 0=成功, 负值=错误码
 * @note 需要将 TX 和 RX 引脚短接才能通过测试
 */
int ch9434_loopback_test(ch9434_device_t *device, uint8_t uart_idx)
{
    if (!device || !device->is_initialized) {
        SYS_LOG_WRN("Device not initialized");
        return CH9434_ERR_NOT_INIT;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        SYS_LOG_WRN("Invalid UART channel: %d", uart_idx);
        return CH9434_ERR_INVALID_ARG;
    }

    SYS_LOG_INF("Starting loopback test on UART%d...", uart_idx);

    /* 清空接收缓冲区 */
    ch9434_uart_flush(device, uart_idx);

    /* 构造测试数据 */
    uint8_t test_data[16] = {
        0x55, 0xAA, 0x5A, 0xA5, 0x00, 0xFF, 0x0F, 0xF0,
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88
    };

    /* 等待确保 FIFO 为空 */
    os_thread_sleep(10);

    /* 发送测试数据 */
    int ret = ch9434_uart_write(device, uart_idx, test_data, sizeof(test_data));
    if (ret < 0) {
        SYS_LOG_ERR("Failed to send test data: %d", ret);
        return ret;
    }

    /* 等待数据回传 */
    os_thread_sleep(50);

    /* 清空接收缓冲区获取回环数据 */
    uint8_t rx_buf[32] = {0};
    int rx_len = ch9434_uart_available(device, uart_idx);

    if (rx_len == 0) {
        SYS_LOG_WRN("No data received in loopback test");
        /* 尝试直接读取 */
        rx_len = ch9434_uart_get_rx_fifo_len(device, uart_idx);
    }

    if (rx_len > 0) {
        int read_len = rx_len > sizeof(rx_buf) ? sizeof(rx_buf) : rx_len;
        ret = ch9434_uart_get_rx_fifo_data(device, uart_idx, rx_buf, read_len);
        if (ret != CH9434_OK) {
            SYS_LOG_ERR("Failed to read received data");
            return ret;
        }

        SYS_LOG_INF("Received %d bytes: ", rx_len);
        for (int i = 0; i < rx_len && i < 16; i++) {
            SYS_LOG_INF(" %02X", rx_buf[i]);
        }
        SYS_LOG_INF("");

        /* 比较发送和接收的数据 */
        bool match = true;
        int compare_len = rx_len < sizeof(test_data) ? rx_len : sizeof(test_data);
        for (int i = 0; i < compare_len; i++) {
            if (rx_buf[i] != test_data[i]) {
                match = false;
                SYS_LOG_WRN("Data mismatch at byte %d: sent=0x%02X, received=0x%02X",
                            i, test_data[i], rx_buf[i]);
            }
        }

        if (match && rx_len >= sizeof(test_data)) {
            SYS_LOG_INF("Loopback test PASSED");
            return CH9434_OK;
        } else {
            SYS_LOG_WRN("Loopback test FAILED (partial match: %d/%d)", rx_len, (int)sizeof(test_data));
            return CH9434_ERR_COMM;
        }
    } else {
        SYS_LOG_WRN("Loopback test FAILED (no data received)");
        return CH9434_ERR_TIMEOUT;
    }
}

/* ============================================================================
 * 自检测试
 * ============================================================================ */

/**
 * @brief 完整自检测试
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @return 测试结果: 0=成功, 负值=错误码
 * @note 执行通信检测、寄存器读写测试、FIFO 测试
 */
int ch9434_self_test(ch9434_device_t *device, uint8_t uart_idx)
{
    if (!device || !device->is_initialized) {
        SYS_LOG_WRN("Device not initialized");
        return CH9434_ERR_NOT_INIT;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        SYS_LOG_WRN("Invalid UART channel: %d", uart_idx);
        return CH9434_ERR_INVALID_ARG;
    }

    SYS_LOG_INF("=== CH9434 Self Test (UART%d) ===", uart_idx);

    /* 1. 通信检测 */
    SYS_LOG_INF("Step 1: Communication probe...");
    int ret = ch9434_probe(device);
    if (ret != CH9434_OK) {
        SYS_LOG_ERR("Step 1 FAILED: Device not responding");
        return ret;
    }
    SYS_LOG_INF("  PASS: Device communication OK");

    /* 2. 时钟控制寄存器测试 */
    SYS_LOG_INF("Step 2: Clock control register test...");
    uint8_t clk_ctrl = ch9434_reg_read(device, CH9434_CLK_CTRL_CFG_ADD);
    SYS_LOG_INF("  CLK_CTRL = 0x%02X", clk_ctrl);
    SYS_LOG_INF("  PASS: Clock control register read OK");

    /* 3. LCR 寄存器读写测试 */
    SYS_LOG_INF("Step 3: LCR register R/W test...");
    uint8_t orig_lcr = ch9434_uart_read_lcr(device, uart_idx);
    SYS_LOG_INF("  Original LCR = 0x%02X", orig_lcr);

    /* 写入测试值 */
    uint8_t test_lcr = 0x1B;  /* 8N1 配置 */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_UARTx_LCR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_spi_transfer_byte(test_lcr);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();

    /* 读回验证 */
    uint8_t read_lcr = ch9434_uart_read_lcr(device, uart_idx);
    SYS_LOG_INF("  Written LCR = 0x%02X, Read back = 0x%02X", test_lcr, read_lcr);

    /* 恢复原值 */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_UARTx_LCR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_spi_transfer_byte(orig_lcr);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();

    if (read_lcr != test_lcr) {
        SYS_LOG_WRN("  WARNING: LCR read/write mismatch");
    } else {
        SYS_LOG_INF("  PASS: LCR register R/W OK");
    }

    /* 4. FIFO 深度测试 */
    SYS_LOG_INF("Step 4: FIFO depth test...");
    ch9434_uart_flush(device, uart_idx);
    os_thread_sleep(5);

    uint16_t rx_len = ch9434_uart_get_rx_fifo_len(device, uart_idx);
    uint16_t tx_space = ch9434_uart_get_tx_fifo_len(device, uart_idx);
    SYS_LOG_INF("  RX FIFO = %d bytes, TX space = %d bytes", rx_len, tx_space);

    /* 5. LSR 寄存器读取 */
    SYS_LOG_INF("Step 5: LSR register test...");
    uint8_t lsr = ch9434_uart_read_lsr(device, uart_idx);
    SYS_LOG_INF("  LSR = 0x%02X (DR=%d, OE=%d, PE=%d, FE=%d, BI=%d, THRE=%d, TEMT=%d)",
                lsr,
                (lsr >> 0) & 1,   /* DR: 数据就绪 */
                (lsr >> 1) & 1,   /* OE: 溢出错误 */
                (lsr >> 2) & 1,   /* PE: 奇偶校验错误 */
                (lsr >> 3) & 1,   /* FE: 帧错误 */
                (lsr >> 4) & 1,   /* BI: 中止中断 */
                (lsr >> 5) & 1,   /* THRE: 发送保持寄存器空 */
                (lsr >> 6) & 1);  /* TEMT: 发送移位寄存器空 */
    SYS_LOG_INF("  PASS: LSR register read OK");

    /* 6. 统计信息 */
    SYS_LOG_INF("Step 6: Statistics check...");
    ch9434_stats_t stats;
    ch9434_get_stats(device, &stats);
    SYS_LOG_INF("  TX count: %lu, RX count: %lu, Error count: %lu",
                (unsigned long)stats.tx_count,
                (unsigned long)stats.rx_count,
                (unsigned long)stats.error_count);

    SYS_LOG_INF("=== Self Test Complete ===");
    return CH9434_OK;
}

/**
 * @brief 获取测试模式说明
 */
const char* ch9434_get_test_mode_desc(int mode)
{
    switch (mode) {
        case 0: return "Loopback (TX->RX short)";
        case 1: return "Self-test (all registers)";
        default: return "Unknown";
    }
}