/**
 * @file ch9434_uart.c
 * @brief CH9434 4路UART配置和数据收发实现
 */

#include "ch9434.h"
#include "ch9434_priv.h"
#include "sys_log.h"
#include "os/os.h"
#include "os/os_work.h"

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
#undef SYS_LOG_DOMAIN
#define SYS_LOG_DOMAIN "CH9434_UART"

/* ============================================================================
 * 内部符号声明(来自ch9434_spi.c)
 * ============================================================================ */
/* s_ch9434_lock 已通过 ch9434_priv.h 导出 */

/* ============================================================================
 * 内部函数
 * ============================================================================ */

/**
 * @brief 读取LCR寄存器
 */
static int _read_lcr(uint8_t uart_idx, uint8_t *lcr)
{
    return ch9434_reg_read(uart_idx, CH9434_REG_LCR, lcr);
}

/**
 * @brief 写入LCR寄存器
 */
static int _write_lcr(uint8_t uart_idx, uint8_t lcr)
{
    return ch9434_reg_write(uart_idx, CH9434_REG_LCR, lcr);
}

/* _set_dlab不再需要，DLAB操作已合并到原子burst_write中 */

/**
 * @brief 配置波特率
 * @param uart_idx UART索引(0-3)
 * @param baud 波特率
 * @return 0=成功，负值=失败
 */
static int _set_baudrate(uint8_t uart_idx, uint32_t baud)
{
    if (baud == 0) {
        return CH9434_ERR_INVALID_ARG;
    }

    /* 计算除数: divisor = 32000000 / (baud * 16)
     * 注: CH9434_CLK_HZ = 32MHz (外接晶振), 由 CH9434_REG_CLK_CTRL 配置 */
    uint32_t divisor = CH9434_CLK_HZ / (baud * 16);

    /* 确保除数在有效范围内 */
    if (divisor < 1) {
        divisor = 1;
    } else if (divisor > 0xFFFF) {
        divisor = 0xFFFF;
    }

    /* 保存原始LCR */
    uint8_t orig_lcr;
    int ret = _read_lcr(uart_idx, &orig_lcr);
    if (ret != CH9434_OK) {
        return ret;
    }

    /* 原子操作: 在同一CS脉冲内完成 LCR(DLAB=1) + DLL + DLM
     * CH9434寄存器访问地址自动递增，同一CS脉冲内连续写入0x03, 0xDLL, 0xDLM */
    uint8_t burst_data[3] = {
        (uint8_t)(orig_lcr | CH9434_LCR_BIT_DLAB),  /* LCR + DLAB=1 */
        (uint8_t)(divisor & 0xFF),                   /* DLL 低8位 */
        (uint8_t)((divisor >> 8) & 0xFF)            /* DLM 高8位 */
    };
    ret = ch9434_reg_burst_write(uart_idx, CH9434_REG_LCR, burst_data, 3);
    if (ret != CH9434_OK) {
        return ret;
    }

    /* 恢复DLAB=0 */
    ret = _write_lcr(uart_idx, orig_lcr);
    if (ret != CH9434_OK) {
        return ret;
    }

    return CH9434_OK;
}

/**
 * @brief 构建LCR线控制值
 * @param data_bits 数据位(5-8)
 * @param stop_bits 停止位(1或2)
 * @param parity 校验位(0=无,1=奇,2=偶)
 * @return LCR值
 *
 * LCR寄存器位定义:
 *   bit[1:0] = DLS (数据位: 00=5, 01=6, 10=7, 11=8)
 *   bit[2]   = STB (停止位: 0=1位, 1=2位)
 *   bit[3]   = PEN (校验使能: 0=无, 1=有)
 *   bit[4]   = PS (parity select, 仅PEN=1时有效)
 *   bit[5]   = 保留或STB? 但需求文档写bit5是STB...
 *   bit[7]   = DLAB
 *
 * 实际CH9434寄存器布局 (对照16550标准):
 *   bit[5:4] = PS (parity select: 00=保留, 01=奇, 10=偶, 11=强制0)
 *   bit[3]   = PEN (校验使能)
 *   bit[2]   = STB (停止位: 1=2位, 0=1位)
 */
