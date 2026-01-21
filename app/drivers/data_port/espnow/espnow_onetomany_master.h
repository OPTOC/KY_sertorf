#pragma once

#include "espnow_onetomany.h"
#include "drivers/data_port/sb_data_port.h"
#include "os/os_ipc.h"
#include <stdlib.h>
#include <string.h>
#include <stdint.h>


#define MAX_SLAVES 20  // 最多支持的从机数量
#define SLAVE_TIMEOUT_SEC 10  // 从机超时时间（秒）

// 从机信息
typedef struct {
    uint8_t mac_addr[6];
    bool is_active;
    uint32_t last_seen;
} slave_info_t;

/**
 * @brief 数据发送函数类型
 *
 * @param dest_mac 目标 MAC 地址
 * @param msg_type 消息类型
 * @param data 数据内容
 * @param data_len 数据长度
 * @return esp_err_t
 */
typedef esp_err_t (*espnow_send_func_t)(const uint8_t *dest_mac,
                                       espnow_msg_type_t msg_type,
                                       const uint8_t *data,
                                       uint16_t data_len);

/**
 * @brief 数据接收回调函数类型
 *
 * @param mac_addr 发送数据的从机 MAC 地址
 * @param data 接收到的数据（不包含协议头）
 * @param len 数据长度
 * @param user_data 用户自定义数据
 * @param send_func 发送函数指针,可用于向从机发送数据
 * @return int 需要发送给该从机的数据长度，返回0表示不发送
 */
typedef int (*espnow_slave_data_cb_t)(const uint8_t *mac_addr,
                                     const uint8_t *data,
                                     uint16_t len,
                                     void *user_data,
                                     espnow_send_func_t send_func);

typedef struct {
    espnow_onetomany_device_t espnow_device;
    slave_info_t s_slaves[MAX_SLAVES];      // 从机数据暂存
    int s_slave_count;                      // 从机数量
    // 线程
    os_thread_t master_task;
    os_thread_t Ordinary_task;
    // 管道缓冲区
    os_pipe_t pipe_obj;
    // 是否启用管道接收
    bool enable_pipe_receive;
    // 数据接收回调
    espnow_slave_data_cb_t data_callback;
    void *callback_user_data;
} espnow_onetomany_master_t;

// 初始化函数（仅初始化硬件和协议栈）
void espnow_master_init(bool enable_pipe_receive);

// 反初始化函数（完全清理资源）
void espnow_master_deinit(void);

// 启动函数（创建任务并开始运行）
void espnow_master_start(void);

// 停止函数（停止任务并清理）
void espnow_master_stop(void);

// 获取运行状态
bool espnow_master_is_running(void);

// 设置数据接收回调
void espnow_master_set_data_callback(espnow_slave_data_cb_t callback, void *user_data);

// 获取 master 实例指针
espnow_onetomany_master_t* espnow_master_get_instance(void);

// 数据端口接口
sb_data_port_t* espnow_master_bind_port(os_work_t *rx_resume_work);