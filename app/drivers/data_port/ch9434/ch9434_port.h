/**
 * @file ch9434_port.h
 * @brief CH9434 4路UART数据端口封装
 *
 * 将CH9434 SPI转UART芯片封装为sb_data_port_t统一接口，
 * 使上层应用可以透明使用CH9434的任一UART通道。
 */

#ifndef __CH9434_PORT_H__
#define __CH9434_PORT_H__

#include "drivers/data_port/sb_data_port.h"
#include "os/os.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief CH9434数据端口初始化
 * @return 0=成功，负值=失败
 */
int sb_ch9434_port_init(void);

/**
 * @brief 绑定CH9434 UART通道为数据端口
 * @param uart_idx       UART通道号(0-3)
 * @param baudrate       波特率(如115200)
 * @param data_bits      数据位(默认8)
 * @param stop_bits      停止位(默认1)
 * @param parity         校验位(默认0=无校验)
 * @param buffer_size    接收环形缓冲区大小
 * @param rx_resume_work 数据到达时唤醒的工作项，可为NULL
 * @return 数据端口指针，NULL=失败
 */
sb_data_port_t *sb_ch9434_port_bind(uint8_t uart_idx,
                                     uint32_t baudrate,
                                     uint8_t data_bits,
                                     uint8_t stop_bits,
                                     uint8_t parity,
                                     uint16_t buffer_size,
                                     os_work_t *rx_resume_work);

/**
 * @brief 解绑CH9434数据端口
 * @param port 数据端口指针
 */
void sb_ch9434_port_unbind(sb_data_port_t *port);

#ifdef __cplusplus
}
#endif

#endif /* __CH9434_PORT_H__ */