/**
 * @file ch9434.h
 * @brief CH9434 SPI转4路UART驱动头文件
 */

#ifndef __CH9434_H__
#define __CH9434_H__

#include <stdint.h>
#include <stdbool.h>
#include "sys_log.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * 调试开关（编译时启用，发布时关闭）
 * ============================================================================ */

/* 设为 1 启用详细调试日志，设为 0 关闭（不影响错误日志）*/
#define CH9434_DEBUG_LOG   1

#if CH9434_DEBUG_LOG
#define CH9434_DBG(fmt, ...) SYS_LOG_DBG("[CH9434] " fmt, ##__VA_ARGS__)
#else
#define CH9434_DBG(fmt, ...) do {} while(0)
#endif

/* ============================================================================
 * 常量定义
 * ============================================================================ */

/** @brief 外接晶振频率 (32MHz) */
#define CH9434_EXT_CRYSTAL_HZ   32000000UL

/** @brief 芯片PLL输出频率 (约48MHz, 用于内部振荡器模式) */
#define CH9434_PLL_OUT_HZ       48000000UL

/** @brief 默认使用的时钟频率 (外接晶振32MHz) */
#define CH9434_CLK_HZ           CH9434_EXT_CRYSTAL_HZ

/** @brief 最大FIFO深度(字节) */
#define CH9434_UART_FIFO_SIZE    1280

/** @brief UART数量 */
#define CH9434_UART_MAX_NUM      4

/** @brief SPI主机默认频率 */
#define CH9434_SPI_DEFAULT_FREQ  500000UL

/** @brief 错误码 */
#define CH9434_OK                 0
#define CH9434_ERR_INVALID_ARG  -1
#define CH9434_ERR_NOT_INIT     -2
#define CH9434_ERR_SPI          -3
#define CH9434_ERR_REG          -4
#define CH9434_ERR_TIMEOUT      -5
#define CH9434_ERR_NOT_READY    -6

/* ============================================================================
 * 寄存器操作
 * ============================================================================ */

/** @brief 寄存器读写操作码 */
#define CH9434_REG_OP_WRITE      0x80
#define CH9434_REG_OP_READ       0x00

/** @brief UART基地址偏移 */
#define CH9434_UART_BASE(idx)    ((idx) << 4)   /* 0x00, 0x10, 0x20, 0x30 */

/** @brief UART寄存器偏移(基地址基础上) */
#define CH9434_REG_RBR           0x00   /* 接收缓冲 / 发送保持 / 除数低8位(DLAB=1) */
#define CH9434_REG_THR           0x00   /* 发送保持 / 除数低8位(DLAB=1) */
#define CH9434_REG_DLL           0x00   /* 除数低8位(DLAB=1时) */
#define CH9434_REG_IER           0x01   /* 中断使能 / 除数高8位(DLAB=1) */
#define CH9434_REG_DLM           0x01   /* 除数高8位(DLAB=1时) */
#define CH9434_REG_IIR           0x02   /* 中断标识 / FIFO控制 */
#define CH9434_REG_FCR           0x02   /* FIFO控制 */
#define CH9434_REG_LCR           0x03   /* 线控制 */
#define CH9434_REG_MCR           0x04   /* 调制解调控制 */
#define CH9434_REG_LSR           0x05   /* 线状态 */
#define CH9434_REG_MSR           0x06   /* 调制解调状态 */
#define CH9434_REG_SCR           0x07   /* 暂存寄存器 */

/** @brief LCR位定义 */
#define CH9434_LCR_BIT_DLAB      (1 << 7)   /* 除数锁存访问位 */

/** @brief LSR位定义 */
#define CH9434_LSR_BIT_DR         (1 << 0)   /* 数据就绪 */
#define CH9434_LSR_BIT_THRE       (1 << 5)   /* THR空 */
#define CH9434_LSR_BIT_TEMT       (1 << 6)   /* 发送器空 */

/** @brief FCR位定义 */
#define CH9434_FCR_BIT_FIFO_EN   (1 << 0)   /* FIFO使能 */
#define CH9434_FCR_BIT_RFR       (1 << 1)   /* 接收FIFO复位 */
#define CH9434_FCR_BIT_TFR       (1 << 2)   /* 发送FIFO复位 */
#define CH9434_FCR_BIT_DMA_MODE  (1 << 3)   /* DMA模式1 */
#define CH9434_FCR_TRIGGER(x)    (((x) & 0x03) << 6)  /* 接收触发等级: 0=1B, 1=16B, 2=32B, 3=56B */

