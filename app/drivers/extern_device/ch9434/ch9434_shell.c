/**
 * @file ch9434_shell.c
 * @brief CH9434M Shell 命令实现
 * @version 1.0
 * @date 2026-05-14
 *
 * 提供命令行接口用于调试和测试 CH9434 驱动
 * 命令格式: ch9434 <sub-command> [arguments...]
 */

#include "ch9434_shell.h"
#include "ch9434.h"
#include "ch9434_priv.h"
#include "shell/sh.h"
#include "sh_vset.h"
#include "sys_log.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
#undef SYS_LOG_DOMAIN
#define SYS_LOG_DOMAIN "CH9434_SHELL"

/* ============================================================================
 * 全局状态
 * ============================================================================ */

/** @brief 当前设备的设备 ID (0 或 1) */
static uint8_t s_device_id = 0;

/** @brief 当前 UART 通道号 (默认 0) */
static uint8_t s_uart_ch = 0;

/** @brief 当前波特率 */
static uint32_t s_baudrate = 115200;

/** @brief 解析用的数值变量 */
static uint32_t s_value = 0;

/* ============================================================================
 * 命令函数声明
 * ============================================================================ */

/* 设备管理命令 */
SH_CMD_FN(cmd_init);      /* 初始化 CH9434 设备 */
SH_CMD_FN(cmd_deinit);    /* 反初始化设备 */
SH_CMD_FN(cmd_probe);     /* 检测芯片是否在线 */

/* 寄存器命令 */
SH_CMD_FN(cmd_reg_read);  /* 读取寄存器 */
SH_CMD_FN(cmd_reg_write);  /* 写入寄存器 */
SH_CMD_FN(cmd_status);    /* 显示设备状态 */

/* UART 命令 */
SH_CMD_FN(cmd_uart_init);     /* 初始化 UART 通道 */
SH_CMD_FN(cmd_uart_write);    /* 发送数据 */
SH_CMD_FN(cmd_uart_read);     /* 读取数据 */
SH_CMD_FN(cmd_uart_available);/* 查询可用数据量 */
SH_CMD_FN(cmd_uart_flush);    /* 清空接收缓冲区 */

/* 测试命令 */
SH_CMD_FN(cmd_loopback); /* 开启回环测试 */
SH_CMD_FN(cmd_test);     /* 运行自检测试 */

/* ============================================================================
 * 子命令定义
 * ============================================================================ */

/* 子命令定义 */
SH_DEF_SUB_CMD(
    sub_ch9434,
    SH_SETUP_CMD("init",       "初始化 CH9434 设备 [spi_host=2] [sck] [mosi] [miso] [cs]", cmd_init, NULL),
    SH_SETUP_CMD("deinit",     "反初始化设备", cmd_deinit, NULL),
    SH_SETUP_CMD("probe",      "检测芯片是否在线", cmd_probe, NULL),
    SH_SETUP_CMD("reg-r",      "读取寄存器 <ch> <addr>", cmd_reg_read, NULL),
    SH_SETUP_CMD("reg-w",      "写入寄存器 <ch> <addr> <data>", cmd_reg_write, NULL),
    SH_SETUP_CMD("status",     "显示设备状态", cmd_status, NULL),
    SH_SETUP_CMD("uart-init",  "配置 UART <ch> <baud> [data_bits=8] [stop_bits=1] [parity=0]", cmd_uart_init, NULL),
    SH_SETUP_CMD("uart-write", "发送数据 <ch> <hex-data>", cmd_uart_write, NULL),
    SH_SETUP_CMD("uart-read",  "读取数据 <ch> [len=16]", cmd_uart_read, NULL),
    SH_SETUP_CMD("uart-avail", "查询可用数据量 <ch>", cmd_uart_available, NULL),
    SH_SETUP_CMD("uart-flush", "清空接收缓冲区 <ch>", cmd_uart_flush, NULL),
    SH_SETUP_CMD("loopback",   "开启回环测试 <ch>", cmd_loopback, NULL),
    SH_SETUP_CMD("test",       "运行自检测试 <ch>", cmd_test, NULL),
);

/* 主命令定义 */
SH_DEF_CMD(
    _register_cmd_ch9434,
    SH_SETUP_CMD("ch9434", "CH9434 SPI转4路UART 驱动", NULL, sub_ch9434),
);