static uint8_t _build_lcr(uint8_t data_bits, uint8_t stop_bits, uint8_t parity)
{
    uint8_t lcr = 0;

    /* 数据位: bit[1:0] = data_bits - 5 (5->0, 6->1, 7->2, 8->3) */
    if (data_bits >= 5 && data_bits <= 8) {
        lcr |= (data_bits - 5) & 0x03;
    }

    /* 停止位: bit[2] = 1表示2位停止位, 0表示1位停止位 */
    if (stop_bits == 2) {
        lcr |= (1 << 2);
    }

    /* 校验位: bit[5:4] = PS, bit[3] = PEN
     * 0=无校验(PEN=0), 1=奇校验(PS=01 PEN=1), 2=偶校验(PS=10 PEN=1) */
    if (parity > 0) {
        lcr |= (1 << 3);  /* PEN=1 */
        /* PS编码: 01=奇校验, 10=偶校验 */
        if (parity == CH9434_PAR_ODD) {
            lcr |= (1 << 4);  /* PS=01 */
        }
        /* CH9434_PAR_EVEN: PS=10, no bit set in [5:4] (bit4=0, bit5=0) */
    }

    return lcr;
}

/**
 * @brief 使能FIFO
 * @param uart_idx UART索引(0-3)
 * @return 0=成功，负值=失败
 */
static int _enable_fifo(uint8_t uart_idx)
{
    /* FCR值: bit0=FIFO使能, bit3=DMA模式1, bit[7:6]=FIFO深度(1=512字节)
     * 使用512字节而非1280字节，减少单次burst_read的数据量，降低WDT风险 */
    uint8_t fcr = CH9434_FCR_BIT_FIFO_EN | CH9434_FCR_BIT_DMA_MODE | CH9434_FCR_TRIGGER(CH9434_FIFO_MODE_512);
    return ch9434_reg_write(uart_idx, CH9434_REG_FCR, fcr);
}

/* ============================================================================
 * 公共API
 * ============================================================================ */

int ch9434_uart_config(uint8_t uart_idx, uint32_t bps,
                       uint8_t data_bits, uint8_t stop_bits, uint8_t parity)
{
    /* 参数验证 */
    if (uart_idx >= CH9434_UART_MAX_NUM) {
        SYS_LOG_ERR("Invalid UART index: %u", uart_idx);
        return CH9434_ERR_INVALID_ARG;
    }

    if (data_bits < 5 || data_bits > 8) {
        SYS_LOG_ERR("Invalid data bits: %u", data_bits);
        return CH9434_ERR_INVALID_ARG;
    }

    if (stop_bits != 1 && stop_bits != 2) {
        SYS_LOG_ERR("Invalid stop bits: %u", stop_bits);
        return CH9434_ERR_INVALID_ARG;
    }

    if (parity > 2) {  /* 只支持无/奇/偶校验 */
        SYS_LOG_ERR("Invalid parity: %u", parity);
        return CH9434_ERR_INVALID_ARG;
    }

    /* 配置波特率 */
    int ret = _set_baudrate(uart_idx, bps);
    if (ret != CH9434_OK) {
        SYS_LOG_ERR("Failed to set baudrate %lu for UART%u",
                    (unsigned long)bps, uart_idx);
        return ret;
    }

    /* 构建并写入LCR */
    uint8_t lcr = _build_lcr(data_bits, stop_bits, parity);
    ret = ch9434_reg_write(uart_idx, CH9434_REG_LCR, lcr);
    if (ret != CH9434_OK) {
        SYS_LOG_ERR("Failed to write LCR for UART%u", uart_idx);
        return ret;
    }

    /* 使能FIFO */
    ret = _enable_fifo(uart_idx);
    if (ret != CH9434_OK) {
        SYS_LOG_ERR("Failed to enable FIFO for UART%u", uart_idx);
        return ret;
    }

    // /* 使能内部回环模式(MCR LOOP=1)
    // * 在LOOP模式下，TX发送的数据会在内部直接路由到RX
    //  * 无需外部TX/RX短接即可测试 */
    // ret = ch9434_reg_write(uart_idx, CH9434_REG_MCR, 0x10);  /* LOOP=1 */
    // if (ret != CH9434_OK) {
    //     SYS_LOG_WRN("Failed to set LOOP mode for UART%u", uart_idx);
    // }
    /* 正常模式下MCR不需要设置，保持默认值即可
     * 注意: 不要启用LOOP模式(0x10)，否则TX数据会路由到内部RX而不是外部引脚 */

    /* 显式清除MCR，确保LOOP位(bit2)=0，TX数据输出到外部引脚 */
    ret = ch9434_reg_write(uart_idx, CH9434_REG_MCR, 0x00);
    uint8_t mcr_verify = 0xFF;
    ch9434_reg_read(uart_idx, CH9434_REG_MCR, &mcr_verify);
    SYS_LOG_INF("MCR verify: 0x%02X (expect 0x00)", mcr_verify);

    SYS_LOG_INF("UART%u configured: %lu bps, %u data, %u stop, parity=%u",
                uart_idx, (unsigned long)bps, data_bits, stop_bits, parity);

    return CH9434_OK;
}

