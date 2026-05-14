/**
 * @file ch9434_priv.h
 * @brief CH9434M SPI转4路UART 驱动私有定义
 * @version 1.0
 * @date 2026-05-14
 *
 * 基于沁恒 CH9434.H 寄存器映射和 CH9434.C 参考实现
 */

#ifndef _CH9434_PRIV_H_
#define _CH9434_PRIV_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>
#include "driver/spi_master.h"
#include "os/os.h"

/* ============================================================================
 * 常量定义
 * ============================================================================ */

/** @brief 最大支持设备数量 */
#define CH9434_MAX_DEVICES            2

/** @brief UART 通道数量 */
#define CH9434_UART_CHANNELS          4

/** @brief 默认 SPI 频率 (15MHz) */
#define CH9434_DEFAULT_SPI_FREQ       10000000

/** @brief 默认 SPI 模式 (mode 0: CPOL=0, CPHA=0) */
#define CH9434_DEFAULT_SPI_MODE       0

/** @brief 默认外部晶振频率 (32MHz) */
#define CH9434_DEFAULT_XT_FREQ        32000000

/** @brief PLL 倍频系数 (固定值) */
#define CH9434_PLL_MULTIPLIER         15

/** @brief 默认分频系数 */
#define CH9434_DEFAULT_DIV_NUM        13

/** @brief 计算出的系统主频 = 32MHz * 15 / 13 ≈ 36.92MHz */
#define CH9434_SYS_FREQUENCY          (CH9434_DEFAULT_XT_FREQ * CH9434_PLL_MULTIPLIER / CH9434_DEFAULT_DIV_NUM)

/** @brief 串口基准时钟 = 系统主频 / 8 ≈ 4.615MHz */
#define CH9434_UART_CLK_BASE          (CH9434_SYS_FREQUENCY / 8)

/** @brief 波特率除数计算公式: DIV = 921600 / baudrate (基于 32MHz 晶振 + PLL 配置) */
#define CH9434_BAUD_DIV(baudrate)     (921600 / (baudrate))

/* ============================================================================
 * 错误码定义
 * ============================================================================ */

#define CH9434_OK                     0       /* 成功 */
#define CH9434_ERR_INVALID_ARG       -1       /* 无效参数 */
#define CH9434_ERR_NO_DEVICE         -2       /* 无可用设备资源 */
#define CH9434_ERR_NOT_INIT          -3       /* 设备未初始化 */
#define CH9434_ERR_INIT_FAILED       -4       /* 初始化失败 */
#define CH9434_ERR_NOT_FOUND         -5       /* 芯片未找到 */
#define CH9434_ERR_COMM              -6       /* 通信错误 */
#define CH9434_ERR_TIMEOUT           -7       /* 操作超时 */
#define CH9434_ERR_NO_MEM            -8       /* 内存不足 */
#define CH9434_ERR_MAX_DEVICES       -9       /* 达到最大设备数 */

/* ============================================================================
 * 寄存器地址定义 (来自 CH9434.H)
 * ============================================================================ */

/* 寄存器操作标志 */
#define CH9434_REG_OP_WRITE           0x80    /* 写操作标志 (bit7=1) */
#define CH9434_REG_OP_READ            0x00    /* 读操作标志 (bit7=0) */

/* 使能/禁用标志 */
#define CH9434_ENABLE                 1
#define CH9434_DISABLE                0

/* UART 寄存器偏移地址 (每个通道 base + 0x10*ch) */
#define CH9434_UART0_REG_OFFSET       0x00
#define CH9434_UART1_REG_OFFSET       0x10
#define CH9434_UART2_REG_OFFSET       0x20
#define CH9434_UART3_REG_OFFSET       0x30

/* UART 各通道寄存器地址 */
#define CH9434_UARTx_RBR_ADD(ch)      (0x00 + 0x10 * (ch))   /* 接收缓冲寄存器 / 发送保持寄存器 (R/W) */
#define CH9434_UARTx_THR_ADD(ch)      (0x00 + 0x10 * (ch))   /* THR (写) */
#define CH9434_UARTx_IER_ADD(ch)      (0x01 + 0x10 * (ch))   /* 中断使能寄存器 (R/W) */
#define CH9434_UARTx_IIR_ADD(ch)      (0x02 + 0x10 * (ch))   /* 中断识别寄存器 (R) / FIFO 控制寄存器 (W) */
#define CH9434_UARTx_FCR_ADD(ch)      (0x02 + 0x10 * (ch))   /* FIFO 控制寄存器 (W) */
#define CH9434_UARTx_LCR_ADD(ch)      (0x03 + 0x10 * (ch))   /* 线路控制寄存器 (R/W) */
#define CH9434_UARTx_MCR_ADD(ch)      (0x04 + 0x10 * (ch))   /* Modem 控制寄存器 (R/W) */
#define CH9434_UARTx_LSR_ADD(ch)      (0x05 + 0x10 * (ch))   /* 线路状态寄存器 (R) */
#define CH9434_UARTx_MSR_ADD(ch)      (0x06 + 0x10 * (ch))   /* Modem 状态寄存器 (R) */
#define CH9434_UARTx_SCR_ADD(ch)      (0x07 + 0x10 * (ch))   /* 用户自定义寄存器 (R/W) */
#define CH9434_UARTx_DLL_ADD(ch)      (0x00 + 0x10 * (ch))   /* 除数锁存低字节 (DLAB=1) */
#define CH9434_UARTx_DLM_ADD(ch)      (0x01 + 0x10 * (ch))   /* 除数锁存高字节 (DLAB=1) */

