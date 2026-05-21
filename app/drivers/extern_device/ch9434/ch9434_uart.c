/**
 * @file ch9434_uart.c
 * @brief CH9434M UART 通道操作实现
 * @version 1.0
 * @date 2026-05-14
 *
 * 实现 UART 配置、FIFO 操作、数据收发、状态读取
 * 参考 CH9434.C 中的 CH9434UARTx* 函数实现
 */

#include "ch9434_priv.h"
#include "ch9434.h"
#include "sys_log.h"
#include "os/os.h"

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
#undef SYS_LOG_DOMAIN
#define SYS_LOG_DOMAIN "CH9434_UART"

/* ============================================================================
 * 内部函数声明
 * ============================================================================ */

static int _check_device_valid(ch9434_device_t *device);
static uint8_t _calc_baud_div(uint32_t baudrate);

/* ============================================================================
 * 波特率除数计算
 * ============================================================================ */

/**
 * @brief 计算波特率除数
 * @param baudrate 目标波特率
 * @return 除数值
 * @note 公式: DIV = 10 * sys_clk / 8 / baudrate
 *       对于 32MHz 晶振 + PLL 配置: DIV ≈ 921600 / baudrate
 */
static uint8_t _calc_baud_div(uint32_t baudrate)
{
    uint32_t div = CH9434_SYS_FREQUENCY * 10 / 8 / baudrate;
    div = (div + 5) / 10;  /* 四舍五入 */
    return (uint8_t)(div & 0xFF);
}

/**
 * @brief 计算波特率除数 (16 位)
 * @param baudrate 目标波特率
 * @return 除数值 (16 位)
 */
uint16_t ch9434_calc_baud_div(uint32_t baudrate)
{
    uint32_t div = CH9434_SYS_FREQUENCY * 10 / 8 / baudrate;
    div = (div + 5) / 10;  /* 四舍五入 */
    return (uint16_t)div;
}

/* ============================================================================
 * 设备检查
 * ============================================================================ */

/**
 * @brief 检查设备是否有效
 */
static int _check_device_valid(ch9434_device_t *device)
{
    if (!device) {
        return CH9434_ERR_INVALID_ARG;
    }
    if (!device->is_initialized) {
        return CH9434_ERR_NOT_INIT;
    }
    return CH9434_OK;
}

/* ============================================================================
 * UART 参数设置 (来自 CH9434.C:CH9434UARTxParaSet)
 * ============================================================================ */

/**
 * @brief 设置 UART 参数
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @param bps 波特率
 * @param data_bits 数据位 (5-8)
 * @param stop_bits 停止位 (1 或 2)
 * @param veri_bits 校验位 (0=无, 1=奇, 2=偶)
 * @note 该函数同时配置波特率、数据位、停止位和校验位
 */