/** @brief FIFO模式 (FCR bit7:6 控制接收触发等级) */
typedef enum {
    CH9434_FIFO_MODE_256  = 0,    /* 256字节FIFO */
    CH9434_FIFO_MODE_512  = 1,    /* 512字节FIFO */
    CH9434_FIFO_MODE_1024 = 2,    /* 1024字节FIFO */
    CH9434_FIFO_MODE_1280 = 3,    /* 1280字节FIFO (CH9434最大深度) */
} ch9434_fifo_mode_t;

/* ============================================================================
 * 数据位/停止位/校验位定义
 * ============================================================================ */

/** @brief 数据位 */
#define CH9434_DATA_5BIT         5
#define CH9434_DATA_6BIT         6
#define CH9434_DATA_7BIT         7
#define CH9434_DATA_8BIT         8

/** @brief 停止位 */
#define CH9434_STOP_1BIT         1
#define CH9434_STOP_2BIT         2

/** @brief 校验位 */
#define CH9434_PAR_NONE          0    /* 无校验 */
#define CH9434_PAR_ODD           1    /* 奇校验 */
#define CH9434_PAR_EVEN          2    /* 偶校验 */
#define CH9434_PAR_MARK          3    /* 置1 */
#define CH9434_PAR_SPACE         4    /* 置0 */

/* ============================================================================
 * 内部时钟和电源控制
 * ============================================================================ */

/** @brief 时钟控制寄存器 (0x48) */
#define CH9434_REG_CLK_CTRL      0x48
#define CH9434_REG_SLEEP_CFG     0x4A        /* 低功耗模式寄存器 */

/** @brief TNOW控制寄存器 (0x41) */
#define CH9434_REG_TNOW_CTRL     0x41
#define CH9434_REG_FIFO_CTRL     0x42        /* FIFO控制寄存器 */
#define CH9434_FIFO_CTRL_TR      (1 << 4)    /* FIFO方向: 0=读RX FIFO, 1=写TX FIFO */
#define CH9434_REG_FIFO_DATA_L   0x43        /* FIFO数据低字节 */
#define CH9434_REG_FIFO_DATA_H   0x44        /* FIFO数据高字节 */

/** @brief GPIO功能使能寄存器 (每寄存器8个GPIO, 共25个GPIO) */
#define CH9434_REG_GPIO_FUNC_EN_0  0x50
#define CH9434_REG_GPIO_FUNC_EN_1  0x51
#define CH9434_REG_GPIO_FUNC_EN_2  0x52
#define CH9434_REG_GPIO_FUNC_EN_3  0x53
/** @brief GPIO方向选择寄存器 */
#define CH9434_REG_GPIO_DIR_MOD_0  0x54
#define CH9434_REG_GPIO_DIR_MOD_1  0x55
#define CH9434_REG_GPIO_DIR_MOD_2  0x56
#define CH9434_REG_GPIO_DIR_MOD_3  0x57
/** @brief GPIO上拉设置寄存器 */
#define CH9434_REG_GPIO_PU_MOD_0    0x58
#define CH9434_REG_GPIO_PU_MOD_1    0x59
#define CH9434_REG_GPIO_PU_MOD_2    0x5A
#define CH9434_REG_GPIO_PU_MOD_3    0x5B
/** @brief GPIO下拉设置寄存器 */
#define CH9434_REG_GPIO_PD_MOD_0    0x5C
#define CH9434_REG_GPIO_PD_MOD_1    0x5D
#define CH9434_REG_GPIO_PD_MOD_2    0x5E
#define CH9434_REG_GPIO_PD_MOD_3    0x5F
/** @brief GPIO引脚电平寄存器 */
#define CH9434_REG_GPIO_PIN_VAL_0   0x60
#define CH9434_REG_GPIO_PIN_VAL_1   0x61
#define CH9434_REG_GPIO_PIN_VAL_2   0x62
#define CH9434_REG_GPIO_PIN_VAL_3   0x63

/** @brief TNOW位定义 */
#define CH9434_TNOW_POLAR_MASK     0xF0       /* bit7:4 = 极性 */
#define CH9434_TNOW_EN_MASK        0x0F       /* bit3:0 = 使能 */
#define CH9434_TNOW_POLAR(idx, v) (((v) & 1) << ((idx) + 4))  /* 极性位 */
#define CH9434_TNOW_EN(idx, v)    (((v) & 1) << (idx))         /* 使能位 */

