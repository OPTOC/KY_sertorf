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

//==============================================================================
// APP 传输层抽象
//==============================================================================
// 支持的 APP 通讯协议类型（预留扩展）
typedef enum {
    ACTIVATE_TRANSPORT_UART = 0,  // UART（默认，当前使用）
    ACTIVATE_TRANSPORT_BLE,       // BLE SPP（未来扩展）
    ACTIVATE_TRANSPORT_USB,        // USB CDC（未来扩展）
    ACTIVATE_TRANSPORT_WIFI,      // WiFi TCP/UDP（未来扩展）
} activate_transport_type_t;

// 传输层初始化参数
typedef struct {
    activate_transport_type_t type;  // 使用的传输协议类型
    // 以下字段根据 type 不同而使用：
    // UART: 复用 g_cfg_board->uart_fc 的配置（无需额外参数）
    // BLE:  需要传入 ble_server port 等（后续扩展时填写）
    // USB:  需要传入 usb port 等（后续扩展时填写）
    // WIFI: 需要传入 ip/port 等（后续扩展时填写）
    void *reserved;                  // 预留，暂无需要
} activate_app_transport_config_t;

// 传输层接口函数表
typedef struct {
    // 初始化传输层（port 绑定后调用一次）
    int (*init)(void);
    // 发送数据到 APP（传入原始字节流，长度由 caller 保证）
    int (*send)(const uint8_t *data, uint16_t len);
    // 从传输层接收原始数据（返回实际读取的字节数，0=无数据）
    int (*recv)(uint8_t *buf, uint16_t buf_size, uint32_t wait_ms);
    // 反初始化传输层
    int (*deinit)(void);
} activate_app_transport_vtable_t;

//==============================================================================
// 激活状态枚举
//==============================================================================
typedef enum {
    ACTIVATE_STATE_NOT_ACTIVATED  = 0x00,  // 未激活
    ACTIVATE_STATE_ACTIVATED      = 0x01,  // 已激活
    ACTIVATE_STATE_ACTIVATING     = 0x02,  // 正在激活（APP已允许，等待slave确认）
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
} activate_cache_entry_t;

// APP -> master 的激活命令帧
typedef struct __attribute__((packed))
{
    uint8_t header;   // 帧头 0xFB
    uint8_t mac[6];
    uint8_t product_id;
    uint16_t crc;

} activate_app_cmd_t;

//==============================================================================
// APP 传输层接口（声明，实现在 activate.c）
//==============================================================================
// 获取当前激活的传输层类型（用于日志和调试）
activate_transport_type_t activate_app_transport_get_type(void);

// 发送协议帧到 APP（内部自动选择传输层）
// data: 原始协议帧字节流，len: 帧长度
int activate_app_transport_send(const uint8_t *data, uint16_t len);

// 接收来自 APP 的命令帧并解析
// cmd: 输出参数，解析后的命令结构体
// 返回值: 0=成功解析并填充 cmd，<0=无数据或解析失败
int activate_app_transport_recv_cmd(activate_app_cmd_t *cmd, uint32_t wait_ms);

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

    // APP 通讯传输层 port（当前是 UART，未来可切换为 BLE/USB/WiFi）
    sb_data_port_t* app_transport_port;
    // 当前使用的 APP 传输协议类型（用于日志和切换判断）
    activate_transport_type_t app_transport_type;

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