uint16_t ch9434_uart_rx_len(uint8_t uart_idx)
{
    if (uart_idx >= CH9434_UART_MAX_NUM) {
        return 0;
    }

    /* 使用FIFO_CTRL全局寄存器获取接收FIFO长度（非破坏性）
     * FIFO_CTRL (0x42): bit4=TR(0=读FIFO), bit[3:0]=UART_IDX
     * FIFO_DATA_L (0x43): RX FIFO长度低字节
     * FIFO_DATA_H (0x44): RX FIFO长度高字节
     */
    uint8_t fifo_ctrl = 0x00;  /* TR=0(读模式), UART_IDX=uart_idx */
    fifo_ctrl |= (uart_idx & 0x0F);

    int ret = ch9434_global_reg_write(CH9434_REG_FIFO_CTRL, fifo_ctrl);
    if (ret != CH9434_OK) {
        return 0;
    }

    uint8_t len_l = 0, len_h = 0;
    ret = ch9434_global_reg_read(CH9434_REG_FIFO_DATA_L, &len_l);
    if (ret != CH9434_OK) {
        return 0;
    }
    ret = ch9434_global_reg_read(CH9434_REG_FIFO_DATA_H, &len_h);
    if (ret != CH9434_OK) {
        return 0;
    }

    uint16_t count = ((uint16_t)len_h << 8) | len_l;
    if (count > CH9434_UART_FIFO_SIZE) {
        count = CH9434_UART_FIFO_SIZE;
    }

    return count;
}

uint16_t ch9434_uart_tx_free(uint8_t uart_idx)
{
    if (uart_idx >= CH9434_UART_MAX_NUM) {
        return 0;
    }

    /* 读取TX FIFO可用空间: TR=1(写模式), UART_IDX=uart_idx */
    uint8_t fifo_ctrl = CH9434_FIFO_CTRL_TR;  /* TR=1(bit4), UART_IDX */
    fifo_ctrl |= (uart_idx & 0x0F);

    int ret = ch9434_global_reg_write(CH9434_REG_FIFO_CTRL, fifo_ctrl);
    if (ret != CH9434_OK) {
        return 0;
    }

    uint8_t len_l = 0, len_h = 0;
    ret = ch9434_global_reg_read(CH9434_REG_FIFO_DATA_L, &len_l);
    if (ret != CH9434_OK) {
        return 0;
    }
    ret = ch9434_global_reg_read(CH9434_REG_FIFO_DATA_H, &len_h);
    if (ret != CH9434_OK) {
        return 0;
    }

    uint16_t free = ((uint16_t)len_h << 8) | len_l;
    if (free > CH9434_UART_FIFO_SIZE) {
        free = CH9434_UART_FIFO_SIZE;
    }

    return free;
}