/** @brief CLK_CTRL位定义 */
#define CH9434_CLK_MOD_MASK      0xC0       /* bit7:6 = 时钟源选择 */
#define CH9434_CLK_MOD_INT_OSC   0x00        /* MOD=00: 内部振荡器 (默认) */
#define CH9434_CLK_MOD_EXT_CRYSTAL 0x40      /* MOD=01: 外部晶振 (本模块使用) */
#define CH9434_CLK_MOD_EXT_CLK   0x80        /* MOD=10: 外部时钟 */
#define CH9434_CLK_XT_EN         (1 << 5)    /* 外部晶振/时钟使能 */
#define CH9434_CLK_DIV_MASK      0x1F        /* bit4:0 = 分频系数 */


/* ============================================================================
 * 公共API
 * ============================================================================ */

/**
 * @brief 初始化CH9434驱动
 * @param spi_freq SPI时钟频率(默认1MHz)
 * @return 0=成功，负值=失败
 */
int ch9434_init(uint32_t spi_freq);

/**
 * @brief 反初始化CH9434驱动
 * @return 0=成功，负值=失败
 */
int ch9434_deinit(void);

/**
 * @brief 检测CH9434是否通讯正常
 * @return true=正常，false=异常
 */
bool ch9434_is_ready(void);

/**
 * @brief 配置单路UART参数
 * @param uart_idx 串口号(0-3)
 * @param bps 波特率(如115200)
 * @param data_bits 数据位(5/6/7/8)
 * @param stop_bits 停止位(1/2)
 * @param parity 校验位(0=无,1=奇,2=偶)
 * @return 0=成功，负值=失败
 */
int ch9434_uart_config(uint8_t uart_idx, uint32_t bps,
                       uint8_t data_bits, uint8_t stop_bits, uint8_t parity);

/**
 * @brief 获取接收FIFO中的数据长度
 * @param uart_idx 串口号(0-3)
 * @return 可读数据字节数
 */
uint16_t ch9434_uart_rx_len(uint8_t uart_idx);

/**
 * @brief 获取发送FIFO中的可用空间长度
 * @param uart_idx 串口号(0-3)
 * @return 可写入的字节数
 */
uint16_t ch9434_uart_tx_free(uint8_t uart_idx);

/**
 * @brief 读取接收FIFO中的数据
 * @param uart_idx 串口号(0-3)
 * @param buf 数据缓存
 * @param len 最大读取长度
 * @return 实际读取的字节数
 */
int ch9434_uart_read(uint8_t uart_idx, uint8_t *buf, uint16_t len);

/**
 * @brief 写入发送FIFO数据
 * @param uart_idx 串口号(0-3)
 * @param buf 数据缓存
 * @param len 数据长度
 * @return 实际写入的字节数
 */
int ch9434_uart_write(uint8_t uart_idx, const uint8_t *buf, uint16_t len);

/**
 * @brief 刷新TX FIFO(等待发送完成)
 * @param uart_idx 串口号(0-3)
 * @return 0=成功，负值=失败
 */
int ch9434_uart_flush(uint8_t uart_idx);

/* ============================================================================
 * 扩展API(可选)
 * ============================================================================ */

/**
 * @brief 设置FIFO触发等级
 * @param uart_idx 串口号(0-3)
 * @param trigger 触发等级
 * @return 0=成功，负值=失败
 */
int ch9434_uart_set_fifo_mode(uint8_t uart_idx, ch9434_fifo_mode_t mode);

/**
 * @brief 初始化芯片时钟模式
 * @param xt_en 外部晶振使能
 * @param freq_mul_en 倍频使能
 * @param div_num 分频系数
 * @return 0=成功，负值=失败
 */
int ch9434_init_clk_mode(bool xt_en, bool freq_mul_en, uint8_t div_num);

/**
 * @brief 设置低功耗模式
 * @param enable true=进入低功耗，false=唤醒
 * @return 0=成功，负值=失败
 */
int ch9434_set_low_power(bool enable);

/**
 * @brief 配置UART流控(RTS/CTS)
 * @param uart_idx 串口号(0-3)
 * @param flow_en 流控使能
 * @return 0=成功，负值=失败
 */
int ch9434_uart_flow_set(uint8_t uart_idx, uint8_t flow_en);

