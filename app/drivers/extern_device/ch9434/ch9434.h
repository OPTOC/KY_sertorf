/**
 * @file ch9434.h
 * @brief CH9434M SPI转4路UART 驱动头文件
 * @version 1.0
 * @date 2026-05-14
 *
 * CH9434M 是南京沁恒微电子推出的 SPI 转四串口芯片驱动
 * 支持 4 路独立 UART，每路可达 921600 bps
 */

#ifndef _CH9434_H_
#define _CH9434_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>
#include "hal/spi_types.h"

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
 * 数据结构定义
 * ============================================================================ */

/**
 * @brief SPI 配置结构
 */
typedef struct {
    spi_host_device_t spi_host;       /* SPI 主机编号 (SPI2_HOST 等) */
    int sck_gpio;                      /* SCK 引脚号 */
    int mosi_gpio;                     /* MOSI 引脚号 */
    int miso_gpio;                     /* MISO 引脚号 */
    int cs_gpio;                       /* CS 片选引脚号 */
    uint32_t spi_freq;                 /* SPI 时钟频率 (Hz)，默认 15MHz */
    uint8_t spi_mode;                  /* SPI 模式 (0-3)，默认 0 */
} ch9434_spi_config_t;

/**
 * @brief UART 配置结构
 */
typedef struct {
    uint32_t baudrate;                 /* 波特率 (如 115200, 921600) */
    uint8_t data_bits;                /* 数据位 (5-8) */
    uint8_t stop_bits;                /* 停止位 (1 或 2) */
    uint8_t parity;                   /* 校验位 (0=无, 1=奇, 2=偶) */
} ch9434_uart_config_t;

/**
 * @brief 设备统计信息
 */
typedef struct {
    uint32_t tx_count;                /* 发送字节数 */
    uint32_t rx_count;                /* 接收字节数 */
    uint32_t error_count;              /* 错误计数 */
    uint32_t comm_fail_count;          /* 通信失败计数 */
} ch9434_stats_t;

/**
 * @brief CH9434 设备实例 (不透明类型)
 */
typedef struct ch9434_device_s ch9434_device_t;

/* ============================================================================
 * 设备管理器接口
 * ============================================================================ */

/**
 * @brief 初始化设备管理器
 * @note 必须在使用任何 CH9434 功能之前调用
 */
void ch9434_manager_init(void);

/**
 * @brief 注册 CH9434 设备
 * @param spi_config SPI 配置
 * @return 成功返回设备 ID (0-CH9434_MAX_DEVICES-1)，失败返回负错误码
 */
int ch9434_manager_register(const ch9434_spi_config_t *spi_config);

/**
 * @brief 注销 CH9434 设备
 * @param device_id 设备 ID
 * @return 成功返回 CH9434_OK，失败返回负错误码
 */
int ch9434_manager_unregister(uint8_t device_id);

/**
 * @brief 获取设备实例
 * @param device_id 设备 ID
 * @return 成功返回设备指针，失败返回 NULL
 */
ch9434_device_t* ch9434_manager_get_device(uint8_t device_id);

/**
 * @brief 获取当前设备数量
 * @return 当前已注册的设备数量
 */
uint8_t ch9434_manager_get_device_count(void);

/* ============================================================================
 * 设备操作接口
 * ============================================================================ */

/**
 * @brief 初始化 CH9434 设备
 * @param device 设备实例
 * @param spi_config SPI 配置
 * @return 成功返回 CH9434_OK，失败返回负错误码
 */
int ch9434_init(ch9434_device_t *device, const ch9434_spi_config_t *spi_config);

/**
 * @brief 反初始化设备
 * @param device 设备实例
 */
void ch9434_deinit(ch9434_device_t *device);

/**
 * @brief 检查设备通信是否正常
 * @param device 设备实例
 * @return true=正常, false=异常
 */
bool ch9434_is_comm_ok(ch9434_device_t *device);

