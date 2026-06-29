#pragma once 

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "resend_crc.h"
#include "os/os.h"
#include "os/os_common.h"
#include "console.h"
#include "shell/sh_vset.h"
//  帧数据量
#define RESEND_HEADER_SIZE 2
#define RESEND_CMD_SIZE 1
#define RESEND_SEQ_SIZE 1
#define RESEND_RETRY_CNT_SIZE 1
#define RESEND_LEN_SIZE 2
#define RESEND_DATA_SIZE 1024
#define RESEND_CRC_SIZE 2
#define RESEND_MAX_PAYLOAD (RESEND_HEADER_SIZE + RESEND_CMD_SIZE + RESEND_SEQ_SIZE + RESEND_RETRY_CNT_SIZE + RESEND_LEN_SIZE + RESEND_CRC_SIZE)
#define RESEND_FRAME_SIZE RESEND_HEADER_SIZE + RESEND_CMD_SIZE + RESEND_SEQ_SIZE + RESEND_RETRY_CNT_SIZE + RESEND_LEN_SIZE + RESEND_DATA_SIZE + RESEND_CRC_SIZE
//  帧头
#define RESEND_HEADER_0 0xFD
#define RESEND_HEADER_1 0xFE

#define RESEND_MAX_RETRY_CNT 0
//  待 app_thread 处理的请求命令 FIFO 深度(粘包时一次可解析出多条)
#define RESEND_HANDLE_QUEUE_SIZE 8
//  命令类型
typedef enum
{
    RESEND_CMD_DATA = 0x01,             // 普通数据包
    RESEND_CMD_ACK = 0x02,              // 应答数据包
    RESEND_CMD_PARAM = 0x03,            // 参数设置包
    RESEND_CMD_GET_PARAM = 0x04,        // 获取蓝牙wifi参数包
    RESEND_CMD_SET_PARAM = 0x05,        // 设置蓝牙wifi参数包

    RESEND_CMD_DATA_ACK = 0x06,         // 需要应答的普通数据包

    RESEND_CMD_ERROR_CODE = 0x07,      // 错误代码

    RESEND_CMD_OTA_GET_PARAM = 0x010,   // 获取OTA参数包
    RESEND_CMD_OTA_START = 0x011,       // OTA开始包
    RESEND_CMD_OTA_DATA = 0x012,        // OTA数据包
    RESEND_CMD_OTA_END = 0x013,         // OTA结束包

    RESEND_CMD_GET_MAC = 0x015,         // 获取设备MAC地址包
    

    RESEND_CMD_FC_ISP_GET_PARAM = 0x020,// 获取飞控ISP参数包
    RESEND_CMD_FC_ISP_START = 0x021,    // 飞控ISP开始包
    RESEND_CMD_FC_ISP_DATA = 0x022,     // 飞控ISP数据包
    RESEND_CMD_FC_ISP_END = 0x023,       // 飞控ISP结束包

    RESEND_CMD_FC_USB_ON = 0x030,        // 开启FC连接USB
    RESEND_CMD_STATUS = 0x031,           // 设备状态通知包(模块主动发送)
    RESEND_CMD_GET_CONN_CFG = 0x032,     // 获取连接配置(USB切换模式/解锁关闭射频)
    RESEND_CMD_SET_CONN_CFG = 0x033,     // 设置连接配置(USB切换模式/解锁关闭射频)

    
}resend_cmd_type_e;
//  帧解析状态
typedef enum
{
    RESEND_IDLE = 0,
    RESEND_HDR,
    RESEND_SEQ,
    RESEND_CMD,
    RESEND_RETRY_CNT,
    RESEND_LEN_1,
    RESEND_LEN_2,
    RESEND_DATA,
    RESEND_CRC_1,
    RESEND_CRC_2
}resend_c_state_e;
//  帧状态
typedef struct
{
    resend_c_state_e c_state;        //目前解析数据状态
    uint8_t resend_flag;            //该数据是否是重发数据
    uint8_t ack_flag;               //应答信号标志位
    uint16_t data_offset;           //数据偏移
}resend_status_t;
//  帧
typedef struct 
{
    uint8_t header_0;                           // 帧头
    uint8_t header_1;                           // 帧头
    uint8_t seq;                                // 帧序号
    uint8_t cmd;                                // 命令
    uint8_t retry_cnt;                          // 重发次数
    uint16_t len;                               // 帧长度
    uint8_t payload[RESEND_DATA_SIZE];          // 帧数据
    uint16_t crc;                               // 帧CRC
}resend_frame_t;
// 帧驱动
typedef struct
{
    resend_frame_t rx_frame;                // 接收帧
    resend_frame_t tx_frame;                // 发送帧
    resend_status_t status;                 // 帧状态

    uint8_t handle_flag;                    // 当前正在处理的请求帧命令(0=空闲)
    // 粘包时一次可解析出多条需 app_thread 处理的命令,单个 handle_flag 会被后一条覆盖,
    // 用 FIFO 暂存所有待处理命令,app_thread 每轮出队一条
    uint8_t handle_queue[RESEND_HANDLE_QUEUE_SIZE];
    uint8_t handle_q_head;
    uint8_t handle_q_tail;

    int (*send)(void* data, uint16_t len, int timeout);  // 发送数据
    int (*recv)(void* data, uint16_t len, int timeout);  // 接收数据
    int (*get_length )(void);                               // 获取数据长度
    void (*resend_user_parse)(void *resend_device);
}resend_device_t;