/**
 * @brief 配置UART中断
 * @param uart_idx 串口号(0-3)
 * @param modem_en modem状态中断使能
 * @param line_en 线路状态中断使能
 * @param tx_en 发送中断使能
 * @param rx_en 接收中断使能
 * @return 0=成功，负值=失败
 */
int ch9434_uart_irq_set(uint8_t uart_idx, uint8_t modem_en, uint8_t line_en,
                        uint8_t tx_en, uint8_t rx_en);

/**
 * @brief 设置RTS/DTR引脚电平
 * @param uart_idx 串口号(0-3)
 * @param rts_val RTS电平(0=低, 1=高)
 * @param dtr_val DTR电平(0=低, 1=高)
 * @return 0=成功，负值=失败
 */
int ch9434_uart_rts_dtr_set(uint8_t uart_idx, uint8_t rts_val, uint8_t dtr_val);

/**
 * @brief 读取IIR寄存器(中断标识)
 * @param uart_idx 串口号(0-3)
 * @return IIR值，负值=失败
 */
int ch9434_uart_read_iir(uint8_t uart_idx);

/**
 * @brief 读取MSR寄存器(调制解调状态)
 * @param uart_idx 串口号(0-3)
 * @return MSR值，负值=失败
 */
int ch9434_uart_read_msr(uint8_t uart_idx);

/**
 * @brief 读取SCR寄存器
 * @param uart_idx 串口号(0-3)
 * @return SCR值，负值=失败
 */
int ch9434_uart_read_scr(uint8_t uart_idx);

/**
 * @brief 写入SCR寄存器
 * @param uart_idx 串口号(0-3)
 * @param val 要写入的值
 * @return 0=成功，负值=失败
 */
int ch9434_uart_write_scr(uint8_t uart_idx, uint8_t val);

/* ============================================================================
 * GPIO操作 (25个GPIO引脚: 0x50-0x63)
 * ============================================================================ */

/** @brief GPIO使能 */
#define CH9434_GPIO_ENABLE              1
#define CH9434_GPIO_DISABLE             0

/** @brief GPIO方向设置 */
#define CH9434_GPIO_DIR_IN              0
#define CH9434_GPIO_DIR_OUT             1

/** @brief GPIO上拉使能 */
#define CH9434_GPIO_PU_ENABLE           1
#define CH9434_GPIO_PU_DISABLE          0

/** @brief GPIO下拉使能 */
#define CH9434_GPIO_PD_ENABLE           1
#define CH9434_GPIO_PD_DISABLE          0

/** @brief GPIO输出设置 */
#define CH9434_GPIO_SET                 1
#define CH9434_GPIO_RESET               0

/**
 * @brief 配置GPIO功能
 * @param gpio_idx GPIO序号(0-24)
 * @param en 使能状态
 * @param dir GPIO方向
 * @param pu 上拉设置
 * @param pd 下拉设置
 * @return 0=成功，负值=失败
 */
int ch9434_gpio_set(uint8_t gpio_idx, uint8_t en, uint8_t dir, uint8_t pu, uint8_t pd);

/**
 * @brief 设置GPIO输出电平
 * @param gpio_idx GPIO序号(0-24)
 * @param out_val 输出电平(0=低, 1=高)
 * @return 0=成功，负值=失败
 */
int ch9434_gpio_write(uint8_t gpio_idx, uint8_t out_val);

/**
 * @brief 读取GPIO电平
 * @param gpio_idx GPIO序号(0-24)
 * @return 电平状态(0=低, 1=高, 负值=失败)
 */
int ch9434_gpio_read(uint8_t gpio_idx);

/* ============================================================================
 * TNOW (RS485方向控制)
 * ============================================================================ */

/**
 * @brief 配置串口TNOW输出(RS485方向控制)
 * @param uart_idx 串口号(0-3)
 * @param tnow_en 使能状态
 * @param polar 极性反向(0=正常, 1=反向)
 * @return 0=成功，负值=失败
 */
int ch9434_uart_tnow_set(uint8_t uart_idx, uint8_t tnow_en, uint8_t polar);

/* ============================================================================
 * 测试和Shell
 * ============================================================================ */

/**
 * @brief 注册CH9434 Shell命令
 */
void ch9434_shell_register(void);

/**
 * @brief 运行自动测试序列(烧录后调用)
 */
void ch9434_test_run_auto(void);

#ifdef __cplusplus
}
#endif

#endif /* __CH9434_H__ */