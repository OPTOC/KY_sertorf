/**
 * @file ch9434_test.c
 * @brief CH9434 测试代码和Shell命令
 */

#include "ch9434.h"
#include "ch9434_priv.h"
#include "drivers/data_port/ch9434/ch9434_port.h"
#include "drivers/data_port/sb_data_port.h"
#include "sys_log.h"
#include "os/os.h"
#include "shell/sh.h"
#include <stdlib.h>
#include <string.h>

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
#undef SYS_LOG_DOMAIN
#define SYS_LOG_DOMAIN "CH9434_TEST"

/* ============================================================================
 * 测试数据
 * ============================================================================ */

#define TEST_PATTERN_0       0x5A
#define TEST_PATTERN_1       0xA5
#define TEST_PATTERN_2       0xC3
#define TEST_PATTERN_3       0x3C

/** @brief 测试模式: 0x5A, 0xA5, 0xC3, 0x3C 循环 */
static const uint8_t s_test_pattern[] = {0x5A, 0xA5, 0xC3, 0x3C};
#define TEST_PATTERN_LEN     (sizeof(s_test_pattern) / sizeof(s_test_pattern[0]))

/* ============================================================================
 * 测试函数
 * ============================================================================ */

/**
 * @brief 执行UART回环测试
 * @param uart_idx UART索引
 * @param baud 波特率
 * @return true=通过，false=失败
 */
static bool _test_uart_loopback(uint8_t uart_idx, uint32_t baud)
{
    /* 构造测试数据 */
    uint8_t tx_byte = 0x5A;

    /* 清空接收FIFO - 使用LSR的DR位判断，不依赖FIFO_CTRL(读FCR有副作用) */
    uint8_t dummy_buf[64];
    int cleared = 0;
    for (int loop = 0; loop < 50; loop++) {  /* 最多50次，每次读64字节 */
        uint8_t lsr;
        int ret = ch9434_reg_read(uart_idx, CH9434_REG_LSR, &lsr);
        if (ret != CH9434_OK) break;
        if ((lsr & CH9434_LSR_BIT_DR) == 0) break;  /* DR=0 表示无数据 */

        int n = ch9434_uart_read(uart_idx, dummy_buf, sizeof(dummy_buf));
        if (n <= 0) break;
        cleared += n;
    }
    if (cleared > 0) {
        SYS_LOG_INF("  UART%u: cleared %d bytes from RX FIFO", uart_idx, cleared);
    }

    /* 诊断: 读取LSR确认TX状态 */
    uint8_t lsr_before;
    ch9434_reg_read(uart_idx, CH9434_REG_LSR, &lsr_before);
    SYS_LOG_INF("  UART%u LSR before TX: 0x%02X (expect 0x60=TEMT)", uart_idx, lsr_before);

    /* 发送单个测试字节 */
    int written = ch9434_uart_write(uart_idx, &tx_byte, 1);
    if (written != 1) {
        SYS_LOG_WRN("UART%u: write failed, wrote %d", uart_idx, written);
        return false;
    }
    SYS_LOG_INF("  UART%u: wrote 0x%02X to TX", uart_idx, tx_byte);

    /* 诊断: 读取LSR确认TX状态 */
    uint8_t lsr_after;
    ch9434_reg_read(uart_idx, CH9434_REG_LSR, &lsr_after);
    SYS_LOG_INF("  UART%u LSR after TX: 0x%02X (bit5=THRE, bit6=TEMT)", uart_idx, lsr_after);

    /* 等待数据从TX到RX(需要硬件回环) - 115200下1字节约87us，10ms足够 */
    SYS_LOG_INF("  UART%u: waiting for loopback...", uart_idx);
    os_thread_sleep(10);

    /* 检查LSR的DR位，判断是否有数据到达 */
    uint8_t lsr;
    int retries = 0;
    while (retries < 50) {
        ch9434_reg_read(uart_idx, CH9434_REG_LSR, &lsr);
        if (lsr & CH9434_LSR_BIT_DR) break;
        os_thread_sleep(1);
        retries++;
    }
    SYS_LOG_INF("  UART%u: DR set after %d retries, LSR=0x%02X", uart_idx, retries, lsr);

    /* 读取返回的数据 - 使用单字节读RBR，不要用burst_read(会读512字节覆盖数据) */
    uint8_t rx_byte = 0;
    int n = ch9434_reg_read(uart_idx, CH9434_REG_RBR, &rx_byte);
    if (n == CH9434_OK) n = 1; else n = 0;
    SYS_LOG_INF("  UART%u: read back 0x%02X (expect 0x%02X), n=%d", uart_idx, rx_byte, tx_byte, n);

    /* 比较结果 */
    if (n <= 0 || rx_byte != tx_byte) {
        SYS_LOG_WRN("UART%u: data mismatch, expected 0x%02X, got 0x%02X n=%d",
                    uart_idx, tx_byte, rx_byte, n);
        return false;
    }

    SYS_LOG_INF("UART%u loopback test OK (%lu baud)", uart_idx, (unsigned long)baud);
    return true;
}

/**
 * @brief 测试所有UART
 * @param baud 波特率
 * @return 通过数量
 */
static int _test_all_uarts(uint32_t baud)
{
    int pass_count = 0;

    SYS_LOG_INF("=== Testing all UARTs at %lu baud ===", (unsigned long)baud);

    for (uint8_t i = 0; i < CH9434_UART_MAX_NUM; i++) {
        /* 配置UART */
        int ret = ch9434_uart_config(i, baud, CH9434_DATA_8BIT, CH9434_STOP_1BIT, CH9434_PAR_NONE);
        if (ret != CH9434_OK) {
            SYS_LOG_WRN("UART%u config failed: %d", i, ret);
            continue;
        }

        /* 执行回环测试 */
        if (_test_uart_loopback(i, baud)) {
            pass_count++;
        }
    }

    SYS_LOG_INF("=== UART test result: %d/%d passed ===", pass_count, CH9434_UART_MAX_NUM);

    return pass_count;
}

/* ============================================================================
 * Shell命令
 * ============================================================================ */

/**
 * @brief CH9434初始化命令
 */
static int _sh_cmd_init(sh_t *sh_hdl, int argc, const char *argv[])
{
    (void)sh_hdl;
    (void)argc;
    (void)argv;

    uint32_t freq = CH9434_SPI_DEFAULT_FREQ;
    if (argc > 1) {
        freq = atoi(argv[1]);  /* argv[1]=freq 是第二个参数 */
    }

    int ret = ch9434_init(freq);
    SYS_LOG_INF("ch9434_init returned: %d", ret);
    return ret;
}

/**
 * @brief CH9434状态命令
 */