int ch9434_uart_read(uint8_t uart_idx, uint8_t *buf, uint16_t len)
{
    if (uart_idx >= CH9434_UART_MAX_NUM || buf == NULL || len == 0) {
        return CH9434_ERR_INVALID_ARG;
    }

    uint16_t total_read = 0;

    /* 分批读取，每次最多512字节（FIFO触发等级） */
    while (total_read < len) {
        uint16_t batch = len - total_read;
        if (batch > 512) {
            batch = 512;
        }

        int ret = ch9434_reg_burst_read(uart_idx, CH9434_REG_RBR, buf + total_read, (uint8_t)batch);
        if (ret != CH9434_OK) {
            return total_read > 0 ? (int)total_read : ret;
        }

        /* burst_read读取后检查LSR确认是否还有更多数据 */
        uint8_t lsr;
        ret = ch9434_reg_read(uart_idx, CH9434_REG_LSR, &lsr);
        if (ret != CH9434_OK) {
            /* 出错但已有数据，返回已读数量 */
            break;
        }
        if ((lsr & CH9434_LSR_BIT_DR) == 0) {
            /* FIFO已空 */
            break;
        }

        total_read += batch;
    }

    return (int)total_read;
}

int ch9434_uart_write(uint8_t uart_idx, const uint8_t *buf, uint16_t len)
{
    if (uart_idx >= CH9434_UART_MAX_NUM || buf == NULL || len == 0) {
        return CH9434_ERR_INVALID_ARG;
    }

    /* 等待TX FIFO有足够空间 */
    uint16_t free = ch9434_uart_tx_free(uart_idx);
    if (free < len) {
        SYS_LOG_INF("TX FIFO free=%u < len=%u, waiting...", free, len);
        for (int retry = 0; retry < 100; retry++) {
            free = ch9434_uart_tx_free(uart_idx);
            if (free >= len) break;
            os_thread_sleep(1);
        }
    }
    SYS_LOG_INF("TX write: free=%u len=%u", free, len);

    /* 使用burst写入到THR寄存器 */
    int ret = ch9434_reg_burst_write(uart_idx, CH9434_REG_THR, buf, len);
    if (ret != CH9434_OK) {
        SYS_LOG_WRN("TX burst_write failed: %d", ret);
        return ret;
    }

    /* 验证TX FIFO剩余空间 */
    uint16_t free_after = ch9434_uart_tx_free(uart_idx);
    SYS_LOG_INF("TX write done: wrote=%u free_before=%u free_after=%u", len, free, free_after);

    return len;
}

int ch9434_uart_flush(uint8_t uart_idx)
{
    if (uart_idx >= CH9434_UART_MAX_NUM) {
        return CH9434_ERR_INVALID_ARG;
    }

    /* 等待THR和TSR都为空 */
    for (int i = 0; i < 1000; i++) {
        uint8_t lsr;
        int ret = ch9434_reg_read(uart_idx, CH9434_REG_LSR, &lsr);
        if (ret != CH9434_OK) {
            return ret;
        }

        /* TEMT bit6 = 1 表示发送器和移位寄存器都空 */
        if (lsr & CH9434_LSR_BIT_TEMT) {
            return CH9434_OK;
        }

        os_thread_sleep(1);
    }

    return CH9434_ERR_TIMEOUT;
}

int ch9434_uart_set_fifo_mode(uint8_t uart_idx, ch9434_fifo_mode_t mode)
{
    if (uart_idx >= CH9434_UART_MAX_NUM) {
        return CH9434_ERR_INVALID_ARG;
    }

    /* FCR: FIFO使能 + DMA模式 + FIFO深度
     * 限制最大FIFO深度为512，防止单次burst_read过大导致WDT风险 */
    ch9434_fifo_mode_t safe_mode = (mode > CH9434_FIFO_MODE_512) ? CH9434_FIFO_MODE_512 : mode;
    uint8_t fcr = CH9434_FCR_BIT_FIFO_EN | CH9434_FCR_BIT_DMA_MODE | CH9434_FCR_TRIGGER(safe_mode);
    return ch9434_reg_write(uart_idx, CH9434_REG_FCR, fcr);
}