/* ============================================================================
 * 辅助函数
 * ============================================================================ */

/**
 * @brief 解析数值参数
 */
static int _parse_value(const char *argv[])
{
    return SET_VAR(&s_value, 0, 0xFFFFFFFF);
}

/**
 * @brief 获取当前设备实例
 */
static ch9434_device_t* _get_device(void)
{
    return ch9434_manager_get_device(s_device_id);
}

/**
 * @brief 打印设备状态信息
 */
static void _print_device_info(sh_t *sh_hdl, ch9434_device_t *device)
{
    if (!device) {
        sh_echo(sh_hdl, "Device not found\r\n");
        return;
    }

    ch9434_stats_t stats;
    ch9434_get_stats(device, &stats);

    sh_echo(sh_hdl, "+--- CH9434 Device %d ---\r\n", s_device_id);
    sh_echo(sh_hdl, "| Initialized: %s\r\n", device->is_initialized ? "Yes" : "No");
    sh_echo(sh_hdl, "| Comm OK:     %s\r\n", device->is_comm_ok ? "Yes" : "No");
    sh_echo(sh_hdl, "| TX count:    %lu\r\n", (unsigned long)stats.tx_count);
    sh_echo(sh_hdl, "| RX count:    %lu\r\n", (unsigned long)stats.rx_count);
    sh_echo(sh_hdl, "| Error count: %lu\r\n", (unsigned long)stats.error_count);
    sh_echo(sh_hdl, "+---------------------\r\n");
}

/* ============================================================================
 * 命令实现: 设备管理
 * ============================================================================ */

/* ch9434 init [spi_host] [sck] [mosi] [miso] [cs] */
SH_CMD_FN(cmd_init)
{
    ch9434_device_t *device = _get_device();
    if (device && device->is_initialized) {
        sh_echo(sh_hdl, "CH9434 device %d already initialized\r\n", s_device_id);
        return 0;
    }

    /* 初始化设备管理器 */
    ch9434_manager_init();

    /* 使用默认 SPI 配置或从参数读取 */
    ch9434_spi_config_t spi_config = {
        .spi_host = SPI2_HOST,
        .sck_gpio = 17,
        .mosi_gpio = 16,
        .miso_gpio = 15,
        .cs_gpio = 18,
        .spi_freq = CH9434_DEFAULT_SPI_FREQ,
        .spi_mode = CH9434_DEFAULT_SPI_MODE,
    };

    /* 解析可选 SPI 配置参数 */
    if (argc >= 1) {
        if (_parse_value(&argv[0]) == 0) spi_config.spi_host = (spi_host_device_t)s_value;
    }
    if (argc >= 2) {
        if (_parse_value(&argv[1]) == 0) spi_config.sck_gpio = (int)s_value;
    }
    if (argc >= 3) {
        if (_parse_value(&argv[2]) == 0) spi_config.mosi_gpio = (int)s_value;
    }
    if (argc >= 4) {
        if (_parse_value(&argv[3]) == 0) spi_config.miso_gpio = (int)s_value;
    }
    if (argc >= 5) {
        if (_parse_value(&argv[4]) == 0) spi_config.cs_gpio = (int)s_value;
    }

    /* 注册设备 */
    int ret = ch9434_manager_register(&spi_config);
    if (ret < 0) {
        sh_echo(sh_hdl, "CH9434 init failed: %d\r\n", ret);
        return ret;
    }

    device = _get_device();
    if (device) {
        /* 初始化时钟模式 (外部晶振 + PLL, 分频 13) */
        ch9434_init_clk_mode(CH9434_ENABLE, CH9434_ENABLE, 13);

        /* 探测设备 */
        ret = ch9434_probe(device);
        if (ret != CH9434_OK) {
            sh_echo(sh_hdl, "CH9434 probe failed: %d\r\n", ret);
            return ret;
        }

        sh_echo(sh_hdl, "CH9434 device %d initialized: SPI%d, GPIO SCK=%d MOSI=%d MISO=%d CS=%d\r\n",
                s_device_id, spi_config.spi_host, spi_config.sck_gpio,
                spi_config.mosi_gpio, spi_config.miso_gpio, spi_config.cs_gpio);
    }

    return 0;
}

