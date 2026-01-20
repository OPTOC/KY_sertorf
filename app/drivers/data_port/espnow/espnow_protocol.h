/*
 * ESP-NOW 通信协议定义
 *
 * 用于主机和从机之间的通信协议
 */

#ifndef ESPNOW_PROTOCOL_H
#define ESPNOW_PROTOCOL_H

#include <stdint.h>
#include "esp_mac.h"

// ============================================================================
// 协议版本和设备类型定义
// ============================================================================

#define ESPNOW_PROTOCOL_VERSION  0x0FA

// 设备类型枚举
typedef enum {
    ESPNOW_DEVICE_MASTER = 0x01,  // 主机（Host/Master）
    ESPNOW_DEVICE_SLAVE  = 0x02,  // 从机（Slave/Aircraft）
} espnow_device_type_t;

// 消息类型枚举
typedef enum {
    ESPNOW_MSG_TYPE_DATA       = 0x01,  // 数据消息
    ESPNOW_MSG_TYPE_HEARTBEAT  = 0x02,  // 心跳消息
    ESPNOW_MSG_TYPE_ACK        = 0x03,  // 确认消息
    ESPNOW_MSG_TYPE_CMD        = 0x04,  // 命令消息
} espnow_msg_type_t;

// ============================================================================
// 协议头结构
// ============================================================================

typedef struct {
    uint8_t  protocol_version;    // 协议版本
    uint8_t  device_type;         // 设备类型（主/从）
    uint8_t  msg_type;            // 消息类型
    uint8_t  seq_num;             // 序列号
    uint8_t  mac_addr[6];         // 发送者 MAC 地址
    uint16_t data_len;            // 数据长度（不包括协议头）
    uint8_t  reserved[2];         // 保留字段
} __attribute__((packed)) espnow_data_header_t;

// ============================================================================
// 完整数据包结构
// ============================================================================

#define ESPNOW_MAX_DATA_LEN  200  // 最大数据长度

typedef struct {
    espnow_data_header_t header;
    uint8_t data[ESPNOW_MAX_DATA_LEN];
} __attribute__((packed)) espnow_data_packet_t;

// ============================================================================
// 辅助宏和函数
// ============================================================================

#define ESPNOW_HEADER_LEN  sizeof(espnow_data_header_t)
#define ESPNOW_MAX_PACKET_LEN  (ESPNOW_HEADER_LEN + ESPNOW_MAX_DATA_LEN)

/**
 * @brief 初始化协议头
 *
 * @param header 协议头指针
 * @param device_type 设备类型（主/从）
 * @param msg_type 消息类型
 * @param data_len 数据长度
 * @param mac_addr 发送者 MAC 地址
 */
static inline void espnow_init_header(espnow_data_header_t *header,
                                       espnow_device_type_t device_type,
                                       espnow_msg_type_t msg_type,
                                       uint16_t data_len,
                                       const uint8_t *mac_addr)
{
    header->protocol_version = ESPNOW_PROTOCOL_VERSION;
    header->device_type = device_type;
    header->msg_type = msg_type;
    header->seq_num = 0;
    if (mac_addr) {
        memcpy(header->mac_addr, mac_addr, 6);
    } else {
        memset(header->mac_addr, 0, 6);
    }
    header->data_len = data_len;
    memset(header->reserved, 0, 2);
}

/**
 * @brief 验证协议头
 *
 * @param header 协议头指针
 * @return true 协议头有效
 * @return false 协议头无效
 */
static inline bool espnow_validate_header(const espnow_data_header_t *header)
{
    return (header != NULL &&
            header->protocol_version == ESPNOW_PROTOCOL_VERSION &&
            (header->device_type == ESPNOW_DEVICE_MASTER ||
             header->device_type == ESPNOW_DEVICE_SLAVE) &&
            header->data_len <= ESPNOW_MAX_DATA_LEN);
}

#endif // ESPNOW_PROTOCOL_H