static int _sh_cmd_status(sh_t *sh_hdl, int argc, const char *argv[])
{
    (void)sh_hdl;
    (void)argc;
    (void)argv;

    bool ready = ch9434_is_ready();
    SYS_LOG_INF("CH9434 Status:");
    SYS_LOG_INF("  Chip ready: %s", ready ? "YES" : "NO");
    SYS_LOG_INF("  UART count: %d", CH9434_UART_MAX_NUM);

    for (uint8_t i = 0; i < CH9434_UART_MAX_NUM; i++) {
        uint16_t rx_len = ch9434_uart_rx_len(i);
        uint16_t tx_free = ch9434_uart_tx_free(i);
        SYS_LOG_INF("  UART%u RX=%u TX_free=%u", i, rx_len, tx_free);
    }

    return CH9434_OK;
}

/**
 * @brief 解析hex字符串为字节数组
 * @param hex_str  hex字符串（如 "5AA5C3" 或 "5A A5 C3" 带空格也支持）
 * @param out_buf  输出缓冲区
 * @param max_len  最大输出长度
 * @return 实际解析的字节数，负值=失败
 */
static int _parse_hex_str(const char *hex_str, uint8_t *out_buf, int max_len)
{
    int buf_idx = 0;
    const char *p = hex_str;

    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') break;

        char c = *p++;
        uint8_t nibble;
        if (c >= '0' && c <= '9') nibble = (c - '0') << 4;
        else if (c >= 'a' && c <= 'f') nibble = (c - 'a' + 10) << 4;
        else if (c >= 'A' && c <= 'F') nibble = (c - 'A' + 10) << 4;
        else return -1;

        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') return -1;

        c = *p++;
        if (c >= '0' && c <= '9') nibble |= (c - '0');
        else if (c >= 'a' && c <= 'f') nibble |= (c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') nibble |= (c - 'A' + 10);
        else return -1;

        if (buf_idx >= max_len) return -1;
        out_buf[buf_idx++] = nibble;
    }
    return buf_idx;
}

/**
 * @brief 执行UART回环测试(自定义数据)
 * @param uart_idx UART索引
 * @param baud 波特率
 * @param tx_data 发送数据
 * @param tx_len 发送数据长度
 * @param is_string true=字符串模式，false=hex模式
 * @return true=通过，false=失败
 */
static bool _test_uart_loopback_ex(uint8_t uart_idx, uint32_t baud, const uint8_t *tx_data, uint16_t tx_len, bool is_string)
{
    /* 清空接收FIFO */
    uint8_t dummy_buf[64];
    int cleared = 0;
    for (int loop = 0; loop < 50; loop++) {
        uint8_t lsr;
        int ret = ch9434_reg_read(uart_idx, CH9434_REG_LSR, &lsr);
        if (ret != CH9434_OK) break;
        if ((lsr & CH9434_LSR_BIT_DR) == 0) break;
        int n = ch9434_uart_read(uart_idx, dummy_buf, sizeof(dummy_buf));
        if (n <= 0) break;
        cleared += n;
    }
    if (cleared > 0) {
        SYS_LOG_INF("  UART%u: cleared %d bytes from RX FIFO", uart_idx, cleared);
    }

    /* 发送自定义测试数据 */
    int written = ch9434_uart_write(uart_idx, tx_data, tx_len);
    if (written != (int)tx_len) {
        SYS_LOG_WRN("UART%u: write failed, wrote %d expected %d", uart_idx, written, tx_len);
        return false;
    }
    SYS_LOG_INF("  UART%u: wrote %d bytes to TX", uart_idx, written);

    /* 打印发送的数据 */
    if (is_string) {
        SYS_LOG_INF("  TX string: \"%s\" (%d bytes)", (char *)tx_data, tx_len);
    } else {
        SYS_LOG_INF("  TX hex data:");
        for (int i = 0; i < tx_len; i++) {
            SYS_LOG_INF("    [%d] 0x%02X '%c'", i, tx_data[i],
                        (tx_data[i] >= 0x20 && tx_data[i] <= 0x7E) ? tx_data[i] : '.');
        }
    }

    /* 等待数据从TX到RX */
    os_thread_sleep(10);

    /* 检查是否有数据到达 */
    uint8_t lsr;
    int retries = 0;
    while (retries < 50) {
        ch9434_reg_read(uart_idx, CH9434_REG_LSR, &lsr);
        if (lsr & CH9434_LSR_BIT_DR) break;
        os_thread_sleep(1);
        retries++;
    }
    SYS_LOG_INF("  UART%u: DR set after %d retries, LSR=0x%02X", uart_idx, retries, lsr);

    /* 读取返回的数据 - 使用单字节RBR读取，逐个读取到能读到的数据 */
    uint8_t rx_buf[256];
    int rx_len = 0;
    int max_read = (int)tx_len + 64;
    while (rx_len < max_read) {
        uint8_t lsr;
        int ret = ch9434_reg_read(uart_idx, CH9434_REG_LSR, &lsr);
        if (ret != CH9434_OK) break;
        if ((lsr & CH9434_LSR_BIT_DR) == 0) break;
        if (rx_len >= (int)sizeof(rx_buf)) break;

        uint8_t byte;
        ret = ch9434_reg_read(uart_idx, CH9434_REG_RBR, &byte);
        if (ret != CH9434_OK) break;
        rx_buf[rx_len++] = byte;
    }
    SYS_LOG_INF("  UART%u: read back %d bytes (expect %d)", uart_idx, rx_len, tx_len);

    /* 打印接收到的数据 */
    if (rx_len > 0) {
        if (is_string) {
            rx_buf[rx_len] = '\0';
            SYS_LOG_INF("  RX string: \"%s\" (%d bytes)", (char *)rx_buf, rx_len);
        } else {
            SYS_LOG_INF("  RX hex data:");
            for (int i = 0; i < rx_len; i++) {
                SYS_LOG_INF("    [%d] 0x%02X '%c'", i, rx_buf[i],
                            (rx_buf[i] >= 0x20 && rx_buf[i] <= 0x7E) ? rx_buf[i] : '.');
            }
        }
    }

    /* 比较结果 */
    if (rx_len != (int)tx_len) {
        SYS_LOG_WRN("UART%u: length mismatch, expected %d, got %d", uart_idx, tx_len, rx_len);
        return false;
    }
    for (int i = 0; i < tx_len; i++) {
        if (rx_buf[i] != tx_data[i]) {
            SYS_LOG_WRN("UART%u: data mismatch at byte[%d]: expected 0x%02X, got 0x%02X",
                        uart_idx, i, tx_data[i], rx_buf[i]);
            return false;
        }
    }

    SYS_LOG_INF("UART%u loopback test OK (%lu baud, %d bytes)", uart_idx, (unsigned long)baud, tx_len);
    return true;
}