void ch9434_uart_para_set(ch9434_device_t *device, uint8_t uart_idx,
                          uint32_t bps, uint8_t data_bits,
                          uint8_t stop_bits, uint8_t veri_bits)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        SYS_LOG_WRN("Invalid UART channel: %d", uart_idx);
        return;
    }

    /* 计算波特率除数 */
    uint32_t div = ch9434_calc_baud_div(bps);
    uint8_t div_ll = (uint8_t)(div & 0xFF);
    uint8_t div_lh = (uint8_t)((div >> 8) & 0xFF);

    /* 读取当前 LCR 值并设置 DLAB 位 */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_READ | CH9434_UARTx_LCR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    uint8_t lcr_val = ch9434_spi_transfer_byte(0xFF);
    ch9434_spi_cs_high();

    /* 设置 DLAB 位以访问 DLL/DLM 寄存器 */
    lcr_val |= CH9434_UARTx_BIT_DLAB;

    /* 配置 LCR: 数据位、停止位、校验位 */
    lcr_val &= ~0x03;
    switch (data_bits) {
        case 5:  break;  /* 0b00 */
        case 6:  lcr_val |= 0x01; break;  /* 0b01 */
        case 7:  lcr_val |= 0x02; break;  /* 0b10 */
        default: lcr_val |= 0x03; break;  /* 8 位 (默认) */
    }

    /* 停止位 */
    lcr_val &= ~(1 << 2);
    if (stop_bits == 2) {
        lcr_val |= (1 << 2);
    }

    /* 校验位 */
    lcr_val &= ~(1 << 3);
    lcr_val &= ~(3 << 4);
    switch (veri_bits) {
        case 0:  /* 无校验 */ break;
        case 1:  lcr_val |= (1 << 3); break;              /* 奇校验 */
        case 2:  lcr_val |= (1 << 3) | (1 << 4); break;  /* 偶校验 */
        case 3:  lcr_val |= (1 << 3) | (2 << 4); break;  /* MARK */
        case 4:  lcr_val |= (1 << 3) | (3 << 4); break;  /* SPACE */
        default: break;
    }

    /* 写入 LCR (包含 DLAB 位) */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_UARTx_LCR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_spi_transfer_byte(lcr_val);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();

    /* 写入 DLL (除数低字节) */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_UARTx_DLL_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_spi_transfer_byte(div_ll);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();

    /* 写入 DLM (除数高字节) */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_UARTx_DLM_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_spi_transfer_byte(div_lh);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();

    /* 清除 DLAB 位 */
    lcr_val &= ~CH9434_UARTx_BIT_DLAB;

    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_UARTx_LCR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_spi_transfer_byte(lcr_val);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();

    SYS_LOG_INF("UART%d: baud=%lu, data=%d, stop=%d, parity=%d",
                uart_idx, (unsigned long)bps, data_bits, stop_bits, veri_bits);
}

/**
 * @brief 配置 UART 通道 (高级接口)
 * @param device 设备实例
 * @param ch UART 通道号 (0-3)
 * @param config UART 配置
 * @return 成功返回 CH9434_OK
 */
int ch9434_uart_config(ch9434_device_t *device, uint8_t ch, const ch9434_uart_config_t *config)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return CH9434_ERR_INVALID_ARG;
    }

    if (ch >= CH9434_UART_CHANNELS || !config) {
        return CH9434_ERR_INVALID_ARG;
    }

    /* 设置 UART 参数 */
    ch9434_uart_para_set(device, ch, config->baudrate,
                         config->data_bits, config->stop_bits,
                         config->parity);

    /* 设置 FIFO (默认使能 FIFO，触发等级 14 字节) */
    ch9434_uart_fifo_set(device, ch, CH9434_ENABLE, CH9434_UART_FIFO_LEVEL_14);

    /* 设置 RTS/DTR 引脚为高电平 */
    ch9434_uart_rts_dtr_pin(device, ch, CH9434_ENABLE, CH9434_ENABLE);

    /* 设置中断 (默认关闭所有中断) */
    ch9434_uart_irq_set(device, ch, CH9434_DISABLE, CH9434_DISABLE,
                        CH9434_DISABLE, CH9434_DISABLE);

    return CH9434_OK;
}

/* ============================================================================
 * FIFO 设置 (来自 CH9434.C:CH9434UARTxFIFOSet)
 * ============================================================================ */

/**
 * @brief 设置 UART FIFO
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @param fifo_en FIFO 使能 (1=使能, 0=禁用)
 * @param fifo_level FIFO 触发等级 (0=1字节, 1=4字节, 2=8字节, 3=14字节)
 */
void ch9434_uart_fifo_set(ch9434_device_t *device, uint8_t uart_idx,
                          uint8_t fifo_en, uint8_t fifo_level)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return;
    }

    uint8_t fcr = 0;
    if (fifo_en) {
        fcr |= 0x01;  /* FIFO 使能 */
        fcr |= (fifo_level & 0x03) << 6;  /* 触发等级 */
    }

    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_UARTx_FCR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_spi_transfer_byte(fcr);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();
}