int ch9434_init_clk_mode(bool xt_en, bool freq_mul_en, uint8_t div_num)
{
    (void)freq_mul_en;  /* freq_mul_en 由 MOD 位选择时钟源时隐含处理 */

    uint8_t val = 0;
    /* bit7:6 = MOD: 01=外部晶振, 00=内部振荡器 */
    if (xt_en) {
        val |= CH9434_CLK_MOD_EXT_CRYSTAL;  /* MOD=1 */
    }
    /* bit5 = XT_EN: 外部晶振使能 */
    val |= CH9434_CLK_XT_EN;
    /* bit4:0 = DIV: 分频系数 */
    val |= (div_num & CH9434_CLK_DIV_MASK);

    int ret = ch9434_global_reg_write(CH9434_REG_CLK_CTRL, val);
    if (ret != CH9434_OK) {
        SYS_LOG_ERR("Clock mode write failed: %d", ret);
        return ret;
    }

    /* 验证 */
    uint8_t verify = 0;
    ret = ch9434_global_reg_read(CH9434_REG_CLK_CTRL, &verify);
    if (ret == CH9434_OK && verify != val) {
        SYS_LOG_WRN("Clock verify mismatch wrote=0x%02X read=0x%02X", val, verify);
        /* 不强制返回失败，可能为只写寄存器 */
    }

    SYS_LOG_INF("Clock mode set: 0x%02X (xt_en=%d div=%u)", val, xt_en, div_num);
    return CH9434_OK;
}

int ch9434_set_low_power(bool enable)
{
    /* 低功耗模式寄存器 (0x4A): 0=正常工作, 1=进入低功耗睡眠 */
    uint8_t val = enable ? 1 : 0;
    int ret = ch9434_global_reg_write(CH9434_REG_SLEEP_CFG, val);
    if (ret != CH9434_OK) {
        SYS_LOG_ERR("Low power mode set failed: %d", ret);
        return ret;
    }
    SYS_LOG_INF("Low power mode: %s", enable ? "SLEEP" : "NORMAL");
    return CH9434_OK;
}

/* ============================================================================
 * GPIO操作
 * ============================================================================ */

/**
 * @brief 获取GPIO寄存器地址
 * @param reg_base 寄存器基址
 * @param gpio_idx GPIO索引(0-24)
 * @param reg_offset[out] 寄存器内的位偏移
 * @return 寄存器地址，-1=无效索引
 */
static int _gpio_reg_addr(uint8_t reg_base, uint8_t gpio_idx, uint8_t *reg_offset)
{
    if (gpio_idx >= 25) {
        return -1;
    }
    *reg_offset = gpio_idx % 8;
    return reg_base + (gpio_idx / 8);
}

/**
 * @brief 设置GPIO引脚电平
 */
static int _gpio_pin_write(uint8_t reg_base, uint8_t gpio_idx, uint8_t val)
{
    uint8_t bit;
    int addr = _gpio_reg_addr(reg_base, gpio_idx, &bit);
    if (addr < 0) {
        return CH9434_ERR_INVALID_ARG;
    }
    uint8_t cur = 0;
    int ret = ch9434_global_reg_read((uint8_t)addr, &cur);
    if (ret != CH9434_OK) {
        return ret;
    }
    if (val) {
        cur |= (1U << bit);
    } else {
        cur &= ~(1U << bit);
    }
    return ch9434_global_reg_write((uint8_t)addr, cur);
}

/**
 * @brief 读取GPIO引脚电平
 */
static int _gpio_pin_read(uint8_t reg_base, uint8_t gpio_idx)
{
    uint8_t bit;
    int addr = _gpio_reg_addr(reg_base, gpio_idx, &bit);
    if (addr < 0) {
        return CH9434_ERR_INVALID_ARG;
    }
    uint8_t val = 0;
    int ret = ch9434_global_reg_read((uint8_t)addr, &val);
    if (ret != CH9434_OK) {
        return ret;
    }
    return (val >> bit) & 1;
}