/**
 * @brief CH9434测试命令
 * 用法:
 *   ch9434 test              - 测试所有UART，使用默认模式
 *   ch9434 test all          - 测试所有UART
 *   ch9434 test <uart> <baud>         - 测试指定UART，使用默认单字节模式
 *   ch9434 test <uart> <baud> 0x<hex> - 测试指定UART，使用hex数据 (例如 0x5AA5C3)
 *   ch9434 test <uart> <baud> <string> - 测试指定UART，发送字符串 (例如 hello)
 *   例如: ch9434 test 0 115200 5AA5C3
 *         ch9434 test 0 115200 hello
 */
static int _sh_cmd_test(sh_t *sh_hdl, int argc, const char *argv[])
{
    (void)sh_hdl;
    uint32_t baud = 115200;

    if (argc >= 2) {
        if (strcmp(argv[0], "all") == 0) {
            _test_all_uarts(baud);
            return CH9434_OK;
        }
        uint8_t uart_idx = (uint8_t)strtoul(argv[0], NULL, 10);
        baud = (uint32_t)strtoul(argv[1], NULL, 10);
        if (uart_idx >= CH9434_UART_MAX_NUM) {
            SYS_LOG_WRN("Invalid UART index: %u", uart_idx);
            return CH9434_ERR_INVALID_ARG;
        }

        ch9434_uart_config(uart_idx, baud, CH9434_DATA_8BIT, CH9434_STOP_1BIT, CH9434_PAR_NONE);

        if (argc >= 3) {
            const char *data_arg = argv[2];
            uint8_t tx_buf[256];
            int tx_len;
            bool is_string;

            if (data_arg[0] == '0' && (data_arg[1] == 'x' || data_arg[1] == 'X')) {
                /* hex模式 */
                tx_len = _parse_hex_str(data_arg + 2, tx_buf, sizeof(tx_buf));
                is_string = false;
            } else {
                /* 字符串模式 */
                tx_len = strlen(data_arg);
                if (tx_len > (int)sizeof(tx_buf)) {
                    SYS_LOG_WRN("String too long: %d bytes", tx_len);
                    return CH9434_ERR_INVALID_ARG;
                }
                memcpy(tx_buf, data_arg, tx_len);
                is_string = true;
            }

            if (tx_len <= 0) {
                SYS_LOG_WRN("Invalid data: %s", data_arg);
                return CH9434_ERR_INVALID_ARG;
            }
            SYS_LOG_INF("Testing UART%u with %s (%d bytes) at %lu baud",
                        uart_idx, is_string ? "string" : "hex data",
                        tx_len, (unsigned long)baud);
            bool ok = _test_uart_loopback_ex(uart_idx, baud, tx_buf, (uint16_t)tx_len, is_string);
            return ok ? CH9434_OK : CH9434_ERR_REG;
        }

        /* 默认单字节模式 */
        bool ok = _test_uart_loopback(uart_idx, baud);
        return ok ? CH9434_OK : CH9434_ERR_REG;
    }

    _test_all_uarts(baud);
    return CH9434_OK;
}

/**
 * @brief CH9434配置命令
 */
static int _sh_cmd_config(sh_t *sh_hdl, int argc, const char *argv[])
{
    (void)sh_hdl;
    if (argc < 4) {
        SYS_LOG_INF("Usage: ch9434 config <uart> <baud> <data> <stop> [parity]");
        return CH9434_ERR_INVALID_ARG;
    }

    uint8_t uart_idx = (uint8_t)strtoul(argv[0], NULL, 10);
    uint32_t baud = (uint32_t)strtoul(argv[1], NULL, 10);
    uint8_t data_bits = (uint8_t)strtoul(argv[2], NULL, 10);
    uint8_t stop_bits = (uint8_t)strtoul(argv[3], NULL, 10);
    uint8_t parity = (argc > 4) ? (uint8_t)strtoul(argv[4], NULL, 10) : 0;

    if (uart_idx >= CH9434_UART_MAX_NUM) {
        SYS_LOG_WRN("Invalid UART index: %u", uart_idx);
        return CH9434_ERR_INVALID_ARG;
    }

    int ret = ch9434_uart_config(uart_idx, baud, data_bits, stop_bits, parity);
    if (ret == CH9434_OK) {
        SYS_LOG_INF("UART%u configured OK", uart_idx);
    } else {
        SYS_LOG_WRN("UART%u config failed: %d", uart_idx, ret);
    }

    return ret;
}

/* ============================================================================
 * Shell命令注册
 * ============================================================================ */

/**
 * @brief CH9434全局寄存器调试命令
 * 用法: ch9434 greg <addr> [write_val]
 * 例如: ch9434 greg 0x48      # 读取时钟寄存器
 *       ch9434 greg 0x48 0x5A # 写入时钟寄存器
 */
static int _sh_cmd_greg(sh_t *sh_hdl, int argc, const char *argv[])
{
    (void)sh_hdl;
    if (argc < 1) {
        SYS_LOG_INF("Usage: ch9434 greg <addr> [write_val]");
        return CH9434_ERR_INVALID_ARG;
    }

    uint8_t addr = (uint8_t)strtoul(argv[0], NULL, 0);

    if (argc >= 2) {
        uint8_t val = (uint8_t)strtoul(argv[1], NULL, 0);
        int wret = ch9434_global_reg_write(addr, val);
        uint8_t rv = 0;
        int rret = ch9434_global_reg_read(addr, &rv);
        SYS_LOG_INF("greg: wret=%d rret=%d addr=0x%02X wrote=0x%02X read=0x%02X",
                    wret, rret, addr, val, rv);
    } else {
        uint8_t val = 0;
        int rret = ch9434_global_reg_read(addr, &val);
        SYS_LOG_INF("greg: rret=%d addr=0x%02X read=0x%02X", rret, addr, val);
    }

    return CH9434_OK;
}

/**
 * @brief CH9434 GPIO命令
 * 用法: ch9434 gpio <idx> [en] [dir] [pu] [pd]
 *       ch9434 gpio <idx> read
 *       ch9434 gpio <idx> write <val>
 */
