#pragma once

#include <stdint.h>
#include <stddef.h>

//==============================================================================
// OPCODE 定义（协议 §3）
//==============================================================================
#define ACTIVATOR_OP_HELLO         0x01  // H→D 上位机握手
#define ACTIVATOR_OP_HELLO_ACK     0x81  // D→H 设备回应
#define ACTIVATOR_OP_START         0x02  // H→D 开始监听
#define ACTIVATOR_OP_START_ACK     0x82  // D→H START 回应
#define ACTIVATOR_OP_STOP          0x03  // H→D 停止会话
#define ACTIVATOR_OP_STOP_ACK      0x83  // D→H STOP 回应
#define ACTIVATOR_OP_HEARTBEAT     0x04  // D→H 设备心跳
#define ACTIVATOR_OP_ACTIVATION    0x10  // D→H 激活数据帧
#define ACTIVATOR_OP_ACTIVATION_ACK 0x90 // H→D 上位机判决
#define ACTIVATOR_OP_ACTIVATION_SUCCESS    0x11   // D→H 激活成功针对上位机的 ACK
#define ACTIVATOR_OP_NACK          0x7F // 双向错误帧

//==============================================================================
// ACTIVATION_ACK status 码（协议 §4.9）
//==============================================================================
#define ACTIVATOR_ACK_ACCEPTED       0x00
#define ACTIVATOR_ACK_DUPLICATE      0x01
#define ACTIVATOR_ACK_QUOTA_REACHED  0x02
#define ACTIVATOR_ACK_SERVER_ERROR   0x03
#define ACTIVATOR_ACK_INVALID        0x04

//==============================================================================
// NACK reason 码（协议 §4.10）
//==============================================================================
#define ACTIVATOR_NACK_BAD_CRC      0x01
#define ACTIVATOR_NACK_UNKNOWN_OP   0x02
#define ACTIVATOR_NACK_BAD_PAYLOAD  0x03
#define ACTIVATOR_NACK_NOT_READY    0x04
#define ACTIVATOR_NACK_FRAME_TOO_LONG 0x05

//==============================================================================
// 设备侧状态机（协议 §5.1）
//==============================================================================
typedef enum {
    ACTIVATOR_STATE_IDLE  = 0,
    ACTIVATOR_STATE_READY = 1,
} activator_state_t;

//==============================================================================
// START_ACK status（协议 §4.4）
//==============================================================================
#define ACTIVATOR_START_OK            0x00
#define ACTIVATOR_START_BUSY          0x01
#define ACTIVATOR_START_INVALID_QUOTA  0x02

//==============================================================================
// 公开 API
//==============================================================================

// 初始化协议模块（绑定 UART_QC，创建协议线程，启动心跳定时器）
int activator_proto_init(void);

// 反初始化
int activator_proto_deinit(void);

// 从应用层触发一次 ACTIVATION 帧发送
// deviceId 必填（不可为空），其他字段均可传 NULL 表示不填
// mac: 6字节设备MAC地址（用于pending表记录，ACTIVATION_ACK时回调传回）
// product_id: 产品ID（用于pending表记录，ACTIVATION_ACK时回调传回）
int activator_proto_send_activation(
    const char *device_id,
    const char *sn,
    const char *firmware_version,
    const char *activated_at,
    const char *region,
    const char *remark,
    const uint8_t mac[6],
    uint8_t product_id);

// 获取当前状态（调试用）
activator_state_t activator_proto_get_state(void);

// 获取当前已激活计数
uint32_t activator_proto_get_activated_count(void);

// 发送 ACTIVATION_SUCCESS 帧（slave 确认激活后通知 Host PC）
int activator_proto_send_activation_success(
    const char *device_id,
    const char *sn,
    const char *firmware_version,
    const char *activated_at,
    const char *region,
    const char *remark);

//==============================================================================
// ACTIVATION_ACK(ACCEPTED) 回调
// 当上位机回 ACCEPTED 时，协议层通过此回调通知应用层，以便应用层
// 向 slave 设备发送激活许可（double-encrypt MAC via ESP-NOW）
// deviceId: MAC 字符串，格式 "XX-XX-XX-XX-XX-XX"
// product_id: 产品 ID
//==============================================================================
typedef void (*activator_activation_accepted_cb_t)(const char *device_id, uint8_t product_id);
void activator_proto_set_activation_accepted_cb(activator_activation_accepted_cb_t cb);

//==============================================================================
// ACTIVATION_ACK(DUPLICATE) 回调
// 当上位机回 DUPLICATE 时，协议层通过此回调通知应用层，以便应用层
// 向 slave 设备发送错误通知，slave 收到后停止广播并红灯闪烁
// deviceId: MAC 字符串，格式 "XX-XX-XX-XX-XX-XX"
// product_id: 产品 ID
//==============================================================================
typedef void (*activator_activation_duplicate_cb_t)(const char *device_id, uint8_t product_id);
void activator_proto_set_activation_duplicate_cb(activator_activation_duplicate_cb_t cb);