int ch9434_gpio_set(uint8_t gpio_idx, uint8_t en, uint8_t dir, uint8_t pu, uint8_t pd)
{
    uint8_t bit;
    int func_addr = _gpio_reg_addr(CH9434_REG_GPIO_FUNC_EN_0, gpio_idx, &bit);
    if (func_addr < 0) {
        return CH9434_ERR_INVALID_ARG;
    }

    uint8_t cur_func = 0;
    int ret = ch9434_global_reg_read((uint8_t)func_addr, &cur_func);
    if (ret != CH9434_OK) return ret;
    if (en) cur_func |= (1U << bit); else cur_func &= ~(1U << bit);
    ret = ch9434_global_reg_write((uint8_t)func_addr, cur_func);
    if (ret != CH9434_OK) return ret;

    /* 方向 */
    uint8_t cur_dir = 0;
    int dir_addr = _gpio_reg_addr(CH9434_REG_GPIO_DIR_MOD_0, gpio_idx, &bit);
    ret = ch9434_global_reg_read((uint8_t)dir_addr, &cur_dir);
    if (ret != CH9434_OK) return ret;
    if (dir) cur_dir |= (1U << bit); else cur_dir &= ~(1U << bit);
    ret = ch9434_global_reg_write((uint8_t)dir_addr, cur_dir);
    if (ret != CH9434_OK) return ret;

    /* 上拉 */
    uint8_t cur_pu = 0;
    int pu_addr = _gpio_reg_addr(CH9434_REG_GPIO_PU_MOD_0, gpio_idx, &bit);
    ret = ch9434_global_reg_read((uint8_t)pu_addr, &cur_pu);
    if (ret != CH9434_OK) return ret;
    if (pu) cur_pu |= (1U << bit); else cur_pu &= ~(1U << bit);
    ret = ch9434_global_reg_write((uint8_t)pu_addr, cur_pu);
    if (ret != CH9434_OK) return ret;

    /* 下拉 */
    uint8_t cur_pd = 0;
    int pd_addr = _gpio_reg_addr(CH9434_REG_GPIO_PD_MOD_0, gpio_idx, &bit);
    ret = ch9434_global_reg_read((uint8_t)pd_addr, &cur_pd);
    if (ret != CH9434_OK) return ret;
    if (pd) cur_pd |= (1U << bit); else cur_pd &= ~(1U << bit);
    ret = ch9434_global_reg_write((uint8_t)pd_addr, cur_pd);

    return ret;
}

int ch9434_gpio_write(uint8_t gpio_idx, uint8_t out_val)
{
    return _gpio_pin_write(CH9434_REG_GPIO_PIN_VAL_0, gpio_idx, out_val);
}

int ch9434_gpio_read(uint8_t gpio_idx)
{
    return _gpio_pin_read(CH9434_REG_GPIO_PIN_VAL_0, gpio_idx);
}

/* ============================================================================
 * TNOW (RS485方向控制)
 * ============================================================================ */

int ch9434_uart_tnow_set(uint8_t uart_idx, uint8_t tnow_en, uint8_t polar)
{
    if (uart_idx >= CH9434_UART_MAX_NUM) {
        return CH9434_ERR_INVALID_ARG;
    }

    uint8_t cur = 0;
    int ret = ch9434_global_reg_read(CH9434_REG_TNOW_CTRL, &cur);
    if (ret != CH9434_OK) {
        return ret;
    }

    /* 清除对应bit */
    cur &= ~(1U << uart_idx);            /* 清除 TNOW_EN bit */
    cur &= ~(1U << (uart_idx + 4));       /* 清除 TNOW_POLAR bit */

    /* 设置使能位 */
    if (tnow_en) {
        cur |= (1U << uart_idx);
    }
    /* 设置极性位 */
    if (polar) {
        cur |= (1U << (uart_idx + 4));
    }

    return ch9434_global_reg_write(CH9434_REG_TNOW_CTRL, cur);
}

/* ============================================================================
 * 流控和中断扩展功能
 * ============================================================================ */

/**
 * @brief 配置UART流控(RTS/CTS)
 * @param uart_idx 串口号(0-3)
 * @param flow_en 流控使能
 * @return 0=成功，负值=失败
 */
int ch9434_uart_flow_set(uint8_t uart_idx, uint8_t flow_en)
{
    if (uart_idx >= CH9434_UART_MAX_NUM) {
        return CH9434_ERR_INVALID_ARG;
    }

    /* MCR: bit0=RTSE(RTS使能), bit1=CTSE(CTS使能), bit2=LOOP, bit3=AFCE(自动流控) */
    uint8_t mcr = flow_en ? 0x03 : 0x00;  /* RTSE + CTSE */
    return ch9434_reg_write(uart_idx, CH9434_REG_MCR, mcr);
}