/**
 * @brief 协议初始化
 * 
 * @param resend_device 协议设备句柄
 * @param send 发送函数指针
 * @param recv 接收函数指针
 * @param get_length 获取接收数据长度函数指针
 * @param resend_user_parse 用户数据解析函数指针
 */
void resend_init(resend_device_t *resend_device, int (*send)(void* data, uint16_t len, int timeout), int (*recv)(void* data, uint16_t len, int timeout), int (*get_length )(void), void (*resend_user_parse)(void *resend_device));

/**
 * @brief 设置参数
 * @param resend_device 协议设备句柄
 */
void resend_set(resend_device_t *resend_device);
/**
 * @brief 封包
 * @param resend_device 协议设备句柄
 * @param out 输出缓存
 * @param cmd 命令
 * @param data 数据指针
 * @param len 数据长度
 */
int resend_encode(resend_device_t *resend_device, void *out, uint8_t cmd, void* data, uint16_t len);
/**
 * @brief 解包
 * @param resend_device 协议设备句柄
 * @param c 输入字节
 * @return 解包状态
 */
int resend_decode(resend_device_t *resend_device, uint8_t c);

/**
 * @brief 发送无数据命令
 * @param resend_device 协议设备句柄
 * @param cmd 命令
 * @param timeout 超时时间
 * @return 发送状态
 */
int resend_send_cmd(resend_device_t *resend_device, uint8_t cmd, int timeout);

/**
 * @brief 数据发送
 * @param resend_device 协议设备句柄
 * @param cmd 命令
 * @param data 数据指针
 * @param len 数据长度
 * @param timeout 超时时间
 * @return 发送状态
 */
int resend_send_data(resend_device_t *resend_device, uint8_t cmd, void* data, uint16_t len, int timeout);

/**
 * @brief 数据接收
 * @param resend_device 协议设备句柄
 * @param timeout 超时时间
 * @return 接收字节数
 */
int resend_recv_data(resend_device_t *resend_device, int timeout);

/**
 * @brief 数据解析
 * @param resend_device 协议设备句柄
 * @return 解析状态 0 为成功
 */
int resend_parse_data(resend_device_t *resend_device);

/**
 * @brief 将待 app_thread 处理的请求命令压入 FIFO(粘包时可缓存多条)
 * @param resend_device 协议设备句柄
 * @param cmd 命令
 */
void resend_handle_push(resend_device_t *resend_device, uint8_t cmd);

/**
 * @brief 从 FIFO 取出一条待处理命令
 * @param resend_device 协议设备句柄
 * @return 命令,队列空返回 0
 */
uint8_t resend_handle_pop(resend_device_t *resend_device);


// 设备状态码(模块通过 RESEND_CMD_STATUS 主动通知 APP)
typedef enum
{
    DEVICE_STATUS_IDLE = 0,           // 空闲
    DEVICE_STATUS_DFU_STARTED = 1,    // 进入 DFU 烧录模式
    // 后续可拓展:DEVICE_STATUS_OTA_STARTED, DEVICE_STATUS_FC_ISP_STARTED 等
} device_status_e;

// 设备状态包(4 字节,packed)
typedef struct __attribute__((packed))
{
    uint8_t status;                   // @ref device_status_e
    uint8_t reserved[3];              // 预留,固定 0
} device_status_t;

// 连接配置包(4 字节,packed)
typedef struct __attribute__((packed))
{
    uint8_t mode;                     // @ref usb_switch_mode_e, USB切换模式
    uint8_t rf_armed2close_rf_sw;     // 解锁后自动关闭射频开关, 0:关(默认), 1:开
    uint8_t reserved[2];              // 预留,固定 0
} conn_cfg_pkt_t;

/* 接口函数 */
int resend_send(void* data, uint16_t len, int timeout);
int resend_recv(void* data, uint16_t len, int timeout);
int resend_get_length(void);
void resend_user_parse(void *resend_device);