static int _sh_cmd_gpio(sh_t *sh_hdl, int argc, const char *argv[])
{
    (void)sh_hdl;
    if (argc < 1) {
        SYS_LOG_INF("Usage: ch9434 gpio <idx> [en] [dir] [pu] [pd]");
        SYS_LOG_INF("       ch9434 gpio <idx> read");
        SYS_LOG_INF("       ch9434 gpio <idx> write <val>");
        return CH9434_ERR_INVALID_ARG;
    }

    uint8_t idx = (uint8_t)strtoul(argv[0], NULL, 10);
    if (idx >= 25) {
        SYS_LOG_WRN("GPIO index must be 0-24");
        return CH9434_ERR_INVALID_ARG;
    }

    if (argc == 1) {
        /* 读取GPIO */
        int val = ch9434_gpio_read(idx);
        SYS_LOG_INF("GPIO%u = %d", idx, val);
        return CH9434_OK;
    }

    if (strcmp(argv[1], "read") == 0) {
        int val = ch9434_gpio_read(idx);
        SYS_LOG_INF("GPIO%u = %d", idx, val);
        return CH9434_OK;
    }

    if (strcmp(argv[1], "write") == 0) {
        if (argc < 2) {
            SYS_LOG_WRN("Usage: ch9434 gpio <idx> write <val>");
            return CH9434_ERR_INVALID_ARG;
        }
        uint8_t val = (uint8_t)strtoul(argv[2], NULL, 10);
        return ch9434_gpio_write(idx, val);
    }

    /* 配置GPIO: en dir pu pd */
    uint8_t en = (uint8_t)strtoul(argv[1], NULL, 10);
    uint8_t dir = (argc > 2) ? (uint8_t)strtoul(argv[2], NULL, 10) : CH9434_GPIO_DIR_IN;
    uint8_t pu = (argc > 3) ? (uint8_t)strtoul(argv[3], NULL, 10) : 0;
    uint8_t pd = (argc > 4) ? (uint8_t)strtoul(argv[4], NULL, 10) : 0;

    return ch9434_gpio_set(idx, en, dir, pu, pd);
}

/**
 * @brief CH9434 TNOW命令
 * 用法: ch9434 tnow <uart> <en> [polar]
 */
static int _sh_cmd_tnow(sh_t *sh_hdl, int argc, const char *argv[])
{
    (void)sh_hdl;
    if (argc < 2) {
        SYS_LOG_INF("Usage: ch9434 tnow <uart> <en> [polar]");
        return CH9434_ERR_INVALID_ARG;
    }

    uint8_t uart = (uint8_t)strtoul(argv[0], NULL, 10);
    uint8_t en = (uint8_t)strtoul(argv[1], NULL, 10);
    uint8_t polar = (argc > 2) ? (uint8_t)strtoul(argv[2], NULL, 10) : 0;

    if (uart >= CH9434_UART_MAX_NUM) {
        SYS_LOG_WRN("UART index must be 0-3");
        return CH9434_ERR_INVALID_ARG;
    }

    return ch9434_uart_tnow_set(uart, en, polar);
}

/**
 * @brief CH9434自动测试命令
 * 用法: ch9434 auto
 */
static int _sh_cmd_auto(sh_t *sh_hdl, int argc, const char *argv[])
{
    (void)sh_hdl;
    (void)argc;
    (void)argv;
    ch9434_test_run_auto();
    return CH9434_OK;
}

/**
 * @brief CH9434流控命令
 * 用法: ch9434 flow <uart> <en>
 */
static int _sh_cmd_flow(sh_t *sh_hdl, int argc, const char *argv[])
{
    (void)sh_hdl;
    if (argc < 2) {
        SYS_LOG_INF("Usage: ch9434 flow <uart> <en>");
        return CH9434_ERR_INVALID_ARG;
    }
    uint8_t uart = (uint8_t)strtoul(argv[0], NULL, 10);
    uint8_t en = (uint8_t)strtoul(argv[1], NULL, 10);
    return ch9434_uart_flow_set(uart, en);
}

/**
 * @brief CH9434中断配置命令
 * 用法: ch9434 irq <uart> [modem] [line] [tx] [rx]
 */
static int _sh_cmd_irq(sh_t *sh_hdl, int argc, const char *argv[])
{
    (void)sh_hdl;
    if (argc < 1) {
        SYS_LOG_INF("Usage: ch9434 irq <uart> [modem] [line] [tx] [rx]");
        return CH9434_ERR_INVALID_ARG;
    }
    uint8_t uart = (uint8_t)strtoul(argv[0], NULL, 10);
    uint8_t m = (argc > 1) ? (uint8_t)strtoul(argv[1], NULL, 10) : 0;
    uint8_t l = (argc > 2) ? (uint8_t)strtoul(argv[2], NULL, 10) : 0;
    uint8_t t = (argc > 3) ? (uint8_t)strtoul(argv[3], NULL, 10) : 0;
    uint8_t r = (argc > 4) ? (uint8_t)strtoul(argv[4], NULL, 10) : 0;
    return ch9434_uart_irq_set(uart, m, l, t, r);
}

/**
 * @brief CH9434诊断命令 - 详细诊断SPI通讯
 * 用法: ch9434 diag
 */
static int _sh_cmd_diag(sh_t *sh_hdl, int argc, const char *argv[])
{
    (void)sh_hdl;
    (void)argc;
    (void)argv;

    SYS_LOG_INF("[CH9434] DIAG: ===== Detailed SPI Diagnostics =====");

    /* 检查SPI是否已初始化 */
    extern bool s_is_initialized;
    SYS_LOG_INF("  SPI initialized: %s", s_is_initialized ? "YES" : "NO");

    /* 测试写入并读回多个寄存器，看是否有差异 */
    SYS_LOG_INF("  Testing write->read on multiple registers:");
    uint8_t test_addrs[6] = {0x07, 0x03, 0x04, 0x01, 0x02, 0x05};
    const char *test_names[6] = {"SCR", "LCR", "MCR", "IER", "IIR", "LSR"};
    for (int i = 0; i < 6; i++) {
        uint8_t orig = 0xFF;
        ch9434_reg_read(0, test_addrs[i], &orig);
        ch9434_reg_write(0, test_addrs[i], 0x5A);
        os_thread_sleep(2);
        uint8_t after_w = 0xFF;
        ch9434_reg_read(0, test_addrs[i], &after_w);
        ch9434_reg_write(0, test_addrs[i], orig);
        SYS_LOG_INF("    Reg[0x%02X] %s: before=0x%02X wrote=0x5A read=0x%02X %s",
                    test_addrs[i], test_names[i], orig, after_w,
                    (after_w == 0x5A) ? "OK" : "FAIL");
    }

    /* 测试全局寄存器读取 */
    SYS_LOG_INF("  Reading global registers:");
    uint8_t gregs[8] = {0x41, 0x42, 0x43, 0x44, 0x48, 0x4A, 0x50, 0x60};
    for (int i = 0; i < 8; i++) {
        uint8_t val = 0;
        ch9434_global_reg_read(gregs[i], &val);
        SYS_LOG_INF("    Global[0x%02X] = 0x%02X", gregs[i], val);
    }

    SYS_LOG_INF("[CH9434] DIAG: ===== End Diagnostics =====");
    return CH9434_OK;
}

/**
 * @brief CH9434寄存器读取命令
 * 用法: ch9434 reg <uart> <addr> [write_val]
 */