/* LCR 位定义 */
#define CH9434_UARTx_BIT_DLAB         (1 << 7)   /* 除数锁存访问位 */
#define CH9434_UARTx_BIT_BREAK         (1 << 6)   /* 中止位设置 */

/* 全局控制寄存器 */
#define CH9434_TNOW_CTRL_CFG_ADD      0x41    /* TNOW 控制寄存器 (R/W) */
#define CH9434_FIFO_CTRL_ADD          0x42    /* FIFO 控制寄存器 (R/W, 选择通道) */
#define CH9434_FIFO_CTRL_L_ADD        0x43    /* FIFO 计数低字节 (R) */
#define CH9434_FIFO_CTRL_H_ADD        0x44    /* FIFO 计数高字节 (R) */
#define CH9434_CLK_CTRL_CFG_ADD        0x48    /* 时钟控制寄存器 (R/W) */
#define CH9434_SLEEP_MOD_CFG_ADD      0x4A    /* 低功耗模式寄存器 (R/W) */

/* GPIO 寄存器 (暂不实现，保留地址定义) */
#define CH9434_GPIO_FUNC_EN_0         0x50    /* GPIO 功能使能寄存器 0 */
#define CH9434_GPIO_FUNC_EN_1         0x51    /* GPIO 功能使能寄存器 1 */
#define CH9434_GPIO_FUNC_EN_2         0x52    /* GPIO 功能使能寄存器 2 */
#define CH9434_GPIO_FUNC_EN_3         0x53    /* GPIO 功能使能寄存器 3 */
#define CH9434_GPIO_DIR_MOD_0          0x54    /* GPIO 方向设置寄存器 0 */
#define CH9434_GPIO_DIR_MOD_1          0x55    /* GPIO 方向设置寄存器 1 */
#define CH9434_GPIO_DIR_MOD_2          0x56    /* GPIO 方向设置寄存器 2 */
#define CH9434_GPIO_DIR_MOD_3          0x57    /* GPIO 方向设置寄存器 3 */
#define CH9434_GPIO_PU_MOD_0           0x58    /* GPIO 上拉设置寄存器 0 */
#define CH9434_GPIO_PU_MOD_1           0x59    /* GPIO 上拉设置寄存器 1 */
#define CH9434_GPIO_PU_MOD_2           0x5A    /* GPIO 上拉设置寄存器 2 */
#define CH9434_GPIO_PU_MOD_3           0x5B    /* GPIO 上拉设置寄存器 3 */
#define CH9434_GPIO_PD_MOD_0           0x5C    /* GPIO 下拉设置寄存器 0 */
#define CH9434_GPIO_PD_MOD_1           0x5D    /* GPIO 下拉设置寄存器 1 */
#define CH9434_GPIO_PD_MOD_2           0x5E    /* GPIO 下拉设置寄存器 2 */
#define CH9434_GPIO_PD_MOD_3           0x5F    /* GPIO 下拉设置寄存器 3 */
#define CH9434_GPIO_PIN_VAL_0          0x60    /* GPIO 电平值寄存器 0 */
#define CH9434_GPIO_PIN_VAL_1          0x61    /* GPIO 电平值寄存器 1 */
#define CH9434_GPIO_PIN_VAL_2          0x62    /* GPIO 电平值寄存器 2 */
#define CH9434_GPIO_PIN_VAL_3          0x63    /* GPIO 电平值寄存器 3 */

/* FIFO 控制相关 */
#define CH9434_FIFO_CTRL_TR           (1 << 4)   /* 发送/接收选择: 1=发送, 0=接收 */
#define CH9434_FIFO_UART_IDX_MASK      0x0F        /* UART 通道号掩码 */

