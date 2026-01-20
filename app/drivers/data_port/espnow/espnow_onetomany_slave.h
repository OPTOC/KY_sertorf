#pragma once

#include "espnow_onetomany.h"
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
} espnow_onetomany_slave_t;

// 初始化函数（仅初始化硬件和协议栈）
void espnow_slave_init(void);

// 反初始化函数（完全清理资源）
void espnow_slave_deinit(void);

// 启动函数（创建任务并开始运行）
void espnow_slave_start(void);

// 停止函数（停止任务并清理）
void espnow_slave_stop(void);

// 获取运行状态
bool espnow_slave_is_running(void);