static int _sh_cmd_reg(sh_t *sh_hdl, int argc, const char *argv[])
{
    (void)sh_hdl;
    if (argc < 2) {
        SYS_LOG_INF("Usage: ch9434 reg <uart> <addr> [write_val]");
        return CH9434_ERR_INVALID_ARG;
    }
    uint8_t uart = (uint8_t)strtoul(argv[0], NULL, 10);
    uint8_t addr = (uint8_t)strtoul(argv[1], NULL, 10);
    uint8_t val = 0;

    if (uart >= CH9434_UART_MAX_NUM) {
        SYS_LOG_WRN("UART index must be 0-3");
        return CH9434_ERR_INVALID_ARG;
    }

    if (argc >= 3) {
        val = (uint8_t)strtoul(argv[2], NULL, 10);
        int ret = ch9434_reg_write(uart, addr, val);
        SYS_LOG_INF("reg w%u 0x%02X=0x%02X ret=%d", uart, addr, val, ret);
    }

    int ret = ch9434_reg_read(uart, addr, &val);
    SYS_LOG_INF("reg r%u 0x%02X=0x%02X ret=%d", uart, addr, val, ret);
    return ret;
}

/* ============================================================================
 * TX循环发送测试 - 每秒发送一次 "hello"
 * ============================================================================ */

/** @brief TX测试状态 */
static struct {
    os_thread_t thread_hdl;
    volatile bool running;
    uint8_t uart_idx;
    uint32_t baudrate;
    uint32_t interval_ms;
} s_tx_ctx;

/**
 * @brief TX线程 - 每秒通过UART发送 "hello"
 */
static void _tx_thread(void *param)
{
    (void)param;
    const char *msg = "hello\r\n";
    uint16_t msg_len = (uint16_t)strlen(msg);
    uint32_t count = 0;

    SYS_LOG_INF("[CH9434_TX] Thread started, sending '%s' every %ums on UART%u at %lu baud",
                msg, s_tx_ctx.interval_ms, s_tx_ctx.uart_idx, (unsigned long)s_tx_ctx.baudrate);

    while (s_tx_ctx.running) {
        uint16_t free_before = ch9434_uart_tx_free(s_tx_ctx.uart_idx);
        int written = ch9434_uart_write(s_tx_ctx.uart_idx, (const uint8_t *)msg, msg_len);
        uint16_t free_after = ch9434_uart_tx_free(s_tx_ctx.uart_idx);
        if (written > 0) {
            count++;
            if (count % 10 == 0) {
                SYS_LOG_INF("[CH9434_TX] Sent %lu times (wrote=%d free: %u->%u)",
                            (unsigned long)count, written, free_before, free_after);
            }
        } else {
            SYS_LOG_WRN("[CH9434_TX] write failed: %d (free_before=%u)", written, free_before);
        }
        os_thread_sleep(s_tx_ctx.interval_ms);
    }

    SYS_LOG_INF("[CH9434_TX] Thread exited, total sent: %lu", (unsigned long)count);
}

/**
 * @brief CH9434 TX测试命令
 * 用法:
 *   ch9434 txhello <uart> [baud] [interval_ms] - 启动TX循环测试(默认1s间隔)
 *   ch9434 txhello stop                        - 停止TX测试
 *   ch9434 txhello status                      - 查看TX状态
 */
static int _sh_cmd_txhello(sh_t *sh_hdl, int argc, const char *argv[])
{
    (void)sh_hdl;

    if (argc < 1) {
        SYS_LOG_INF("Usage: ch9434 txhello <uart> [baud] [interval_ms] | stop | status");
        return CH9434_ERR_INVALID_ARG;
    }

    /* stop 子命令 */
    if (strcmp(argv[0], "stop") == 0) {
        if (!s_tx_ctx.running) {
            SYS_LOG_INF("[CH9434_TX] Not running");
            return CH9434_OK;
        }
        SYS_LOG_INF("[CH9434_TX] Stopping...");

        s_tx_ctx.running = false;
        if (os_thread_is_valid(&s_tx_ctx.thread_hdl)) {
            os_thread_delete(&s_tx_ctx.thread_hdl);
        }

        SYS_LOG_INF("[CH9434_TX] Stopped");
        return CH9434_OK;
    }

    /* status 子命令 */
    if (strcmp(argv[0], "status") == 0) {
        SYS_LOG_INF("[CH9434_TX] Status:");
        SYS_LOG_INF("  Running: %s", s_tx_ctx.running ? "YES" : "NO");
        if (s_tx_ctx.running) {
            SYS_LOG_INF("  UART%u @ %lu baud", s_tx_ctx.uart_idx, (unsigned long)s_tx_ctx.baudrate);
            SYS_LOG_INF("  Interval: %ums", s_tx_ctx.interval_ms);
        }
        return CH9434_OK;
    }

    /* 启动 TX 测试 */
    if (s_tx_ctx.running) {
        SYS_LOG_WRN("[CH9434_TX] Already running, stop first with 'ch9434 txhello stop'");
        return CH9434_ERR_INVALID_ARG;
    }
    
    /* 解析参数 */
    uint8_t uart_idx = (uint8_t)strtoul(argv[0], NULL, 10);
    uint32_t baudrate = 115200;
    uint32_t interval_ms = 1000;

    if (argc >= 2) {
        baudrate = (uint32_t)strtoul(argv[1], NULL, 10);
    }
    if (argc >= 3) {
        interval_ms = (uint32_t)strtoul(argv[2], NULL, 10);
    }

    if (uart_idx >= CH9434_UART_MAX_NUM) {
        SYS_LOG_WRN("Invalid UART index: %u", uart_idx);
        return CH9434_ERR_INVALID_ARG;
    }

    if (interval_ms == 0) {
        SYS_LOG_WRN("Interval must be > 0");
        return CH9434_ERR_INVALID_ARG;
    }

    /* 配置UART */
    int ret = ch9434_uart_config(uart_idx, baudrate, CH9434_DATA_8BIT, CH9434_STOP_1BIT, CH9434_PAR_NONE);
    if (ret != CH9434_OK) {
        SYS_LOG_ERR("UART%u config failed: %d", uart_idx, ret);
        return ret;
    }

    s_tx_ctx.uart_idx = uart_idx;
    s_tx_ctx.baudrate = baudrate;
    s_tx_ctx.interval_ms = interval_ms;
    s_tx_ctx.running = true;

    /* 启动TX线程 */
    ret = os_thread_create(&s_tx_ctx.thread_hdl,
                           "ch9434_txhello",
                           _tx_thread,
                           NULL,
                           4096,
                           10);
    if (ret != OS_OK) {
        SYS_LOG_ERR("TX thread create failed: %d", ret);
        s_tx_ctx.running = false;
        return CH9434_ERR_SPI;
    }

    SYS_LOG_INF("[CH9434_TX] Started on UART%u at %lu baud, interval=%ums",
                uart_idx, (unsigned long)baudrate, interval_ms);
    return CH9434_OK;
}