/**
 * @brief 探测 CH9434 芯片是否存在
 * @param device 设备实例
 * @return 存在返回 CH9434_OK，不存在返回 CH9434_ERR_NOT_FOUND
 */
int ch9434_probe(ch9434_device_t *device);

/* ============================================================================
 * 时钟控制接口
 * ============================================================================ */

/**
 * @brief 设置外部晶振频率
 * @param x_freq 晶振频率 (Hz)
 * @note 默认值: 32000000 (32MHz)
 */
void ch9434_osc_xt_freq_set(uint32_t x_freq);

/**
 * @brief 获取系统主频
 * @return 系统主频 (Hz)
 */
uint32_t ch9434_get_sys_frequency(void);

/**
 * @brief 初始化芯片时钟模式
 * @param xt_en 外部晶振使能 (1=使能)
 * @param pll_en PLL 倍频使能 (1=使能)
 * @param div_num 分频系数 (0-31)
 * @note 推荐配置: xt_en=1, pll_en=1, div_num=13
 *       系统主频 = osc_freq * 15 / div_num (PLL 固定 15 倍)
 */
void ch9434_init_clk_mode(uint8_t xt_en, uint8_t pll_en, uint8_t div_num);

/* ============================================================================
 * UART 操作接口
 * ============================================================================ */

/**
 * @brief 配置 UART 通道
 * @param device 设备实例
 * @param ch UART 通道号 (0-3)
 * @param config UART 配置
 * @return 成功返回 CH9434_OK
 */
int ch9434_uart_config(ch9434_device_t *device, uint8_t ch, const ch9434_uart_config_t *config);

/**
 * @brief 使能 UART 通道
 * @param device 设备实例
 * @param ch UART 通道号 (0-3)
 * @param enable true=使能, false=禁用
 */
void ch9434_uart_enable(ch9434_device_t *device, uint8_t ch, bool enable);

/**
 * @brief 设置 UART 参数 (基础接口)
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @param bps 波特率
 * @param data_bits 数据位 (5-8)
 * @param stop_bits 停止位 (1 或 2)
 * @param veri_bits 校验位 (0=无, 1=奇, 2=偶)
 */
void ch9434_uart_para_set(ch9434_device_t *device, uint8_t uart_idx,
                          uint32_t bps, uint8_t data_bits,
                          uint8_t stop_bits, uint8_t veri_bits);

/**
 * @brief 设置 UART FIFO
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @param fifo_en FIFO 使能 (1=使能, 0=禁用)
 * @param fifo_level FIFO 触发等级 (0=1字节, 1=4字节, 2=8字节, 3=14字节)
 */
void ch9434_uart_fifo_set(ch9434_device_t *device, uint8_t uart_idx,
                          uint8_t fifo_en, uint8_t fifo_level);

/**
 * @brief 设置 UART 中断
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @param modem MODEM 信号中断
 * @param line 线路状态中断
 * @param tx 发送中断
 * @param rx 接收中断
 */
void ch9434_uart_irq_set(ch9434_device_t *device, uint8_t uart_idx,
                         uint8_t modem, uint8_t line,
                         uint8_t tx, uint8_t rx);

/**
 * @brief 开启 UART 中断请求
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 */
void ch9434_uart_irq_open(ch9434_device_t *device, uint8_t uart_idx);

/**
 * @brief 设置 UART RTS/DTR 引脚
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @param rts_val RTS 引脚电平 (1=高, 0=低)
 * @param dtr_val DTR 引脚电平 (1=高, 0=低)
 */
void ch9434_uart_rts_dtr_pin(ch9434_device_t *device, uint8_t uart_idx,
                             uint8_t rts_val, uint8_t dtr_val);

/**
 * @brief 发送数据
 * @param device 设备实例
 * @param ch UART 通道号 (0-3)
 * @param data 数据指针
 * @param len 数据长度
 * @return 实际发送的字节数
 */