/* 时钟控制相关 */
#define CH9434_CLK_CTRL_PLL_EN         (1 << 7)   /* PLL 倍频使能 */
#define CH9434_CLK_CTRL_XT_EN          (1 << 6)    /* 外部晶振使能 */
#define CH9434_CLK_CTRL_XT_POWER       (1 << 5)    /* 晶振电源控制 */
#define CH9434_CLK_DIV_MASK            0x1F        /* 分频系数掩码 */

/* ============================================================================
 * 串口参数枚举定义 (来自 CH9434.H)
 * ============================================================================ */

/** @brief 数据位长度 */
typedef enum {
    CH9434_UART_5_BITS = 5,
    CH9434_UART_6_BITS = 6,
    CH9434_UART_7_BITS = 7,
    CH9434_UART_8_BITS = 8,
} ch9434_uart_data_bits_t;

/** @brief 停止位长度 */
typedef enum {
    CH9434_UART_1_STOP_BIT = 1,
    CH9434_UART_2_STOP_BITS = 2,
} ch9434_uart_stop_bits_t;

/** @brief 校验位类型 */
typedef enum {
    CH9434_UART_PARITY_NONE  = 0x00,   /* 无校验 */
    CH9434_UART_PARITY_ODD   = 0x01,   /* 奇校验 */
    CH9434_UART_PARITY_EVEN  = 0x02,   /* 偶校验 */
    CH9434_UART_PARITY_MARK  = 0x03,   /* 置1 (MARK) */
    CH9434_UART_PARITY_SPACE = 0x04,   /* 置0 (SPACE) */
} ch9434_uart_parity_t;

/** @brief FIFO 触发等级 */
typedef enum {
    CH9434_UART_FIFO_LEVEL_1   = 0,   /* 触发点 1 字节 */
    CH9434_UART_FIFO_LEVEL_4   = 1,   /* 触发点 4 字节 */
    CH9434_UART_FIFO_LEVEL_8   = 2,   /* 触发点 8 字节 */
    CH9434_UART_FIFO_LEVEL_14  = 3,   /* 触发点 14 字节 */
} ch9434_uart_fifo_level_t;

/** @brief 低功耗模式 */
typedef enum {
    CH9434_LOWPOWER_INVALID = 0,       /* 不进入低功耗模式 */
    CH9434_LOWPOWER_IDLE    = 1,       /* IDLE 状态 */
    CH9434_LOWPOWER_STOP    = 2,       /* STOP 状态 */
    CH9434_LOWPOWER_SLEEP   = 3,       /* SLEEP 状态 */
} ch9434_lowpower_mode_t;

/** @brief UART 通道号 */
typedef enum {
    CH9434_UART_CH0 = 0,
    CH9434_UART_CH1 = 1,
    CH9434_UART_CH2 = 2,
    CH9434_UART_CH3 = 3,
} ch9434_uart_ch_t;

/* ============================================================================
 * 内部数据结构
 * ============================================================================ */

/**
 * @brief CH9434 设备内部数据
 */
typedef struct {
    spi_host_device_t spi_host;        /* SPI 主机编号 */
    spi_device_handle_t spi_hdl;        /* SPI 设备句柄 */
    int cs_gpio;                        /* CS 片选引脚 */
    bool driver_installed;             /* SPI 驱动是否已安装 */

    /* 统计信息 */
    uint32_t tx_count;                 /* 发送字节数 */
    uint32_t rx_count;                 /* 接收字节数 */
    uint32_t error_count;               /* 错误计数 */
    uint32_t comm_fail_count;           /* 通信失败计数 */

    os_mutex_t lock;                   /* 互斥锁，保护 SPI 通信 */
} ch9434_internal_t;

/**
 * @brief CH9434 设备实例结构 (不透明类型)
 */
struct ch9434_device_s {
    uint8_t device_id;                 /* 设备 ID */
    bool is_initialized;               /* 初始化标志 */
    bool is_comm_ok;                   /* 通信正常标志 */

    ch9434_internal_t *internal;       /* 内部数据指针 */
};

/* ============================================================================
 * 内部函数声明 (定义在 ch9434_spi.c)
 * ============================================================================ */

/**
 * @brief SPI 片选拉低
 */
void ch9434_spi_cs_low(void);

/**
 * @brief SPI 片选拉高
 */
void ch9434_spi_cs_high(void);

/**
 * @brief SPI 单字节读写
 * @param tx_data 发送的数据
 * @return 接收到的数据
 */
uint8_t ch9434_spi_transfer_byte(uint8_t tx_data);

/**
 * @brief US 延时 (参考 CH9434.C 中的 CH9434_US_DELAY 实现)
 */
void ch9434_us_delay(void);

#ifdef __cplusplus
}
#endif

#endif /* _CH9434_PRIV_H_ */