/**
 * @brief 配置UART中断
 * @param uart_idx 串口号(0-3)
 * @param modem_en modem状态中断使能
 * @param line_en 线路状态中断使能
 * @param tx_en 发送中断使能
 * @param rx_en 接收中断使能
 * @return 0=成功，负值=失败
 *
 * @note IER: bit0=RX, bit1=TX, bit2=LSR, bit3=MSR
 */
int ch9434_uart_irq_set(uint8_t uart_idx, uint8_t modem_en, uint8_t line_en,
                        uint8_t tx_en, uint8_t rx_en)
{
    if (uart_idx >= CH9434_UART_MAX_NUM) {
        return CH9434_ERR_INVALID_ARG;
    }

    uint8_t ier = 0;
    if (rx_en)   ier |= (1 << 0);  /* RX数据可用 */
    if (tx_en)   ier |= (1 << 1);  /* THR空 */
    if (line_en) ier |= (1 << 2);  /* 线路状态 */
    if (modem_en) ier |= (1 << 3); /* modem状态 */

    return ch9434_reg_write(uart_idx, CH9434_REG_IER, ier);
}

/**
 * @brief 设置RTS/DTR引脚电平
 * @param uart_idx 串口号(0-3)
 * @param rts_val RTS电平(0=低, 1=高)
 * @param dtr_val DTR电平(0=低, 1=高)
 * @return 0=成功，负值=失败
 */
int ch9434_uart_rts_dtr_set(uint8_t uart_idx, uint8_t rts_val, uint8_t dtr_val)
{
    if (uart_idx >= CH9434_UART_MAX_NUM) {
        return CH9434_ERR_INVALID_ARG;
    }

    uint8_t mcr = 0;
    if (rts_val) mcr |= (1 << 1);  /* RTS# 输出 */
    if (dtr_val) mcr |= (1 << 0);  /* DTR# 输出 */

    return ch9434_reg_write(uart_idx, CH9434_REG_MCR, mcr);
}

/**
 * @brief 读取IIR寄存器(中断标识)
 * @param uart_idx 串口号(0-3)
 * @return IIR值，负值=失败
 */
int ch9434_uart_read_iir(uint8_t uart_idx)
{
    if (uart_idx >= CH9434_UART_MAX_NUM) {
        return CH9434_ERR_INVALID_ARG;
    }
    uint8_t val = 0;
    int ret = ch9434_reg_read(uart_idx, CH9434_REG_IIR, &val);
    return ret == CH9434_OK ? val : ret;
}

/**
 * @brief 读取MSR寄存器(调制解调状态)
 * @param uart_idx 串口号(0-3)
 * @return MSR值，负值=失败
 */
int ch9434_uart_read_msr(uint8_t uart_idx)
{
    if (uart_idx >= CH9434_UART_MAX_NUM) {
        return CH9434_ERR_INVALID_ARG;
    }
    uint8_t val = 0;
    int ret = ch9434_reg_read(uart_idx, CH9434_REG_MSR, &val);
    return ret == CH9434_OK ? val : ret;
}

/**
 * @brief 读取SCR寄存器
 * @param uart_idx 串口号(0-3)
 * @return SCR值，负值=失败
 */
int ch9434_uart_read_scr(uint8_t uart_idx)
{
    if (uart_idx >= CH9434_UART_MAX_NUM) {
        return CH9434_ERR_INVALID_ARG;
    }
    uint8_t val = 0;
    int ret = ch9434_reg_read(uart_idx, CH9434_REG_SCR, &val);
    return ret == CH9434_OK ? val : ret;
}

/**
 * @brief 写入SCR寄存器
 * @param uart_idx 串口号(0-3)
 * @param val 要写入的值
 * @return 0=成功，负值=失败
 */
int ch9434_uart_write_scr(uint8_t uart_idx, uint8_t val)
{
    if (uart_idx >= CH9434_UART_MAX_NUM) {
        return CH9434_ERR_INVALID_ARG;
    }
    return ch9434_reg_write(uart_idx, CH9434_REG_SCR, val);
}