#pragma once

#include "espnow_onetomany.h"
#include "drivers/data_port/sb_data_port.h"
#include "os/os_ipc.h"
#include <stdlib.h>
#include <string.h>
#include <stdint.h>


#define BroadcastCycle 1000  // 广播周期，单位ms

typedef struct {
    espnow_onetomany_device_t espnow_device;
    // 主机地址
    uint8_t s_master_mac[6];
    // 线程
    os_thread_t slave_task;
    os_thread_t Ordinary_task;
    // 管道缓冲区
    os_pipe_t pipe_obj;
    // 是否启用 Ordinary_task
    bool enable_ordinary_task;
} espnow_onetomany_slave_t;

// 初始化函数（仅初始化硬件和协议栈）
void espnow_slave_init(bool enable_ordinary_task);

// 反初始化函数（完全清理资源）
void espnow_slave_deinit(void);

// 启动函数（创建任务并开始运行）
void espnow_slave_start(void);

// 停止函数（停止任务并清理）
void espnow_slave_stop(void);

// 获取运行状态
bool espnow_slave_is_running(void);

// 获取 slave 实例指针
espnow_onetomany_slave_t* espnow_slave_get_instance(void);

// 数据端口接口
sb_data_port_t* espnow_slave_bind_port(os_work_t *rx_resume_work);