/* ch9434 deinit */
SH_CMD_FN(cmd_deinit)
{
    (void)argc;
    (void)argv;

    int ret = ch9434_manager_unregister(s_device_id);
    if (ret == CH9434_OK) {
        sh_echo(sh_hdl, "CH9434 device %d deinitialized\r\n", s_device_id);
    } else {
        sh_echo(sh_hdl, "CH9434 deinit failed: %d\r\n", ret);
    }

    return ret;
}

/* ch9434 probe */
SH_CMD_FN(cmd_probe)
{
    (void)argc;
    (void)argv;

    ch9434_device_t *device = _get_device();
    if (!device || !device->is_initialized) {
        sh_echo(sh_hdl, "Device not initialized, run 'ch9434 init' first\r\n");
        return CH9434_ERR_NOT_INIT;
    }

    int ret = ch9434_probe(device);
    if (ret == CH9434_OK) {
        sh_echo(sh_hdl, "CH9434 found, communication OK\r\n");
    } else {
        sh_echo(sh_hdl, "CH9434 not found or communication error: %d\r\n", ret);
    }

    return ret;
}

/* ============================================================================
 * 命令实现: 寄存器操作
 * ============================================================================ */

/* reg r <ch> <addr> */
SH_CMD_FN(cmd_reg_read)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: reg r <ch> <addr>\r\n");
        return -1;
    }

    /* 解析通道号 */
    if (_parse_value(&argv[0]) != 0) return -1;
    uint8_t ch = s_value & 0x03;

    /* 解析地址 */
    if (_parse_value(&argv[1]) != 0) return -1;
    uint8_t addr = s_value & 0x7F;

    ch9434_device_t *device = _get_device();
    if (!device || !device->is_initialized) {
        sh_echo(sh_hdl, "Device not initialized\r\n");
        return CH9434_ERR_NOT_INIT;
    }

    uint8_t value = ch9434_reg_read(device, addr);
    sh_echo(sh_hdl, "CH9434 UART%d reg[0x%02X] = 0x%02X\r\n", ch, addr, value);

    return 0;
}

/* reg w <ch> <addr> <data> */
SH_CMD_FN(cmd_reg_write)
{
    if (argc < 3) {
        sh_echo(sh_hdl, "Usage: reg w <ch> <addr> <data>\r\n");
        return -1;
    }

    /* 解析通道号 */
    if (_parse_value(&argv[0]) != 0) return -1;
    uint8_t ch = s_value & 0x03;

    /* 解析地址 */
    if (_parse_value(&argv[1]) != 0) return -1;
    uint8_t addr = s_value & 0x7F;

    /* 解析数据 */
    if (_parse_value(&argv[2]) != 0) return -1;
    uint8_t data = s_value & 0xFF;

    ch9434_device_t *device = _get_device();
    if (!device || !device->is_initialized) {
        sh_echo(sh_hdl, "Device not initialized\r\n");
        return CH9434_ERR_NOT_INIT;
    }

    ch9434_reg_write(device, addr, data);
    sh_echo(sh_hdl, "CH9434 UART%d reg[0x%02X] = 0x%02X written\r\n", ch, addr, data);

    return 0;
}

/* status show */
SH_CMD_FN(cmd_status)
{
    (void)argc;
    (void)argv;

    ch9434_device_t *device = _get_device();
    _print_device_info(sh_hdl, device);

    /* 显示各通道状态 */
    if (device && device->is_initialized) {
        sh_echo(sh_hdl, "\r\nUART Channel Status:\r\n");
        for (int i = 0; i < CH9434_UART_CHANNELS; i++) {
            uint8_t lsr = ch9434_uart_read_lsr(device, i);
            uint16_t rx_len = ch9434_uart_get_rx_fifo_len(device, i);
            uint16_t tx_space = ch9434_uart_get_tx_fifo_len(device, i);
            sh_echo(sh_hdl, "  CH%d: LSR=0x%02X, RX=%d, TX_space=%d\r\n",
                    i, lsr, rx_len, tx_space);
        }
    }

    return 0;
}

/* ============================================================================
 * 命令实现: UART 操作
 * ============================================================================ */