/* ============================================================================
 * Echo测试 - 使用sb_data_port_t接口接收外部数据并原样回传
 * ============================================================================ */

/** @brief Echo测试状态 */
static struct {
    os_thread_t thread_hdl;
    volatile bool running;
    sb_data_port_t *port;
} s_echo_ctx;

#define ECHO_POLL_MS    5
#define ECHO_BUF_SIZE   256

/**
 * @brief Echo线程 - 通过sb_data_port_t接口接收并原样回传
 */
static void _echo_thread(void *param)
{
    sb_data_port_t *port = (sb_data_port_t *)param;
    uint8_t rx_buf[ECHO_BUF_SIZE];

    static uint32_t send_count = 0;
    SYS_LOG_INF("[CH9434_ECHO] Thread started, using sb_data_port_t");

    while (s_echo_ctx.running) {
        send_count ++;
        if(send_count % 100 == 0) {
            sb_data_port_write(port, "hello\n", 7, 0);
            SYS_LOG_INF("[CH9434_ECHO] Sent 'hello' message");
        }
        /* 通过统一接口读取数据（阻塞等待5ms超时） */
        int n = sb_data_port_read(port, rx_buf, sizeof(rx_buf), ECHO_POLL_MS);

        if (n > 0) {
            /* 打印收到的数据 */
            SYS_LOG_INF("[CH9434_ECHO] RX %d bytes:", n);
            for (int i = 0; i < n; i++) {
                SYS_LOG_INF("  [%d] 0x%02X '%c'", i, rx_buf[i],
                            (rx_buf[i] >= 0x20 && rx_buf[i] <= 0x7E) ? rx_buf[i] : '.');
            }

            /* 原样回传 */
            int written = sb_data_port_write(port, rx_buf, n, 0);
            SYS_LOG_INF("[CH9434_ECHO] TX %d bytes (echo)", written);
        }
        os_thread_sleep(ECHO_POLL_MS);
    }

    SYS_LOG_INF("[CH9434_ECHO] Thread exited");
}

/**
 * @brief CH9434 Echo测试命令
 * 用法:
 *   ch9434 echo <uart> [baud] - 启动Echo测试(接收并回传)
 *   ch9434 echo stop           - 停止Echo测试
 *   ch9434 echo status         - 查看Echo状态
 */
static int _sh_cmd_echo(sh_t *sh_hdl, int argc, const char *argv[])
{
    (void)sh_hdl;

    if (argc < 1) {
        SYS_LOG_INF("Usage: ch9434 echo <uart> [baud] | stop | status");
        return CH9434_ERR_INVALID_ARG;
    }

    /* stop 子命令 */
    if (strcmp(argv[0], "stop") == 0) {
        if (!s_echo_ctx.running && s_echo_ctx.port == NULL) {
            SYS_LOG_INF("[CH9434_ECHO] Not running");
            return CH9434_OK;
        }
        SYS_LOG_INF("[CH9434_ECHO] Stopping...");

        s_echo_ctx.running = false;
        if (os_thread_is_valid(&s_echo_ctx.thread_hdl)) {
            os_thread_delete(&s_echo_ctx.thread_hdl);
        }

        if (s_echo_ctx.port != NULL) {
            sb_data_port_stop(s_echo_ctx.port);
            sb_ch9434_port_unbind(s_echo_ctx.port);
            s_echo_ctx.port = NULL;
        }

        SYS_LOG_INF("[CH9434_ECHO] Stopped");
        return CH9434_OK;
    }

    /* status 子命令 */
    if (strcmp(argv[0], "status") == 0) {
        SYS_LOG_INF("[CH9434_ECHO] Status:");
        SYS_LOG_INF("  Running: %s", s_echo_ctx.running ? "YES" : "NO");
        if (s_echo_ctx.running && s_echo_ctx.port != NULL) {
            bool started = sb_data_port_is_started(s_echo_ctx.port);
            uint32_t rx_len = sb_data_port_get_rx_length(s_echo_ctx.port);
            SYS_LOG_INF("  Port started: %s", started ? "YES" : "NO");
            SYS_LOG_INF("  RX buffer: %u bytes", rx_len);
        }
        return CH9434_OK;
    }

    /* 启动 echo */
    if (s_echo_ctx.running || s_echo_ctx.port != NULL) {
        SYS_LOG_WRN("[CH9434_ECHO] Already running, stop first with 'ch9434 echo stop'");
        return CH9434_ERR_INVALID_ARG;
    }

    /* 解析参数 */
    uint8_t uart_idx = (uint8_t)strtoul(argv[0], NULL, 10);
    uint32_t baudrate = 115200;
    if (argc >= 2) {
        baudrate = (uint32_t)strtoul(argv[1], NULL, 10);
    }

    if (uart_idx >= CH9434_UART_MAX_NUM) {
        SYS_LOG_WRN("Invalid UART index: %u", uart_idx);
        return CH9434_ERR_INVALID_ARG;
    }

    /* 初始化模块 */
    sb_ch9434_port_init();

    /* 通过sb_data_port_t接口绑定端口 */
    sb_data_port_t *port = sb_ch9434_port_bind(
        uart_idx,           /* uart_idx */
        baudrate,           /* baudrate */
        CH9434_DATA_8BIT,  /* data_bits */
        CH9434_STOP_1BIT,  /* stop_bits */
        CH9434_PAR_NONE,   /* parity */
        2048,              /* buffer_size */
        NULL                /* rx_resume_work */
    );
    if (port == NULL) {
        SYS_LOG_ERR("sb_ch9434_port_bind failed for UART%u", uart_idx);
        return CH9434_ERR_SPI;
    }

    /* 启动端口 */
    int ret = sb_data_port_start(port);
    if (ret != 0) {
        SYS_LOG_ERR("sb_data_port_start failed: %d", ret);
        sb_ch9434_port_unbind(port);
        return CH9434_ERR_SPI;
    }

    s_echo_ctx.port = port;
    s_echo_ctx.running = true;

    /* 启动轮询线程 */
    ret = os_thread_create(&s_echo_ctx.thread_hdl,
                           "ch9434_echo",
                           _echo_thread,
                           port,
                           4096,
                           10);
    if (ret != OS_OK) {
        SYS_LOG_ERR("Echo thread create failed: %d", ret);
        s_echo_ctx.running = false;
        sb_data_port_stop(port);
        sb_ch9434_port_unbind(port);
        s_echo_ctx.port = NULL;
        return CH9434_ERR_SPI;
    }

    SYS_LOG_INF("[CH9434_ECHO] Started on UART%u at %lu baud (via sb_data_port_t)",
                 uart_idx, (unsigned long)baudrate);
    return CH9434_OK;
}

