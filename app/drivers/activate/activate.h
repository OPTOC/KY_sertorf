#pragma once

#include "os/os.h"
#include "sys_log.h"
#include "os/os_common.h"
#include "esp_log.h"

#include "activate_key.h"
#include "../../config/app_config.h"
#include "../led_strip/led_strip.h"
#include "../data_port/espnow/espnow_onetomany_slave.h"
#include "../data_port/espnow/espnow_onetomany_master.h"
#include "../data_port/uart/uart_port.h"
#include "../data_port/sb_data_port.h"
#include "../../utils/ky_aes.h"
#include "../../utils/ky_mac.h"
#include "../../utils/crc.h"
// #define ACTIVATE_internal_KEY "coyifsx23fdxzad" // 内部加密KEY
// #define ACTIVATE_external_KEY "qewq15484sdaffx" // 外部加密KEY
#define ESPNOW_BROADCAST_CYCLE_S 1  // 广播周期，单位s

// 产品ID与密钥映射表结构
typedef struct {
    const char *name;        // 产品名称(用于日志)
    uint8_t product_id;      // 产品ID值
    const uint8_t *internal_key;    // 加密密钥指针
    const uint8_t *external_key;    // 解密密钥指针
} product_key_map_t;

// 产品ID字典表结构 
typedef struct {
    const char *id;      // 产品ID字符串
    uint8_t value;       // 对应的返回值
} product_id_map_t;

typedef struct __attribute__((packed))
{
    uint8_t mac[6];
    uint8_t product_id;

}activate_broadcast_data_t;
typedef struct 
{
    os_thread_t factory_slave_thread;         
    // 获取ID 密钥结构体
    product_key_map_t* key_map;
    // efuse MAC 地址
    uint8_t efuse_mac[6];
    uint8_t efuse_mac_encrypt[6];
    uint8_t efuse_mac_decrypt[6];
    
    activate_broadcast_data_t broadcast_data; // 广播数据结构
    
    sb_data_port_t* espnow_slave_port;
}activate_slave_t;


typedef struct __attribute__((packed))
{
    uint8_t header;
    uint8_t mac[6];
    uint8_t product_id;
    uint16_t crc;
}activate_master_sendapp_t;

typedef struct
{
    os_thread_t factory_master_thread;
    // efuse MAC 地址
    uint8_t efuse_mac[6];
    uint8_t efuse_mac_encrypt[6];
    uint8_t efuse_mac_decrypt[6];

    activate_broadcast_data_t broadcast_data;
    
    volatile activate_master_sendapp_t send_app_data;

    sb_data_port_t* espnow_master_port; // 用于主从机通讯
    sb_data_port_t* uart_port;          // 用于与APP通讯
    bool is_paused;                     // 暂停标志
}activate_master_t;

int activate_slave_init(void);

void activate_slave_start(void);

int activate_master_init(void);

void activate_master_start(void);

int activate_master_sotp(void);

int activate_master_deinit(void);

/**
 * @brief 产品ID匹配函数
 * @param product_id 6字节的产品ID数组
 * @return 匹配成功返回对应的值，失败返回0
 */
uint8_t product_id_match(const uint8_t product_id[6]);

int8_t Verify_mac_data();