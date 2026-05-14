/**
 * @file ch9434_port.h
 * @brief CH9434 sb_data_port 适配层头文件
 * @version 1.1
 * @date 2026-05-14
 *
 * 实现 CH9434 UART 通道到 sb_data_port 接口的适配，
 * 使 CH9434 可以无缝接入系统的统一数据端口框架。
 */

#pragma once

#include "drivers/data_port/sb_data_port.h"
#include "../../extern_device/ch9434/ch9434_priv.h"
#include "../../extern_device/ch9434/ch9434.h"
#include "os/os.h"

/**
 * @brief CH9434 端口初始化
 * @return 0=成功
 */
int sb_ch9434_port_init(void);

/**
 * @brief 绑定 CH9434 UART 通道到 sb_data_port
 * @param device CH9434 设备指针
 * @param uart_ch UART 通道号 (0-3)
 * @param baudrate 波特率
 * @param buffer_size 接收缓冲区大小
 * @param frame_ms 帧超时 (0=流模式)
 * @param rx_resume_work 接收唤醒工作项，可为 NULL
 * @return sb_data_port_t 指针，失败返回 NULL
 */
sb_data_port_t *sb_ch9434_port_bind(ch9434_device_t *device,
                                   uint8_t uart_ch,
                                   uint32_t baudrate,
                                   uint16_t buffer_size,
                                   uint8_t frame_ms,
                                   os_work_t *rx_resume_work);

/**
 * @brief 解绑 CH9434 端口
 * @param port sb_data_port 指针
 */
void sb_ch9434_port_unbind(sb_data_port_t *port);