/* uart init <ch> <baud> [data_bits] [stop_bits] [parity] */
SH_CMD_FN(cmd_uart_init)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: uart init <ch> <baud> [data_bits=8] [stop_bits=1] [parity=0]\r\n");
        return -1;
    }

    /* 解析通道号 */
    if (_parse_value(&argv[0]) != 0) return -1;
    uint8_t ch = s_value & 0x03;
    s_uart_ch = ch;

    /* 解析波特率 */
    if (_parse_value(&argv[1]) != 0) return -1;
    uint32_t baud = s_value;
    s_baudrate = baud;

    /* 解析可选参数 */
    uint8_t data_bits = 8;
    uint8_t stop_bits = 1;
    uint8_t parity = 0;

    if (argc >= 3) {
        if (_parse_value(&argv[2]) == 0) {
            data_bits = s_value & 0x0F;
        }
    }
    if (argc >= 4) {
        if (_parse_value(&argv[3]) == 0) {
            stop_bits = s_value & 0x0F;
        }
    }
    if (argc >= 5) {
        if (_parse_value(&argv[4]) == 0) {
            parity = s_value & 0x0F;
        }
    }

    ch9434_device_t *device = _get_device();
    if (!device || !device->is_initialized) {
        sh_echo(sh_hdl, "Device not initialized\r\n");
        return CH9434_ERR_NOT_INIT;
    }

    /* 配置 UART 参数 */
    ch9434_uart_config_t config = {
        .baudrate = baud,
        .data_bits = data_bits,
        .stop_bits = stop_bits,
        .parity = parity,
    };

    int ret = ch9434_uart_config(device, ch, &config);
    if (ret == CH9434_OK) {
        sh_echo(sh_hdl, "UART%d configured: %lu bps, %d%s%d\r\n",
                ch, (unsigned long)baud, data_bits,
                parity == 0 ? "N" : (parity == 1 ? "O" : "E"), stop_bits);
    } else {
        sh_echo(sh_hdl, "UART%d config failed: %d\r\n", ch, ret);
    }

    return ret;
}

/* uart write <ch> <hex-data> */
SH_CMD_FN(cmd_uart_write)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: uart write <ch> <hex-data>\r\n");
        return -1;
    }

    /* 解析通道号 */
    if (_parse_value(&argv[0]) != 0) return -1;
    uint8_t ch = s_value & 0x03;

    /* 解析十六进制数据 */
    const char *hex_str = argv[1];
    uint8_t data[256] = {0};
    int data_len = 0;

    /* 解析 hex 字符串 (支持 "48656C6C6F0A" 格式) */
    size_t hex_len = strlen(hex_str);
    for (size_t i = 0; i + 1 < hex_len && data_len < (int)sizeof(data); i += 2) {
        char byte_str[3] = {hex_str[i], hex_str[i + 1], '\0'};
        data[data_len++] = (uint8_t)strtol(byte_str, NULL, 16);
    }

    ch9434_device_t *device = _get_device();
    if (!device || !device->is_initialized) {
        sh_echo(sh_hdl, "Device not initialized\r\n");
        return CH9434_ERR_NOT_INIT;
    }

    int ret = ch9434_uart_write(device, ch, data, data_len);
    sh_echo(sh_hdl, "UART%d wrote %d bytes\r\n", ch, ret);

    return ret >= 0 ? 0 : ret;
}

/* uart read <ch> [len] */
SH_CMD_FN(cmd_uart_read)
{
    if (argc < 1) {
        sh_echo(sh_hdl, "Usage: uart read <ch> [len=16]\r\n");
        return -1;
    }

    /* 解析通道号 */
    if (_parse_value(&argv[0]) != 0) return -1;
    uint8_t ch = s_value & 0x03;

    /* 解析读取长度 */
    uint16_t read_len = 16;
    if (argc >= 2) {
        if (_parse_value(&argv[1]) == 0) {
            read_len = s_value & 0xFF;
            if (read_len == 0) read_len = 16;
        }
    }

    ch9434_device_t *device = _get_device();
    if (!device || !device->is_initialized) {
        sh_echo(sh_hdl, "Device not initialized\r\n");
        return CH9434_ERR_NOT_INIT;
    }

    /* 先检查是否有数据 */
    uint16_t available = ch9434_uart_available(device, ch);
    if (available == 0) {
        sh_echo(sh_hdl, "UART%d: no data available\r\n", ch);
        return 0;
    }

    /* 读取数据 */
    uint8_t buf[256] = {0};
    int ret = ch9434_uart_read(device, ch, buf, read_len, 100);

    if (ret > 0) {
        sh_echo(sh_hdl, "UART%d received %d bytes: ", ch, ret);
        for (int i = 0; i < ret; i++) {
            sh_echo(sh_hdl, "%02X ", buf[i]);
        }
        sh_echo(sh_hdl, "\r\n");
    } else {
        sh_echo(sh_hdl, "UART%d read failed: %d\r\n", ch, ret);
    }

    return ret >= 0 ? 0 : ret;
}