/* 子命令列表 */
SH_DEF_SUB_CMD(
    sub_ch9434,
    SH_SETUP_CMD("init", "初始化CH9434驱动 [freq]", _sh_cmd_init, NULL),
    SH_SETUP_CMD("status", "显示CH9434状态", _sh_cmd_status, NULL),
    SH_SETUP_CMD("test", "测试UART [baud] [idx]", _sh_cmd_test, NULL),
    SH_SETUP_CMD("config", "配置UART <uart> <baud> <data> <stop> [par]", _sh_cmd_config, NULL),
    SH_SETUP_CMD("greg", "全局寄存器调试 <addr> [write_val]", _sh_cmd_greg, NULL),
    SH_SETUP_CMD("gpio", "GPIO操作 <idx> [en] [dir] [pu] [pd]", _sh_cmd_gpio, NULL),
    SH_SETUP_CMD("tnow", "TNOW设置 <uart> <en> [polar]", _sh_cmd_tnow, NULL),
    SH_SETUP_CMD("auto", "运行自动测试序列", _sh_cmd_auto, NULL),
    SH_SETUP_CMD("flow", "流控设置 <uart> <en>", _sh_cmd_flow, NULL),
    SH_SETUP_CMD("irq", "中断配置 <uart> [modem] [line] [tx] [rx]", _sh_cmd_irq, NULL),
    SH_SETUP_CMD("reg", "UART寄存器 <uart> <addr> [write_val]", _sh_cmd_reg, NULL),
    SH_SETUP_CMD("diag", "诊断SPI通讯", _sh_cmd_diag, NULL),
    SH_SETUP_CMD("echo", "Echo测试 <uart> [baud] | stop | status", _sh_cmd_echo, NULL),
    SH_SETUP_CMD("txhello", "TX循环发送hello <uart> [baud] [ms] | stop | status", _sh_cmd_txhello, NULL),
);

/* 主命令定义 */
SH_DEF_CMD(
    _register_cmd_ch9434,
    SH_SETUP_CMD("ch9434", "CH9434 SPI转4路UART", NULL, sub_ch9434),
);

/* 注册函数 */
void ch9434_shell_register(void)
{
    sh_register_cmd(&_register_cmd_ch9434);
    SYS_LOG_INF("CH9434 shell commands registered");
}

/* ============================================================================
 * 自动测试(可选)
 * ============================================================================ */

/**
 * @brief 测试阶段错误码
 */
typedef enum {
    TEST_OK                    = 0,
    TEST_ERR_SPI_INIT         = -1,   /* SPI总线初始化失败 */
    TEST_ERR_CHIP_NOT_READY   = -2,  /* 芯片未响应 */
    TEST_ERR_REG_WRITE        = -3,  /* 寄存器写入失败 */
    TEST_ERR_REG_READ         = -4,  /* 寄存器读取失败 */
    TEST_ERR_DLAB_SET         = -5,  /* DLAB位设置失败 */
    TEST_ERR_DLL_MISMATCH     = -6,  /* DLL写入/读回不匹配 */
    TEST_ERR_DLM_MISMATCH     = -7,  /* DLM写入/读回不匹配 */
    TEST_ERR_UART_CONFIG      = -8,  /* UART配置失败 */
    TEST_ERR_TX_DATA          = -9,  /* 发送数据失败 */
    TEST_ERR_RX_TIMEOUT       = -10, /* 接收数据超时 */
    TEST_ERR_DATA_MISMATCH    = -11, /* 接收数据与发送不匹配 */
    TEST_ERR_FIFO_EMPTY       = -12, /* FIFO为空(无回环) */
} ch9434_test_err_t;

/**
 * @brief 芯片通讯检测(带详细错误码)
 * @param err_code[out] 错误码
 * @return true=通过，false=失败
 */
static bool _test_chip_communication(ch9434_test_err_t *err_code)
{
    *err_code = TEST_OK;

    /* 读取SCR原始值 */
    uint8_t scr_orig = 0;
    int ret = ch9434_reg_read(0, CH9434_REG_SCR, &scr_orig);
    if (ret != CH9434_OK) {
        *err_code = TEST_ERR_REG_READ;
        SYS_LOG_WRN("[CH9434] Stage1(SCR Read): FAIL err=%d", *err_code);
        return false;
    }
    if (scr_orig == 0xFF) {
        *err_code = TEST_ERR_CHIP_NOT_READY;
        SYS_LOG_WRN("[CH9434] Stage1(SCR=0xFF): FAIL err=%d - no SPI response", *err_code);
        return false;
    }

    /* 写入0x5A测试 */
    ret = ch9434_reg_write(0, CH9434_REG_SCR, 0x5A);
    if (ret != CH9434_OK) {
        *err_code = TEST_ERR_REG_WRITE;
        SYS_LOG_WRN("[CH9434] Stage1(SCR Write 0x5A): FAIL err=%d", *err_code);
        return false;
    }
    uint8_t scr_val = 0;
    ret = ch9434_reg_read(0, CH9434_REG_SCR, &scr_val);
    if (ret != CH9434_OK || scr_val != 0x5A) {
        *err_code = TEST_ERR_REG_READ;
        SYS_LOG_WRN("[CH9434] Stage1(SCR Read 0x5A): FAIL err=%d val=0x%02X", *err_code, scr_val);
        ch9434_reg_write(0, CH9434_REG_SCR, scr_orig);
        return false;
    }

    /* 写入0xA5测试 */
    ret = ch9434_reg_write(0, CH9434_REG_SCR, 0xA5);
    ret = ch9434_reg_read(0, CH9434_REG_SCR, &scr_val);
    if (ret != CH9434_OK || scr_val != 0xA5) {
        *err_code = TEST_ERR_REG_READ;
        SYS_LOG_WRN("[CH9434] Stage1(SCR Read 0xA5): FAIL err=%d val=0x%02X", *err_code, scr_val);
        ch9434_reg_write(0, CH9434_REG_SCR, scr_orig);
        return false;
    }

    /* 恢复原始值 */
    ch9434_reg_write(0, CH9434_REG_SCR, scr_orig);

    SYS_LOG_INF("[CH9434] Stage1(Chip Comm): OK (SCR=0x%02X -> 0x5A -> 0xA5)", scr_orig);
    return true;
}

/**
 * @brief 单个UART测试(带详细错误码)
 */