/* ============================================================================
 * 中断设置 (来自 CH9434.C:CH9434UARTxIrqSet / CH9434UARTxIrqOpen)
 * ============================================================================ */

/**
 * @brief 设置 UART 中断
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @param modem MODEM 信号中断 (1=使能, 0=禁用)
 * @param line 线路状态中断 (1=使能, 0=禁用)
 * @param tx 发送中断 (1=使能, 0=禁用)
 * @param rx 接收中断 (1=使能, 0=禁用)
 */
void ch9434_uart_irq_set(ch9434_device_t *device, uint8_t uart_idx,
                         uint8_t modem, uint8_t line,
                         uint8_t tx, uint8_t rx)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return;
    }

    uint8_t ier = 0;
    if (modem) ier |= (1 << 3);
    if (line)   ier |= (1 << 2);
    if (tx)      ier |= (1 << 1);
    if (rx)      ier |= (1 << 0);

    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_UARTx_IER_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_spi_transfer_byte(ier);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();
}

/**
 * @brief 开启 UART 中断请求
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @note 设置 MCR 的 OUT2 位使能中断
 */
void ch9434_uart_irq_open(ch9434_device_t *device, uint8_t uart_idx)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return;
    }

    /* 读取 MCR */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_READ | CH9434_UARTx_MCR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    uint8_t mcr = ch9434_spi_transfer_byte(0xFF);
    ch9434_spi_cs_high();

    /* 设置 OUT2 位使能中断 */
    mcr |= (1 << 3);

    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_UARTx_MCR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_spi_transfer_byte(mcr);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();
}

/* ============================================================================
 * RTS/DTR 控制 (来自 CH9434.C:CH9434UARTxRtsDtrPin)
 * ============================================================================ */

/**
 * @brief 设置 UART RTS/DTR 引脚
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @param rts_val RTS 引脚电平 (1=高, 0=低)
 * @param dtr_val DTR 引脚电平 (1=高, 0=低)
 */
void ch9434_uart_rts_dtr_pin(ch9434_device_t *device, uint8_t uart_idx,
                             uint8_t rts_val, uint8_t dtr_val)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return;
    }

    /* 读取 MCR */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_READ | CH9434_UARTx_MCR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    uint8_t mcr = ch9434_spi_transfer_byte(0xFF);
    ch9434_spi_cs_high();

    /* 设置 RTS 和 DTR */
    if (rts_val) mcr |= (1 << 1);
    else         mcr &= ~(1 << 1);
    if (dtr_val) mcr |= (1 << 0);
    else         mcr &= ~(1 << 0);

    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_UARTx_MCR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_spi_transfer_byte(mcr);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();
}

/* ============================================================================
 * 状态寄存器读取 (来自 CH9434.C)
 * ============================================================================ */

/**
 * @brief 读取 IIR 寄存器 (中断识别)
 */
uint8_t ch9434_uart_read_iir(ch9434_device_t *device, uint8_t uart_idx)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return 0xFF;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return 0xFF;
    }

    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_READ | CH9434_UARTx_IIR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    uint8_t iir = ch9434_spi_transfer_byte(0xFF);
    ch9434_us_delay();
    ch9434_spi_cs_high();

    return iir;
}

/**
 * @brief 读取 LSR 寄存器 (线路状态)
 */
uint8_t ch9434_uart_read_lsr(ch9434_device_t *device, uint8_t uart_idx)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return 0xFF;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return 0xFF;
    }

    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_READ | CH9434_UARTx_LSR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    uint8_t lsr = ch9434_spi_transfer_byte(0xFF);
    ch9434_us_delay();
    ch9434_spi_cs_high();

    return lsr;
}

/**
 * @brief 读取 MSR 寄存器 (Modem 状态)
 */
uint8_t ch9434_uart_read_msr(ch9434_device_t *device, uint8_t uart_idx)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return 0xFF;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return 0xFF;
    }

    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_READ | CH9434_UARTx_MSR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    uint8_t msr = ch9434_spi_transfer_byte(0xFF);
    ch9434_spi_cs_high();

    return msr;
}