/* uart avail <ch> */
SH_CMD_FN(cmd_uart_available)
{
    if (argc < 1) {
        sh_echo(sh_hdl, "Usage: uart avail <ch>\r\n");
        return -1;
    }

    /* 解析通道号 */
    if (_parse_value(&argv[0]) != 0) return -1;
    uint8_t ch = s_value & 0x03;

    ch9434_device_t *device = _get_device();
    if (!device || !device->is_initialized) {
        sh_echo(sh_hdl, "Device not initialized\r\n");
        return CH9434_ERR_NOT_INIT;
    }

    uint16_t available = ch9434_uart_available(device, ch);
    sh_echo(sh_hdl, "UART%d: %d bytes available\r\n", ch, available);

    return 0;
}

/* uart flush <ch> */
SH_CMD_FN(cmd_uart_flush)
{
    if (argc < 1) {
        sh_echo(sh_hdl, "Usage: uart flush <ch>\r\n");
        return -1;
    }

    /* 解析通道号 */
    if (_parse_value(&argv[0]) != 0) return -1;
    uint8_t ch = s_value & 0x03;

    ch9434_device_t *device = _get_device();
    if (!device || !device->is_initialized) {
        sh_echo(sh_hdl, "Device not initialized\r\n");
        return CH9434_ERR_NOT_INIT;
    }

    ch9434_uart_flush(device, ch);
    sh_echo(sh_hdl, "UART%d buffer flushed\r\n", ch);

    return 0;
}

/* ============================================================================
 * 命令实现: 测试
 * ============================================================================ */

/* test loopback <ch> */
SH_CMD_FN(cmd_loopback)
{
    if (argc < 1) {
        sh_echo(sh_hdl, "Usage: test loopback <ch>\r\n");
        return -1;
    }

    /* 解析通道号 */
    if (_parse_value(&argv[0]) != 0) return -1;
    uint8_t ch = s_value & 0x03;

    ch9434_device_t *device = _get_device();
    if (!device || !device->is_initialized) {
        sh_echo(sh_hdl, "Device not initialized\r\n");
        return CH9434_ERR_NOT_INIT;
    }

    sh_echo(sh_hdl, "Starting loopback test on UART%d...\r\n", ch);

    int ret = ch9434_loopback_test(device, ch);
    if (ret == CH9434_OK) {
        sh_echo(sh_hdl, "Loopback test PASSED\r\n");
    } else {
        sh_echo(sh_hdl, "Loopback test FAILED: %d\r\n", ret);
    }

    return ret;
}

/* test self <ch> */
SH_CMD_FN(cmd_test)
{
    if (argc < 1) {
        sh_echo(sh_hdl, "Usage: test self <ch>\r\n");
        return -1;
    }

    /* 解析通道号 */
    if (_parse_value(&argv[0]) != 0) return -1;
    uint8_t ch = s_value & 0x03;

    ch9434_device_t *device = _get_device();
    if (!device || !device->is_initialized) {
        sh_echo(sh_hdl, "Device not initialized\r\n");
        return CH9434_ERR_NOT_INIT;
    }

    sh_echo(sh_hdl, "Starting self-test on UART%d...\r\n", ch);

    int ret = ch9434_self_test(device, ch);
    if (ret == CH9434_OK) {
        sh_echo(sh_hdl, "Self-test PASSED\r\n");
    } else {
        sh_echo(sh_hdl, "Self-test FAILED: %d\r\n", ret);
    }

    return ret;
}

/* ============================================================================
 * 注册/注销函数
 * ============================================================================ */

void ch9434_shell_register(void)
{
    sh_register_cmd(&_register_cmd_ch9434);
    SYS_LOG_INF("CH9434 shell commands registered");
}

void ch9434_shell_unregister(void)
{
    sh_unregister_cmd(&_register_cmd_ch9434);
}