int ch9434_uart_write(ch9434_device_t *device, uint8_t ch,
                      const uint8_t *data, uint16_t len);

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
                     uint8_t *buf, uint16_t buf_size, uint16_t timeout_ms);

/**
 * @brief 获取接收缓冲区中的数据量
 * @param device 设备实例
 * @param ch UART 通道号 (0-3)
 * @return 可读字节数
 */
uint16_t ch9434_uart_available(ch9434_device_t *device, uint8_t ch);

/**
 * @brief 清空接收缓冲区
 * @param device 设备实例
 * @param ch UART 通道号 (0-3)
 */
void ch9434_uart_flush(ch9434_device_t *device, uint8_t ch);

/* ============================================================================
 * FIFO 操作接口
 * ============================================================================ */

/**
 * @brief 获取接收 FIFO 数据长度
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @return 接收 FIFO 中的字节数
 */
uint16_t ch9434_uart_get_rx_fifo_len(ch9434_device_t *device, uint8_t uart_idx);

/**
 * @brief 读取接收 FIFO 数据
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @param buf 数据存储缓冲区
 * @param read_len 读取长度
 * @return 0=成功
 */
int ch9434_uart_get_rx_fifo_data(ch9434_device_t *device, uint8_t uart_idx,
                                  uint8_t *buf, uint16_t read_len);

/**
 * @brief 获取发送 FIFO 剩余空间
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @return 发送 FIFO 剩余空间
 */
uint16_t ch9434_uart_get_tx_fifo_len(ch9434_device_t *device, uint8_t uart_idx);

/**
 * @brief 写入发送 FIFO 数据
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @param data 发送数据缓冲区
 * @param send_len 发送长度
 * @return 0=成功
 */
int ch9434_uart_set_tx_fifo_data(ch9434_device_t *device, uint8_t uart_idx,
                                  const uint8_t *data, uint16_t send_len);

/* ============================================================================
 * 寄存器读取接口
 * ============================================================================ */

/**
 * @brief 读取 IIR 寄存器 (中断识别)
 */
uint8_t ch9434_uart_read_iir(ch9434_device_t *device, uint8_t uart_idx);

/**
 * @brief 读取 LSR 寄存器 (线路状态)
 */
uint8_t ch9434_uart_read_lsr(ch9434_device_t *device, uint8_t uart_idx);

/**
 * @brief 读取 MSR 寄存器 (Modem 状态)
 */
uint8_t ch9434_uart_read_msr(ch9434_device_t *device, uint8_t uart_idx);

/**
 * @brief 读取 LCR 寄存器 (线路控制)
 */
uint8_t ch9434_uart_read_lcr(ch9434_device_t *device, uint8_t uart_idx);

/**
 * @brief 读取 SCR 寄存器 (用户自定义)
 */
uint8_t ch9434_uart_read_scr(ch9434_device_t *device, uint8_t uart_idx);

/**
 * @brief 写入 SCR 寄存器 (用户自定义)
 */
void ch9434_uart_write_scr(ch9434_device_t *device, uint8_t uart_idx, uint8_t scr_val);

/**
 * @brief 获取线路状态
 * @param device 设备实例
 * @param ch UART 通道号 (0-3)
 * @return LSR 寄存器值
 */
uint8_t ch9434_uart_get_lsr(ch9434_device_t *device, uint8_t ch);

/**
 * @brief 检查发送 FIFO 是否为空
 * @param device 设备实例
 * @param ch UART 通道号 (0-3)
 * @return true=空, false=非空
 */
bool ch9434_uart_tx_empty(ch9434_device_t *device, uint8_t ch);

/* ============================================================================
 * 复位和低功耗接口
 * ============================================================================ */

/**
 * @brief 串口软复位
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 */
void ch9434_uart_soft_reset(ch9434_device_t *device, uint8_t uart_idx);