/**
 * @brief 读取 LCR 寄存器 (线路控制)
 */
uint8_t ch9434_uart_read_lcr(ch9434_device_t *device, uint8_t uart_idx)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return 0xFF;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return 0xFF;
    }

    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_READ | CH9434_UARTx_LCR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    uint8_t lcr = ch9434_spi_transfer_byte(0xFF);
    ch9434_spi_cs_high();

    return lcr;
}

/**
 * @brief 读取 SCR 寄存器 (用户自定义)
 */
uint8_t ch9434_uart_read_scr(ch9434_device_t *device, uint8_t uart_idx)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return 0xFF;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return 0xFF;
    }

    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_READ | CH9434_UARTx_SCR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    uint8_t scr = ch9434_spi_transfer_byte(0xFF);
    ch9434_spi_cs_high();

    return scr;
}

/**
 * @brief 写入 SCR 寄存器 (用户自定义)
 */
void ch9434_uart_write_scr(ch9434_device_t *device, uint8_t uart_idx, uint8_t scr_val)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return;
    }

    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_UARTx_SCR_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_spi_transfer_byte(scr_val);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();
}

/**
 * @brief 获取线路状态
 */
uint8_t ch9434_uart_get_lsr(ch9434_device_t *device, uint8_t ch)
{
    return ch9434_uart_read_lsr(device, ch);
}

/**
 * @brief 检查发送 FIFO 是否为空
 */
bool ch9434_uart_tx_empty(ch9434_device_t *device, uint8_t ch)
{
    uint8_t lsr = ch9434_uart_read_lsr(device, ch);
    /* BIT1: THRE (发送保持寄存器空) */
    return (lsr & 0x20) != 0;
}

/* ============================================================================
 * FIFO 数据收发 (来自 CH9434.C:CH9434UARTxGetRxFIFOLen/Data / GetTxFIFOLen/Data)
 * ============================================================================ */

/**
 * @brief 获取接收 FIFO 数据长度
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @return 接收 FIFO 中的字节数
 */
uint16_t ch9434_uart_get_rx_fifo_len(ch9434_device_t *device, uint8_t uart_idx)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return 0;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return 0;
    }

    /* 选择通道 (接收模式) */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_FIFO_CTRL_ADD);
    ch9434_us_delay();
    ch9434_spi_transfer_byte(uart_idx & CH9434_FIFO_UART_IDX_MASK);  /* 接收模式 */
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();

    /* 读取计数低字节 */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_READ | CH9434_FIFO_CTRL_L_ADD);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    uint8_t cnt_l = ch9434_spi_transfer_byte(0xFF);
    ch9434_spi_cs_high();

    /* 读取计数高字节 */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_READ | CH9434_FIFO_CTRL_H_ADD);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    uint8_t cnt_h = ch9434_spi_transfer_byte(0xFF);
    ch9434_spi_cs_high();

    return (uint16_t)((cnt_h << 8) | cnt_l);
}

/**
 * @brief 读取接收 FIFO 数据
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @param buf 数据存储缓冲区
 * @param read_len 读取长度
 * @return 0=成功
 */
int ch9434_uart_get_rx_fifo_data(ch9434_device_t *device, uint8_t uart_idx,
                                  uint8_t *buf, uint16_t read_len)
{
    if (_check_device_valid(device) != CH9434_OK || !buf) {
        return CH9434_ERR_INVALID_ARG;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return CH9434_ERR_INVALID_ARG;
    }

    uint8_t reg_addr = CH9434_REG_OP_READ | CH9434_UARTx_RBR_ADD(uart_idx);
    uint16_t bytes_read = 0;

    /* 逐字节读取 RBR 寄存器 */
    for (uint16_t i = 0; i < read_len; i++) {
        ch9434_spi_cs_low();
        ch9434_us_delay();
        ch9434_spi_transfer_byte(reg_addr);
        ch9434_us_delay();
        ch9434_us_delay();
        ch9434_us_delay();
        ch9434_us_delay();
        buf[i] = ch9434_spi_transfer_byte(0xFF);
        ch9434_us_delay();
        ch9434_spi_cs_high();
        bytes_read++;
    }

    /* 更新接收统计 */
    ch9434_inc_rx_count(device, bytes_read);

    return CH9434_OK;
}

