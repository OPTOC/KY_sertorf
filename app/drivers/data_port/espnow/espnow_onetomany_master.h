#pragma once

#include "espnow_onetomany.h"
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

typedef struct {
    espnow_onetomany_device_t espnow_device;
    slave_info_t s_slaves[MAX_SLAVES];      // 从机数据暂存
    int s_slave_count;                      // 从机数量
    // 线程
    os_thread_t master_task;
    os_thread_t Ordinary_task;
} espnow_onetomany_master_t;


// 初始化函数（仅初始化硬件和协议栈）
void espnow_master_init(void);

// 反初始化函数（完全清理资源）
void espnow_master_deinit(void);

// 启动函数（创建任务并开始运行）
void espnow_master_start(void);

// 停止函数（停止任务并清理）
void espnow_master_stop(void);

// 获取运行状态
bool espnow_master_is_running(void);