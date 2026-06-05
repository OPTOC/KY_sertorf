#pragma once

#include "os/os.h"
#include "sys_log.h"
#include "os/os_common.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

#include "activate_key.h"
#include "../../config/app_config.h"
#include "../led_strip/led_strip.h"
#include "../data_port/espnow/espnow_onetomany_slave.h"
#include "../data_port/espnow/espnow_onetomany_master.h"
#include "../data_port/sb_data_port.h"
#include "../../utils/ky_aes.h"
#include "../../utils/ky_mac.h"
#include "../../utils/crc.h"

// #define ACTIVATE_internal_KEY "coyifsx23fdxzad" // 内部加密KEY
// #define ACTIVATE_external_KEY "qewq15484sdaffx" // 外部加密KEY
#define ESPNOW_BROADCAST_CYCLE_S 1  // 广播周期，单位s
#define ACTIVATE_CACHE_SIZE 5         // 最大缓存MAC+状态包数量

#define APP_ACTIVATE_SEND_TO_APP  2000// 定义后，master在收到slave广播后会将状态发送给APP
//==============================================================================
// 激活状态枚举
//==============================================================================
typedef enum {
    ACTIVATE_STATE_NOT_ACTIVATED  = 0x00,  // 未激活
    ACTIVATE_STATE_ACTIVATED      = 0x01,  // 已激活
    ACTIVATE_STATE_ACTIVATING     = 0x02,  // 正在激活（APP已允许，等待slave确认）
    ACTIVATE_STATE_DUPLICATE_ERR  = 0x03,  // 重复激活错误（主机收到DUPLICATE后通知从机）
} activate_state_t;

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
    uint8_t state;  // 激活状态: 0=未激活, 1=已激活, 2=激活中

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
    uint8_t header;   // 帧头 0xFA
    uint8_t mac[6];
    uint8_t product_id;
    uint8_t state;    // 激活状态: 0=未激活, 1=已激活, 2=激活中
    uint16_t crc;

}activate_master_sendapp_t;

// master 缓存条目结构（用于缓存slave广播的状态）
typedef struct {
    uint8_t mac[6];           // 解密后的真实MAC（发给APP用）
    uint8_t mac_encrypted[6]; // internal_key加密后的MAC（用于后续与master返回的比对）
    uint8_t product_id;
    activate_state_t state;
    uint32_t timestamp;  // 入队时间戳
    bool valid;
    bool activation_sent;       // ACTIVATION 帧已发送给 Host PC
    uint32_t activation_sent_ts; // 发送时的时间戳（用于超时清理）
    bool activation_success_sent; // ACTIVATION_SUCCESS 帧已发送给 Host PC（避免重复）
} activate_cache_entry_t;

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

    bool is_paused;                     // 暂停标志

    // 缓存队列：缓存slave广播的MAC+状态（最多5个）
    activate_cache_entry_t cache[ACTIVATE_CACHE_SIZE];
    uint8_t cache_head;   // 队列头索引（FIFO读位置）
    uint8_t cache_count;   // 当前缓存数量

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