/**
 * @brief 获取发送 FIFO 剩余空间
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @return 发送 FIFO 剩余空间
 */
uint16_t ch9434_uart_get_tx_fifo_len(ch9434_device_t *device, uint8_t uart_idx)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return 0;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return 0;
    }

    /* 选择通道 (发送模式) */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_FIFO_CTRL_ADD);
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_FIFO_CTRL_TR | (uart_idx & CH9434_FIFO_UART_IDX_MASK));
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();

    /* 读取计数低字节 */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_READ | CH9434_FIFO_CTRL_L_ADD);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    uint8_t cnt_l = ch9434_spi_transfer_byte(0xFF);
    ch9434_spi_cs_high();

    /* 读取计数高字节 */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_READ | CH9434_FIFO_CTRL_H_ADD);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    uint8_t cnt_h = ch9434_spi_transfer_byte(0xFF);
    ch9434_spi_cs_high();

    return (uint16_t)((cnt_h << 8) | cnt_l);
}

/**
 * @brief 写入发送 FIFO 数据
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @param data 发送数据缓冲区
 * @param send_len 发送长度
 * @return 0=成功
 */
int ch9434_uart_set_tx_fifo_data(ch9434_device_t *device, uint8_t uart_idx,
                                  const uint8_t *data, uint16_t send_len)
{
    if (_check_device_valid(device) != CH9434_OK || !data) {
        return CH9434_ERR_INVALID_ARG;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return CH9434_ERR_INVALID_ARG;
    }

    uint8_t reg_addr = CH9434_REG_OP_WRITE | CH9434_UARTx_THR_ADD(uart_idx);
    uint16_t bytes_sent = 0;

    /* 逐字节写入 THR 寄存器 */
    for (uint16_t i = 0; i < send_len; i++) {
        ch9434_spi_cs_low();
        ch9434_us_delay();
        ch9434_spi_transfer_byte(reg_addr);
        ch9434_us_delay();
        ch9434_spi_transfer_byte(data[i]);
        ch9434_us_delay();
        ch9434_us_delay();
        ch9434_us_delay();
        ch9434_spi_cs_high();
        bytes_sent++;
    }

    /* 更新发送统计 */
    ch9434_inc_tx_count(device, bytes_sent);

    return CH9434_OK;
}

/* ============================================================================
 * 高级数据收发接口
 * ============================================================================ */

/**
 * @brief 使能 UART 通道
 * @param device 设备实例
 * @param ch UART 通道号 (0-3)
 * @param enable true=使能, false=禁用
 */
void ch9434_uart_enable(ch9434_device_t *device, uint8_t ch, bool enable)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return;
    }

    if (ch >= CH9434_UART_CHANNELS) {
        return;
    }

    /* 使能/禁用 UART 即设置 FIFO */
    ch9434_uart_fifo_set(device, ch, enable ? CH9434_ENABLE : CH9434_DISABLE,
                         CH9434_UART_FIFO_LEVEL_14);
}

/**
 * @brief 发送数据
 * @param device 设备实例
 * @param ch UART 通道号 (0-3)
 * @param data 数据指针
 * @param len 数据长度
 * @return 实际发送的字节数
 */