/**
 * @brief 设置串口低功耗模式
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @param lowpower_en 低功耗使能 (1=使能, 0=禁用)
 */
void ch9434_uart_lowpower_mode_set(ch9434_device_t *device, uint8_t uart_idx, uint8_t lowpower_en);

/**
 * @brief 设置芯片低功耗模式
 * @param device 设备实例
 * @param mode 低功耗模式 (0=无效, 1=IDLE, 2=STOP, 3=SLEEP)
 */
void ch9434_lower_power_mode_set(ch9434_device_t *device, uint8_t mode);

/**
 * @brief 唤醒芯片
 * @param device 设备实例
 */
void ch9434_wake_up(ch9434_device_t *device);

/* ============================================================================
 * 波特率计算接口
 * ============================================================================ */

/**
 * @brief 计算波特率除数 (16 位)
 * @param baudrate 目标波特率
 * @return 除数值 (16 位)
 * @note 公式: DIV = 10 * sys_clk / 8 / baudrate
 */
uint16_t ch9434_calc_baud_div(uint32_t baudrate);

/* ============================================================================
 * 统计和辅助接口
 * ============================================================================ */

/**
 * @brief 获取设备统计信息
 * @param device 设备实例
 * @param stats 输出统计信息结构
 */
void ch9434_get_stats(ch9434_device_t *device, ch9434_stats_t *stats);

/**
 * @brief 更新接收计数 (内部使用)
 */
void ch9434_inc_rx_count(ch9434_device_t *device, uint32_t count);

/**
 * @brief 更新发送计数 (内部使用)
 */
void ch9434_inc_tx_count(ch9434_device_t *device, uint32_t count);

/**
 * @brief 重置错误计数 (内部使用)
 */
void ch9434_reset_error_count(ch9434_device_t *device);

/**
 * @brief 增加错误计数 (内部使用)
 */
void ch9434_inc_error_count(ch9434_device_t *device);

/**
 * @brief 寄存器读取 (内部使用)
 * @param device 设备实例
 * @param addr 寄存器地址
 * @return 读取的数据
 */
uint8_t ch9434_reg_read(ch9434_device_t *device, uint8_t addr);

/**
 * @brief 寄存器写入 (内部使用)
 * @param device 设备实例
 * @param addr 寄存器地址
 * @param data 写入的数据
 */
void ch9434_reg_write(ch9434_device_t *device, uint8_t addr, uint8_t data);

/**
 * @brief 读取连续寄存器 (内部使用)
 * @param device 设备实例
 * @param addr 起始寄存器地址
 * @param buf 数据缓冲区
 * @param len 读取长度
 */
void ch9434_reg_read_n(ch9434_device_t *device, uint8_t addr, uint8_t *buf, uint16_t len);

/**
 * @brief 写入连续寄存器 (内部使用)
 * @param device 设备实例
 * @param addr 起始寄存器地址
 * @param data 数据指针
 * @param len 写入长度
 */
void ch9434_reg_write_n(ch9434_device_t *device, uint8_t addr, const uint8_t *data, uint16_t len);

/* ============================================================================
 * 测试接口
 * ============================================================================ */

/**
 * @brief 回环测试
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @return 测试结果: 0=成功, 负值=错误码
 * @note 需要将 TX 和 RX 引脚短接才能通过测试
 */
int ch9434_loopback_test(ch9434_device_t *device, uint8_t uart_idx);

/**
 * @brief 自检测试
 * @param device 设备实例
 * @param uart_idx UART 通道号 (0-3)
 * @return 测试结果: 0=成功, 负值=错误码
 */
int ch9434_self_test(ch9434_device_t *device, uint8_t uart_idx);

/**
 * @brief 获取测试模式说明
 */
const char* ch9434_get_test_mode_desc(int mode);

#ifdef __cplusplus
}
#endif

#endif /* _CH9434_H_ */