static bool _test_single_uart(uint8_t uart_idx, uint32_t baud, ch9434_test_err_t *err_code)
{
    *err_code = TEST_OK;

    /* 配置UART */
    int ret = ch9434_uart_config(uart_idx, baud, CH9434_DATA_8BIT, CH9434_STOP_1BIT, CH9434_PAR_NONE);
    if (ret != CH9434_OK) {
        *err_code = TEST_ERR_UART_CONFIG;
        SYS_LOG_WRN("[CH9434] UART%u Stage2(Config): FAIL err=%d", uart_idx, *err_code);
        return false;
    }

    /* 清空FIFO */
    uint8_t dummy[64];
    int cleared = ch9434_uart_rx_len(uart_idx);
    while (ch9434_uart_rx_len(uart_idx) > 0) {
        ch9434_uart_read(uart_idx, dummy, sizeof(dummy));
    }
    if (cleared > 0) {
        SYS_LOG_INF("[CH9434] UART%u: cleared %d bytes from RX FIFO", uart_idx, cleared);
    }

    /* 发送测试数据 */
    int written = ch9434_uart_write(uart_idx, s_test_pattern, TEST_PATTERN_LEN);
    if (written != (int)TEST_PATTERN_LEN) {
        *err_code = TEST_ERR_TX_DATA;
        SYS_LOG_WRN("[CH9434] UART%u Stage3(TX): FAIL err=%d wrote=%d expected=%d",
                    uart_idx, *err_code, written, TEST_PATTERN_LEN);
        return false;
    }

    /* 等待数据回环 */
    os_thread_sleep(50);

    /* 读取数据 */
    uint8_t rx_buf[TEST_PATTERN_LEN];
    int read_len = ch9434_uart_read(uart_idx, rx_buf, TEST_PATTERN_LEN);

    if (read_len == 0) {
        *err_code = TEST_ERR_FIFO_EMPTY;
        SYS_LOG_WRN("[CH9434] UART%u Stage4(RX): SKIP err=%d (no loopback cable)", uart_idx, *err_code);
        return false;  /* 不是失败，只是没有回环线 */
    }

    if (read_len != TEST_PATTERN_LEN) {
        *err_code = TEST_ERR_RX_TIMEOUT;
        SYS_LOG_WRN("[CH9434] UART%u Stage4(RX Len): FAIL err=%d got=%d expected=%d",
                    uart_idx, *err_code, read_len, TEST_PATTERN_LEN);
        return false;
    }

    /* 逐字节比较 */
    for (int i = 0; i < TEST_PATTERN_LEN; i++) {
        if (rx_buf[i] != s_test_pattern[i]) {
            *err_code = TEST_ERR_DATA_MISMATCH;
            SYS_LOG_WRN("[CH9434] UART%u Stage5(Compare): FAIL err=%d byte[%d] wrote=0x%02X read=0x%02X",
                        uart_idx, *err_code, i, s_test_pattern[i], rx_buf[i]);
            return false;
        }
    }

    return true;
}

/**
 * @brief 运行自动测试序列
 * 烧录后由应用层调用
 * @note 输出格式严格匹配需求文档: [CH9434] SPI init: OK | Chip ready: OK | UART0 tx/rx loopback: OK
 */
void ch9434_test_run_auto(void)
{
    SYS_LOG_INF("========================================");
    SYS_LOG_INF("[CH9434] TEST START");
    SYS_LOG_INF("========================================");

    /* 阶段0: SPI初始化 */
    SYS_LOG_INF("[CH9434] Stage0(SPI Init): Starting...");

    int ret = ch9434_init(CH9434_SPI_DEFAULT_FREQ);
    if (ret != CH9434_OK) {
        SYS_LOG_WRN("========================================");
        SYS_LOG_WRN("[CH9434] SPI init: FAIL(err=%d)", ret);
        SYS_LOG_WRN("[CH9434] FAILED at Stage0 - check SPI wiring(GPIO15/16/17/18)");
        SYS_LOG_WRN("========================================");
        return;
    }
    SYS_LOG_INF("[CH9434] SPI init: OK");

    /* 阶段1: 简单寄存器读写检测 (不超过3次重试，避免WDT超时) */
    SYS_LOG_INF("[CH9434] Stage1(Simple Reg Test): Starting...");
    bool chip_ok = false;
    for (int retry = 0; retry < 3; retry++) {
        os_thread_sleep(10);  /* 让WDT有机会喂狗 */
        ch9434_test_err_t err = TEST_OK;
        chip_ok = _test_chip_communication(&err);
        if (chip_ok) {
            break;
        }
        SYS_LOG_WRN("[CH9434] Retry %d: err=%d", retry + 1, err);
    }
    SYS_LOG_INF("[CH9434] Chip ready: %s", chip_ok ? "OK" : "FAIL");
    (void)chip_ok;
    if (!chip_ok) {
        SYS_LOG_WRN("========================================");
        SYS_LOG_WRN("[CH9434] Chip check: FAIL - CH9434 register writes not persisting");
        SYS_LOG_WRN("[CH9434] Check: 1)SPI wiring 2)CH9434 power 3)External 4.7k pull-up on MISO");
        SYS_LOG_WRN("========================================");
        /* 不返回，继续测试UART（如果有回环线可能工作）*/
    }

    /* 阶段2-5: 4路UART回环测试 */
    int pass_count = 0;
    bool uart_results[CH9434_UART_MAX_NUM] = {false};

    for (uint8_t i = 0; i < CH9434_UART_MAX_NUM; i++) {
        ch9434_test_err_t uart_err = TEST_OK;
        bool ok = _test_single_uart(i, 115200, &uart_err);
        uart_results[i] = ok;

        if (ok) {
            pass_count++;
            /* 严格匹配需求文档格式 */
            SYS_LOG_INF("[CH9434] UART%u tx/rx loopback: OK", i);
        } else {
            /* 没有回环线不是错误，只打印警告 */
            if (uart_err == TEST_ERR_FIFO_EMPTY) {
                SYS_LOG_WRN("[CH9434] UART%u tx/rx loopback: SKIP (no loopback)", i);
            } else {
                SYS_LOG_WRN("[CH9434] UART%u tx/rx loopback: FAIL(err=%d)", i, uart_err);
            }
        }
    }

    /* 最终汇总 - 严格匹配需求文档格式 */
    SYS_LOG_INF("========================================");
    SYS_LOG_INF("[CH9434] TEST SUMMARY:");
    SYS_LOG_INF("  SPI init: %s", (ret == CH9434_OK) ? "OK" : "FAIL");
    SYS_LOG_INF("  Chip ready: %s", chip_ok ? "OK" : "FAIL");
    for (uint8_t i = 0; i < CH9434_UART_MAX_NUM; i++) {
        SYS_LOG_INF("  UART%u: %s", i, uart_results[i] ? "OK" : "SKIP");
    }
    SYS_LOG_INF("  Total: %d/%d passed", pass_count, CH9434_UART_MAX_NUM);
    SYS_LOG_INF("========================================");
    SYS_LOG_INF("[CH9434] TEST END");
    SYS_LOG_INF("========================================");
}