int ch9434_uart_write(ch9434_device_t *device, uint8_t ch,
                      const uint8_t *data, uint16_t len)
{
    if (_check_device_valid(device) != CH9434_OK || !data) {
        return CH9434_ERR_INVALID_ARG;
    }

    if (ch >= CH9434_UART_CHANNELS) {
        return CH9434_ERR_INVALID_ARG;
    }

    /* 等待发送保持寄存器空 (加大超时，避免多设备竞争时排队) */
    int timeout = 5000;
    while (!ch9434_uart_tx_empty(device, ch) && timeout > 0) {
        os_thread_sleep(1);
        timeout--;
    }

    if (timeout <= 0) {
        SYS_LOG_WRN("UART%d: TX not ready", ch);
        return CH9434_ERR_TIMEOUT;
    }

    /* 写入数据 */
    int ret = ch9434_uart_set_tx_fifo_data(device, ch, data, len);
    if (ret != CH9434_OK) {
        return ret;
    }

    return len;
}

/**
 * @brief 接收数据
 * @param device 设备实例
 * @param ch UART 通道号 (0-3)
 * @param buf 数据缓冲区
 * @param buf_size 缓冲区大小
 * @param timeout_ms 超时时间 (ms)
 * @return 实际接收的字节数
 */
int ch9434_uart_read(ch9434_device_t *device, uint8_t ch,
                     uint8_t *buf, uint16_t buf_size, uint16_t timeout_ms)
{
    if (_check_device_valid(device) != CH9434_OK || !buf) {
        return CH9434_ERR_INVALID_ARG;
    }

    if (ch >= CH9434_UART_CHANNELS) {
        return CH9434_ERR_INVALID_ARG;
    }

    uint16_t total_read = 0;
    os_time_t start_time = os_get_sys_time();

    while (total_read < buf_size) {
        /* 检查超时 */
        os_time_t elapsed = os_get_sys_time() - start_time;
        if (elapsed >= timeout_ms) {
            break;
        }

        /* 检查接收 FIFO 是否有数据 */
        uint16_t rx_len = ch9434_uart_get_rx_fifo_len(device, ch);
        if (rx_len == 0) {
            if (timeout_ms > elapsed) {
                os_thread_sleep(5);
            }
            continue;
        }

        /* 计算本次读取长度 */
        uint16_t to_read = rx_len;
        if (to_read > (buf_size - total_read)) {
            to_read = buf_size - total_read;
        }

        /* 读取数据 */
        int ret = ch9434_uart_get_rx_fifo_data(device, ch, buf + total_read, to_read);
        if (ret != CH9434_OK) {
            break;
        }

        total_read += to_read;

        /* 如果没有更多数据了，退出循环 */
        uint16_t remaining = ch9434_uart_get_rx_fifo_len(device, ch);
        if (remaining == 0 && total_read > 0) {
            break;
        }
    }

    return total_read;
}

/**
 * @brief 获取接收缓冲区中的数据量
 * @param device 设备实例
 * @param ch UART 通道号 (0-3)
 * @return 可读字节数
 */
uint16_t ch9434_uart_available(ch9434_device_t *device, uint8_t ch)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return 0;
    }

    if (ch >= CH9434_UART_CHANNELS) {
        return 0;
    }

    return ch9434_uart_get_rx_fifo_len(device, ch);
}

/**
 * @brief 清空接收缓冲区
 * @param device 设备实例
 * @param ch UART 通道号 (0-3)
 */
void ch9434_uart_flush(ch9434_device_t *device, uint8_t ch)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return;
    }

    if (ch >= CH9434_UART_CHANNELS) {
        return;
    }

    /* 读取并丢弃所有数据 */
    uint16_t rx_len;
    uint8_t buf[64];

    while ((rx_len = ch9434_uart_get_rx_fifo_len(device, ch)) > 0) {
        uint16_t to_read = rx_len > sizeof(buf) ? sizeof(buf) : rx_len;
        ch9434_uart_get_rx_fifo_data(device, ch, buf, to_read);
    }
}

/* ============================================================================
 * 串口软复位 (来自 CH9434.C:CH9434UARTxSoftReset)
 * ============================================================================ */

/**
 * @brief 串口软复位
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @note 通过设置 IER 的 bit7 触发软件复位
 */
void ch9434_uart_soft_reset(ch9434_device_t *device, uint8_t uart_idx)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return;
    }

    /* 读取 IER */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_READ | CH9434_UARTx_IER_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    uint8_t ier = ch9434_spi_transfer_byte(0xFF);
    ch9434_spi_cs_high();

    /* 设置 bit7 触发复位 */
    ier |= (1 << 7);

    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_UARTx_IER_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_spi_transfer_byte(ier);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();

    SYS_LOG_INF("UART%d soft reset", uart_idx);
}

/* ============================================================================
 * 串口低功耗模式 (来自 CH9434.C:CH9434UARTxLowerPowerModeSet)
 * ============================================================================ */

/**
 * @brief 设置串口低功耗模式
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @param lowpower_en 低功耗使能 (1=使能, 0=禁用)
 * @note 通过设置 IER 的 bit6 控制串口低功耗模式
 */
void ch9434_uart_lowpower_mode_set(ch9434_device_t *device, uint8_t uart_idx, uint8_t lowpower_en)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return;
    }

    if (uart_idx >= CH9434_UART_CHANNELS) {
        return;
    }

    /* 读取 IER */
    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_READ | CH9434_UARTx_IER_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_us_delay();
    uint8_t ier = ch9434_spi_transfer_byte(0xFF);
    ch9434_spi_cs_high();

    /* 设置/清除 bit6 */
    ier &= ~(1 << 6);
    if (lowpower_en) {
        ier |= (1 << 6);
    }

    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_UARTx_IER_ADD(uart_idx));
    ch9434_us_delay();
    ch9434_spi_transfer_byte(ier);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();
}

/* ============================================================================
 * 芯片低功耗模式 (来自 CH9434.C:CH9434LowerPowerModeSet / CH9434WakeUp)
 * ============================================================================ */

/* 芯片低功耗模式状态 (单例) */
static uint8_t s_chip_lowpower_mode = CH9434_LOWPOWER_INVALID;

/**
 * @brief 设置芯片低功耗模式
 * @param device 设备实例
 * @param mode 低功耗模式 (0=无效, 1=IDLE, 2=STOP, 3=SLEEP)
 * @note 写入 0x4A 寄存器
 */
void ch9434_lower_power_mode_set(ch9434_device_t *device, uint8_t mode)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return;
    }

    s_chip_lowpower_mode = mode;

    ch9434_spi_cs_low();
    ch9434_us_delay();
    ch9434_spi_transfer_byte(CH9434_REG_OP_WRITE | CH9434_SLEEP_MOD_CFG_ADD);
    ch9434_us_delay();
    ch9434_spi_transfer_byte(mode);
    ch9434_us_delay();
    ch9434_us_delay();
    ch9434_spi_cs_high();

    SYS_LOG_INF("Chip low-power mode set to: %d", mode);
}

/**
 * @brief 唤醒芯片
 * @param device 设备实例
 * @note 根据当前低功耗模式执行相应的唤醒操作
 */
void ch9434_wake_up(ch9434_device_t *device)
{
    if (_check_device_valid(device) != CH9434_OK) {
        return;
    }

    switch (s_chip_lowpower_mode) {
        case CH9434_LOWPOWER_INVALID:
        case CH9434_LOWPOWER_IDLE: {
            /* IDLE 模式：简单的片选脉冲即可唤醒 */
            ch9434_spi_cs_low();
            ch9434_us_delay();
            ch9434_us_delay();
            ch9434_spi_cs_high();
            break;
        }

        case CH9434_LOWPOWER_STOP:
        case CH9434_LOWPOWER_SLEEP: {
            /* STOP/SLEEP 模式：需要较长时间的片选脉冲 */
            ch9434_spi_cs_low();
            for (int i = 0; i < 32; i++) {
                ch9434_us_delay();
            }
            ch9434_spi_cs_high();

            /* 等待芯片唤醒和时钟稳定 */
            os_thread_sleep(50);
            break;
        }

        default:
            break;
    }

    SYS_LOG_INF("Chip wake up from mode: %d", s_chip_lowpower_mode);
}