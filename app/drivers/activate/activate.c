#include "activate.h"
#include "activator_proto.h"
#include "../data_port/uart/uart_port.h"

//设置日志打印类型
#ifdef CONFIG_SYS_LOG_LEVEL
#undef CONFIG_SYS_LOG_LEVEL
#endif
#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF

#ifdef SYS_LOG_DOMAIN
#undef SYS_LOG_DOMAIN
#endif
#define SYS_LOG_DOMAIN "activate"

activate_slave_t activate_slave;
activate_master_t activate_master;

// 缓存队列锁（简单关中断实现，后续可改为mutex）
static portMUX_TYPE s_cache_spinlock = portMUX_INITIALIZER_UNLOCKED;

// 密钥定义 - 方便统一管理和扩展
// 默认密钥
static const uint8_t ACTIVATE_internal_KEY_def[16] = {0xF4, 0x24, 0x2A, 0xBD, 0x58, 0xB7, 0x17, 0x84, 0x18, 0x74, 0x89, 0x43, 0x51, 0x34, 0x56, 0x98};
static const uint8_t ACTIVATE_external_KEY_def[16] = {0x3B, 0x0B, 0x2A, 0xFE, 0x7A, 0xF5, 0xA1, 0x3C, 0x21, 0x64, 0x89, 0x20, 0x04, 0x56, 0x49, 0x81};
// SERTRT密钥
static const uint8_t ACTIVATE_internal_KEY_sertrf[16] = {0x7C, 0x9E, 0x34, 0xF2, 0x8A, 0x5D, 0xC1, 0xB6, 0x4F, 0xE7, 0x92, 0x38, 0x5A, 0x1C, 0x9F, 0x6D};
static const uint8_t ACTIVATE_external_KEY_sertrf[16] = {0x2B, 0x8F, 0x7D, 0x4E, 0xC9, 0xA3, 0x56, 0x1F, 0x8E, 0x42, 0x7A, 0xC5, 0x9D, 0x3E, 0xF1, 0x6B};

// SWC3V0密钥
static const uint8_t ACTIVATE_internal_KEY_swc3v0[16] = {0x4A, 0x6F, 0x9D, 0x2E, 0x7B, 0xC1, 0x58, 0xF3, 0x9E, 0x24, 0x6D, 0x7A, 0x1F, 0x8C, 0x5E, 0x3B};
static const uint8_t ACTIVATE_external_KEY_swc3v0[16] = {0x9D, 0xE3, 0x1F, 0x7A, 0x5C, 0x82, 0x4B, 0x9F, 0x3E, 0x16, 0x7C, 0xA5, 0x2D, 0x94, 0x8F, 0x6C};

// 产品ID与密钥映射字典表 - 添加新产品时只需在此表新增一项即可
static product_key_map_t g_product_key_dict[] = {
    {"SBDEMO",  0x00, ACTIVATE_internal_KEY_def, ACTIVATE_external_KEY_def},  // 外部产品
    {"SERTRF",  0x02, ACTIVATE_internal_KEY_sertrf, ACTIVATE_external_KEY_sertrf}, // 内部产品
    {"EXTESE",  0xc2, ACTIVATE_internal_KEY_def,  ACTIVATE_internal_KEY_def},  // 内部产品
    {"SWC3V0",  0x03, ACTIVATE_internal_KEY_swc3v0, ACTIVATE_external_KEY_swc3v0}, // SWC3V0产品
    /* 在此处添加更多产品密钥映射，例如:
    {"NEWPROD", 0x03, new_product_key, new_product_key},
    */
};

#define PRODUCT_KEY_DICT_SIZE (sizeof(g_product_key_dict) / sizeof(product_key_map_t))
#define MAC_ADDR_SIZE         6
#define BROADCAST_DATA_SIZE   sizeof(activate_broadcast_data_t)

//==============================================================================
// 辅助函数：消耗端口接收缓冲区中的残余数据（用于对齐帧边界）
//==============================================================================
static void port_drain(sb_data_port_t *port)
{
    if (port == NULL) return;
    uint8_t tmp[64];
    while (sb_data_port_get_rx_length(port) > 0) {
        sb_data_port_read(port, tmp, sizeof(tmp), 0);
    }
}

/**
 * @brief 使用指定密钥加密MAC地址
 * @param mac 原始MAC地址
 * @param key 加密密钥，NULL时使用默认密钥
 * @param out 输出加密后的MAC
 * @return 0成功，-1失败
 */
static int encrypt_mac_with_key(const uint8_t mac[MAC_ADDR_SIZE], const uint8_t *key, uint8_t out[MAC_ADDR_SIZE])
{
    if (mac == NULL || out == NULL) {
        return -1;
    }

    if (key != NULL) {
        ky_aes_ctr_encrypt((uint8_t *)mac, MAC_ADDR_SIZE, out, (uint8_t *)key);
    } else {
        ky_aes_ctr_encrypt((uint8_t *)mac, MAC_ADDR_SIZE, out, (uint8_t *)ACTIVATE_internal_KEY_def);
    }
    return 0;
}

/**
 * @brief 初始化master缓存队列
 */
static void activate_cache_init(void)
{
    memset(activate_master.cache, 0, sizeof(activate_master.cache));
    activate_master.cache_head = 0;
    activate_master.cache_count = 0;
}

/**
 * @brief 根据解密后的真实MAC和product_id查找缓存条目
 * @return 找到返回索引(0~ACTIVATE_CACHE_SIZE-1)，未找到返回-1
 */
static int activate_cache_find(const uint8_t *mac, uint8_t product_id)
{
    for (int i = 0; i < ACTIVATE_CACHE_SIZE; i++) {
        if (activate_master.cache[i].valid &&
            activate_master.cache[i].product_id == product_id &&
            memcmp(activate_master.cache[i].mac, mac, 6) == 0) {
            return i;
        }
    }
    return -1;
}

/**
 * @brief 加锁版查找（调用方需在临界区外使用；返回值仅在锁内有效）
 * @note  本函数假设调用者已经持有 s_cache_spinlock
 */
static int activate_cache_find_locked(const uint8_t *mac, uint8_t product_id)
{
    for (int i = 0; i < ACTIVATE_CACHE_SIZE; i++) {
        if (activate_master.cache[i].valid &&
            activate_master.cache[i].product_id == product_id &&
            memcmp(activate_master.cache[i].mac, mac, 6) == 0) {
            return i;
        }
    }
    return -1;
}

static int activate_cache_find_by_mac(const uint8_t *mac)
{
    for (int i = 0; i < ACTIVATE_CACHE_SIZE; i++) {
        if (activate_master.cache[i].valid &&
            memcmp(activate_master.cache[i].mac, mac, 6) == 0) {
            return i;
        }
    }
    return -1;
}

/**
 * @brief 向缓存队列添加条目（FIFO，超出容量则覆盖最老的）
 */
static void activate_cache_add(const uint8_t *mac, uint8_t product_id, activate_state_t state)
{
    portENTER_CRITICAL(&s_cache_spinlock);

    // 先检查是否已存在该MAC+product_id
    int exist_idx = -1;
    for (int i = 0; i < ACTIVATE_CACHE_SIZE; i++) {
        if (activate_master.cache[i].valid &&
            activate_master.cache[i].product_id == product_id &&
            memcmp(activate_master.cache[i].mac, mac, 6) == 0) {
            exist_idx = i;
            break;
        }
    }

    if (exist_idx >= 0) {
        // 已存在，更新状态
        activate_master.cache[exist_idx].state = state;
        activate_master.cache[exist_idx].timestamp = os_get_sys_time();
        portEXIT_CRITICAL(&s_cache_spinlock);
        return;
    }

    // 计算写入位置（覆盖最老的）
    uint8_t write_idx;
    if (activate_master.cache_count >= ACTIVATE_CACHE_SIZE) {
        // 队列已满，覆盖head位置
        write_idx = activate_master.cache_head;
        activate_master.cache_head = (activate_master.cache_head + 1) % ACTIVATE_CACHE_SIZE;
    } else {
        write_idx = (activate_master.cache_head + activate_master.cache_count) % ACTIVATE_CACHE_SIZE;
        activate_master.cache_count++;
    }

    memcpy(activate_master.cache[write_idx].mac, mac, 6);
    activate_master.cache[write_idx].product_id = product_id;
    activate_master.cache[write_idx].state = state;
    activate_master.cache[write_idx].timestamp = os_get_sys_time();
    activate_master.cache[write_idx].valid = true;

    portEXIT_CRITICAL(&s_cache_spinlock);

    SYS_LOG_DBG("Cache add: "MACSTR" product=0x%02X state=%d (count=%d)",
                MAC2STR(mac), product_id, state, activate_master.cache_count);
}

/**
 * @brief 从缓存队列移除条目
 */
static void activate_cache_remove(const uint8_t *mac, uint8_t product_id)
{
    portENTER_CRITICAL(&s_cache_spinlock);

    for (int i = 0; i < ACTIVATE_CACHE_SIZE; i++) {
        if (activate_master.cache[i].valid &&
            activate_master.cache[i].product_id == product_id &&
            memcmp(activate_master.cache[i].mac, mac, 6) == 0) {
            activate_master.cache[i].valid = false;
            activate_master.cache_count--;
            SYS_LOG_DBG("Cache remove: "MACSTR" product=0x%02X (count=%d)",
                        MAC2STR(mac), product_id, activate_master.cache_count);
            break;
        }
    }

    portEXIT_CRITICAL(&s_cache_spinlock);
}

/**
 * @brief 打印缓存队列状态（调试用）
 */
static void activate_cache_dump(void)
{
    portENTER_CRITICAL(&s_cache_spinlock);
    SYS_LOG_DBG("=== Cache dump (count=%d, head=%d) ===", activate_master.cache_count, activate_master.cache_head);
    for (int i = 0; i < ACTIVATE_CACHE_SIZE; i++) {
        if (activate_master.cache[i].valid) {
            SYS_LOG_DBG("  [%d] "MACSTR" product=0x%02X state=%d",
                        i, MAC2STR(activate_master.cache[i].mac),
                        activate_master.cache[i].product_id,
                        activate_master.cache[i].state);
        }
    }
    portEXIT_CRITICAL(&s_cache_spinlock);
}

/**
 * @brief 根据product_id查找密钥映射
 * @param product_id 产品ID值
 * @return 返回找到的密钥映射表项，未找到返回NULL
 */
static product_key_map_t* get_key_map_by_product_id(uint8_t product_id)
{
    for (size_t i = 0; i < PRODUCT_KEY_DICT_SIZE; i++) {
        if (g_product_key_dict[i].product_id == product_id) {
            SYS_LOG_DBG("Product key matched: %s (0x%02X)", g_product_key_dict[i].name, product_id);
            return &g_product_key_dict[i];
        }
    }
    SYS_LOG_WRN("Product key not found for product_id=0x%02X, using default", product_id);
    return NULL;
}

// 产品ID字典表 - 根据实际需求添加或修改
static const product_id_map_t g_product_id_dict[] = {
    {"SERTRF", 0x02},    // Sertorf 产品
    {"SBDEMO", 0x00},    // SB Demo 产品
    {"EXTESE", 0xc2},    // CW Extender 产品
    {"SWC3V0", 0x03},    // SWC3V0 产品
};

#define PRODUCT_ID_DICT_SIZE (sizeof(g_product_id_dict) / sizeof(product_id_map_t))

/**
 * @brief 产品ID匹配函数
 * @param product_id 6字节的产品ID数组
 * @return 匹配成功返回对应的值，失败返回0
 */
uint8_t product_id_match(const uint8_t product_id[6])
{
    if (product_id == NULL) {
        SYS_LOG_WRN("product_id is NULL");
        return 0;
    }

    char id_str[7] = {0};
    memcpy(id_str, product_id, 6);

    for (size_t i = 0; i < PRODUCT_ID_DICT_SIZE; i++) {
        if (strncmp(id_str, g_product_id_dict[i].id, 6) == 0) {
            SYS_LOG_DBG("Product ID matched: %s -> 0x%02X", id_str, g_product_id_dict[i].value);
            return g_product_id_dict[i].value;
        }
    }

    SYS_LOG_WRN("Product ID not matched: %c%c%c%c%c%c",
                id_str[0], id_str[1], id_str[2], id_str[3], id_str[4], id_str[5]);
    return 0;
}
int activate_slave_init(void)
{
    int ret;

    // 获取密钥
    activate_slave.key_map = get_key_map_by_product_id(product_id_match(&g_cfg_app->product_id[0]));

    //获取加密后的efuse MAC 地址
    ret = esp_efuse_mac_get_default_id(activate_slave.efuse_mac);
    if (ret != ESP_OK) {
        SYS_LOG_ERR("Failed to get efuse MAC: %d", ret);
        return -1;
    }

    const uint8_t *key = activate_slave.key_map ? activate_slave.key_map->internal_key : NULL;
    ret = encrypt_mac_with_key(activate_slave.efuse_mac, key, activate_slave.efuse_mac_encrypt);
    if (ret != 0) {
        SYS_LOG_ERR("Failed to encrypt MAC");
        return -1;
    }

    SYS_LOG_DBG("mac: %02X:%02X:%02X:%02X:%02X:%02X\n enmac: %02X:%02X:%02X:%02X:%02X:%02X\n",
                 activate_slave.efuse_mac[0], activate_slave.efuse_mac[1], activate_slave.efuse_mac[2],
                 activate_slave.efuse_mac[3], activate_slave.efuse_mac[4], activate_slave.efuse_mac[5],
                 activate_slave.efuse_mac_encrypt[0], activate_slave.efuse_mac_encrypt[1],
                 activate_slave.efuse_mac_encrypt[2], activate_slave.efuse_mac_encrypt[3],
                 activate_slave.efuse_mac_encrypt[4], activate_slave.efuse_mac_encrypt[5]);

    // 将数据存入到广播数据结构中
    memcpy(activate_slave.broadcast_data.mac, activate_slave.efuse_mac_encrypt, MAC_ADDR_SIZE);
    activate_slave.broadcast_data.product_id = product_id_match(&g_cfg_app->product_id[0]);
    // 若本机已激活，广播数据状态直接设为 ACTIVATED
    activate_slave.broadcast_data.state = g_cfg_app->factory_activation
                                         ? ACTIVATE_STATE_ACTIVATED
                                         : ACTIVATE_STATE_NOT_ACTIVATED;
    // 初始化ESP-NOW从机  开启循环广播加密后的MAC地址 周期是1s
    espnow_slave_init(true);
    espnow_slave_set_broadcast_data((uint8_t *)(&activate_slave.broadcast_data), sizeof(activate_broadcast_data_t), ESPNOW_BROADCAST_CYCLE_S);
    espnow_slave_start();
    // 设置数据接口
    activate_slave.espnow_slave_port = espnow_slave_bind_port(NULL);
    sb_data_port_start(activate_slave.espnow_slave_port);
    // 打开SYS_LOG打印
    app_cfg_set_sys_log(true);

    //RGB灯
    rgb_led_word_start();
    rf_rgb_color_change(0,RGB_COLOR_BLUE);
    rf_rgb_update_cyle(0,1000);
    //activate线程启动
    activate_slave_start();

    return 0;
}

void factory_slave_thread(void *arg)
{
    SYS_LOG_INF("factory_slave_thread start");

    while (activate_slave.espnow_slave_port == NULL) {
        os_thread_sleep(10);
    }

    // 已激活的设备：定期广播 ACTIVATED 状态供 master 感知，不进入接收循环
    if (g_cfg_app->factory_activation) {
        SYS_LOG_INF("Already activated, keep broadcasting ACTIVATED state");
        while (true) {
            os_thread_sleep(1000);
        }
    }

    // 接收数据
    while(true)
    {
        uint32_t data_len = sb_data_port_get_rx_length(activate_slave.espnow_slave_port);
        if (data_len >= sizeof(activate_broadcast_data_t)) {
            activate_broadcast_data_t recv_data;
            int read_len = (data_len < (uint32_t)sizeof(recv_data)) ? data_len : sizeof(recv_data);
            if (sb_data_port_read(activate_slave.espnow_slave_port, (uint8_t *)(&recv_data), read_len, 0) < 0) {
                os_thread_sleep(1);
                continue;
            }
            SYS_LOG_DBG("Recv from master: mac[0]=%02X state=%d product=0x%02X",
                        recv_data.mac[0], recv_data.state, recv_data.product_id);

            // 情况1：master发回的激活许可（state=0），product_id匹配
            if (recv_data.state == ACTIVATE_STATE_NOT_ACTIVATED &&
                recv_data.product_id == activate_slave.broadcast_data.product_id) {
                // Master发来的是：mac = enc_ext_mac（经过双重加密：先internal再external）
                // 用external_key解密 → 得到enc_int_mac
                uint8_t dec_ext_mac[6];
                const uint8_t *external_key = activate_slave.key_map ? activate_slave.key_map->external_key : NULL;
                ky_aes_ctr_decrypt(recv_data.mac, MAC_ADDR_SIZE, dec_ext_mac,
                                   external_key ? external_key : (uint8_t *)ACTIVATE_external_KEY_def);
                // 比对：解密后的 enc_int_mac 是否等于本机广播出去的那个 enc_int_mac
                if (memcmp(dec_ext_mac, activate_slave.broadcast_data.mac, MAC_ADDR_SIZE) == 0) {
                    // 比对成功：激活。存入flash的是enc_int_mac（internal_key加密后的MAC）
                    SYS_LOG_INF("Slave activation approved for this device!");
                    // 存入flash的是enc_int_mac，即用internal_key加密后的本机MAC
                    app_cfg_set_factory_activation_value(true, dec_ext_mac);
                    rf_rgb_color_change(0, RGB_COLOR_YELLOW);
                    rf_rgb_update_cyle(0, 1000);
                    activate_slave.broadcast_data.state = ACTIVATE_STATE_ACTIVATED;
                    // 立即广播一次激活成功状态
                    espnow_slave_set_broadcast_data((uint8_t *)(&activate_slave.broadcast_data),
                                                    sizeof(activate_broadcast_data_t),
                                                    ESPNOW_BROADCAST_CYCLE_S);
                    os_thread_sleep(50); // 等待广播发出

                    os_thread_sleep(6000);
                    espnow_slave_deinit();
                    esp_restart(); // 软复位
                    break;
                }
            }
            // 情况2：收到master广播回来的激活成功确认（state=ACTIVATED），且指向本机
            else if (recv_data.state == ACTIVATE_STATE_ACTIVATED &&
                     recv_data.product_id == activate_slave.broadcast_data.product_id) {
                // 同样用external_key解密比对
                uint8_t dec_ext_mac[6];
                const uint8_t *external_key = activate_slave.key_map ? activate_slave.key_map->external_key : NULL;
                ky_aes_ctr_decrypt(recv_data.mac, MAC_ADDR_SIZE, dec_ext_mac,
                                   external_key ? external_key : (uint8_t *)ACTIVATE_external_KEY_def);
                if (memcmp(dec_ext_mac, activate_slave.broadcast_data.mac, MAC_ADDR_SIZE) == 0) {
                    SYS_LOG_INF("Slave confirmed activated!");
                    app_cfg_set_factory_activation_value(true, dec_ext_mac);
                    rf_rgb_color_change(0, RGB_COLOR_GREEN);
                    rf_rgb_update_cyle(0, 1000);
                    activate_slave.broadcast_data.state = ACTIVATE_STATE_ACTIVATED;
                    espnow_slave_deinit();
                    break;
                }
            }
            // 情况3：收到master广播回来的重复激活错误（state=DUPLICATE_ERR），停止广播并红灯闪烁
            else if (recv_data.state == ACTIVATE_STATE_DUPLICATE_ERR &&
                     recv_data.product_id == activate_slave.broadcast_data.product_id) {
                uint8_t dec_ext_mac[6];
                const uint8_t *external_key = activate_slave.key_map ? activate_slave.key_map->external_key : NULL;
                ky_aes_ctr_decrypt(recv_data.mac, MAC_ADDR_SIZE, dec_ext_mac,
                                   external_key ? external_key : (uint8_t *)ACTIVATE_external_KEY_def);
                if (memcmp(dec_ext_mac, activate_slave.broadcast_data.mac, MAC_ADDR_SIZE) == 0) {
                    SYS_LOG_WRN("Slave received duplicate error! Stopping broadcast, blinking red");
                    // 停止ESP-NOW广播
                    espnow_slave_set_broadcast_data(NULL, 0, 0);
                    // 红灯闪烁（亮1秒灭1秒）
                    rf_rgb_color_change(0, RGB_COLOR_RAD);
                    rf_rgb_update_cyle(0, 1000);
                }
            }
        } else {
            // 数据不完整时丢弃
            port_drain(activate_slave.espnow_slave_port);
        }

        os_thread_sleep(1);
    }
}
void activate_slave_start(void)
{
    os_thread_create(&activate_slave.factory_slave_thread,
                     "factory_slave_thread",
                     factory_slave_thread,
                     NULL,
                     4096,
                     3);
}


void activate_slave_stop(void)
{
    
}


//-----------------------------主机---------------------------------//

// 获取固件版本字符串（从 app_config 读取）
static void get_firmware_version_str(char *buf, size_t buf_size)
{
    // 从 g_cfg_app->product_id 提取产品名作为固件标识
    const char *product = (const char *)g_cfg_app->product_id;
    // 查找 null 终止符
    size_t len = 0;
    while (len < buf_size - 1 && product[len] != '\0') len++;
    snprintf(buf, buf_size, "%.*s", (int)len, product);
}

// 从 product_id 获取产品名称字符串
static const char *get_product_name_str(uint8_t product_id)
{
    const product_key_map_t *km = get_key_map_by_product_id(product_id);
    return km ? km->name : "";
}

// 将 MAC 格式化为 "XX-XX-XX-XX-XX-XX" 字符串
static void mac_to_hex_str(const uint8_t mac[6], char *out, size_t out_size)
{
    snprintf(out, out_size, "%02X-%02X-%02X-%02X-%02X-%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

// 主机函数接受到从机时的回调
// 该回调在espnow_master收到slave数据时被调用
// data: slave广播的payload（已去除ESPNOW协议头）
// len: payload长度
int espnow_slave_data_cb(const uint8_t *mac_addr, const uint8_t *data, uint16_t len, void *user_data, espnow_send_func_t send_func)
{
    (void)mac_addr;
    (void)user_data;
    (void)send_func;

    if (len < sizeof(activate_broadcast_data_t)) {
        SYS_LOG_WRN("Data too short: %d < %d", len, (int)sizeof(activate_broadcast_data_t));
        return -1;
    }

    // 复制广播数据
    activate_broadcast_data_t *bd = (activate_broadcast_data_t *)data;
    const product_key_map_t *key_map = get_key_map_by_product_id(bd->product_id);
    const uint8_t *internal_key = key_map ? key_map->internal_key : ACTIVATE_internal_KEY_def;

    // 用 internal_key 解密 → 得到真实 MAC
    uint8_t real_mac[6];
    ky_aes_ctr_decrypt(bd->mac, MAC_ADDR_SIZE, real_mac, (uint8_t *)internal_key);

    SYS_LOG_INF("Recv from slave "MACSTR": product=0x%02X state=%d",
                MAC2STR(real_mac), bd->product_id, bd->state);

    // 检查协议状态，必须在 READY 才能发送 ACTIVATION
    if (activator_proto_get_state() != ACTIVATOR_STATE_READY) {
        SYS_LOG_WRN("Proto not READY (state=%d), ACTIVATION ignored",
                    activator_proto_get_state());
        return 0;
    }

    if (bd->state == ACTIVATE_STATE_NOT_ACTIVATED) {
        // slave 广播未激活状态 → 发送 ACTIVATION 到 Host PC
        // 先加锁查缓存，检查是否已发送过（避免重复）
        bool need_send = true;
        portENTER_CRITICAL(&s_cache_spinlock);
        int existing_idx = activate_cache_find_locked(real_mac, bd->product_id);
        if (existing_idx >= 0 && activate_master.cache[existing_idx].activation_sent) {
            need_send = false;
        }
        portEXIT_CRITICAL(&s_cache_spinlock);

        if (!need_send) {
            SYS_LOG_DBG("ACTIVATION already sent for "MACSTR", skipping",
                        MAC2STR(real_mac));
            return 0;
        }

        char device_id[18];
        mac_to_hex_str(real_mac, device_id, sizeof(device_id));

        char fw_ver[32];
        get_firmware_version_str(fw_ver, sizeof(fw_ver));

        const char *region = get_product_name_str(bd->product_id);

        int ret = activator_proto_send_activation(
            device_id,       // deviceId = MAC hex string
            NULL,            // sn
            fw_ver,
            NULL,            // activatedAt
            region,
            NULL,            // remark
            real_mac,        // mac for pending table
            bd->product_id);

        if (ret > 0) {
            SYS_LOG_INF("ACTIVATION sent for "MACSTR" deviceId=%s",
                        MAC2STR(real_mac), device_id);
            // 加入缓存（在 cache_add 内部已加锁）
            activate_cache_add(real_mac, bd->product_id, ACTIVATE_STATE_NOT_ACTIVATED);
            // 加锁标记已发送
            portENTER_CRITICAL(&s_cache_spinlock);
            int idx = activate_cache_find_locked(real_mac, bd->product_id);
            if (idx >= 0) {
                activate_master.cache[idx].activation_sent = true;
                activate_master.cache[idx].activation_sent_ts = os_get_sys_time();
            }
            portEXIT_CRITICAL(&s_cache_spinlock);
        } else {
            SYS_LOG_WRN("ACTIVATION send failed for "MACSTR, MAC2STR(real_mac));
        }
    }
    else if (bd->state == ACTIVATE_STATE_ACTIVATED) {
        // slave 广播激活成功状态 → 发送 ACTIVATION_SUCCESS 到 Host PC
        // 注：使用独立 activation_success_sent 标志，不再依赖 activation_sent，
        //     避免 2 秒超时清理把上报机会吞掉
        bool need_send = true;
        portENTER_CRITICAL(&s_cache_spinlock);
        int existing_idx = activate_cache_find_locked(real_mac, bd->product_id);
        if (existing_idx >= 0 && activate_master.cache[existing_idx].activation_success_sent) {
            need_send = false;
        }
        portEXIT_CRITICAL(&s_cache_spinlock);

        if (!need_send) {
            SYS_LOG_DBG("ACTIVATION_SUCCESS already sent for "MACSTR", skipping",
                        MAC2STR(real_mac));
            return 0;
        }

        char device_id[18];
        mac_to_hex_str(real_mac, device_id, sizeof(device_id));

        char fw_ver[32];
        get_firmware_version_str(fw_ver, sizeof(fw_ver));

        int ret = activator_proto_send_activation_success(
            device_id,
            NULL,
            fw_ver,
            NULL,
            NULL,
            NULL);

        if (ret > 0) {
            SYS_LOG_INF("ACTIVATION_SUCCESS sent for "MACSTR, MAC2STR(real_mac));
            // 标记为已上报（不再重发）：补一条记录后加锁更新标志
            activate_cache_add(real_mac, bd->product_id, ACTIVATE_STATE_ACTIVATED);
            portENTER_CRITICAL(&s_cache_spinlock);
            int idx = activate_cache_find_locked(real_mac, bd->product_id);
            if (idx >= 0) {
                activate_master.cache[idx].activation_success_sent = true;
            }
            portEXIT_CRITICAL(&s_cache_spinlock);
        } else {
            SYS_LOG_WRN("ACTIVATION_SUCCESS send failed for "MACSTR, MAC2STR(real_mac));
        }
    }

    return 0;
}

//==============================================================================
// ACTIVATION_ACK(DUPLICATE) 回调实现
// 当 Host PC 回 DUPLICATE 时，通过此回调向 slave 发送错误通知
//==============================================================================
static void activation_duplicate_cb(const char *device_id, uint8_t product_id)
{
    // 解析 device_id "XX-XX-XX-XX-XX-XX" 回 MAC
    uint8_t mac[6];
    unsigned int m0, m1, m2, m3, m4, m5;
    if (sscanf(device_id, "%02X-%02X-%02X-%02X-%02X-%02X",
               &m0, &m1, &m2, &m3, &m4, &m5) != 6) {
        SYS_LOG_ERR("Failed to parse device_id: %s", device_id);
        return;
    }
    mac[0] = (uint8_t)m0; mac[1] = (uint8_t)m1; mac[2] = (uint8_t)m2;
    mac[3] = (uint8_t)m3; mac[4] = (uint8_t)m4; mac[5] = (uint8_t)m5;

    // 查找缓存
    int idx = activate_cache_find(mac, product_id);
    if (idx < 0) {
        idx = activate_cache_find_by_mac(mac);
        if (idx < 0) {
            SYS_LOG_WRN("Cache miss for DUPLICATE deviceId=%s product=0x%02X",
                        device_id, product_id);
            return;
        }
    }

    SYS_LOG_INF("DUPLICATE -> sending error to slave product=0x%02X", product_id);

    // 双重加密 MAC 并发送给 slave（state=ACTIVATE_STATE_DUPLICATE_ERR）
    const product_key_map_t *key_map = get_key_map_by_product_id(product_id);
    const uint8_t *internal_key = key_map ? key_map->internal_key : ACTIVATE_internal_KEY_def;
    const uint8_t *external_key = key_map ? key_map->external_key : ACTIVATE_external_KEY_def;

    uint8_t enc_int_mac[6];
    uint8_t enc_ext_mac[6];
    ky_aes_ctr_encrypt(mac, MAC_ADDR_SIZE, enc_int_mac, (uint8_t *)internal_key);
    ky_aes_ctr_encrypt(enc_int_mac, MAC_ADDR_SIZE, enc_ext_mac, (uint8_t *)external_key);

    activate_broadcast_data_t to_slave;
    memcpy(to_slave.mac, enc_ext_mac, 6);
    to_slave.product_id = product_id;
    to_slave.state = ACTIVATE_STATE_DUPLICATE_ERR;

    sb_data_port_write(activate_master.espnow_master_port,
                       (uint8_t *)&to_slave, sizeof(to_slave), 0);

    // 更新状态
    activate_master.cache[idx].state = ACTIVATE_STATE_DUPLICATE_ERR;
    activate_master.cache[idx].timestamp = os_get_sys_time();

    SYS_LOG_INF("Duplicate error sent to slave: "MACSTR" product=0x%02X",
                MAC2STR(mac), product_id);
}

//==============================================================================
// ACTIVATION_ACK(ACCEPTED) 回调实现
// 当 Host PC 回 ACCEPTED 时，通过此回调向 slave 发送激活许可
//==============================================================================
static void activation_accepted_cb(const char *device_id, uint8_t product_id)
{
    // 解析 device_id "XX-XX-XX-XX-XX-XX" 回 MAC
    uint8_t mac[6];
    unsigned int m0, m1, m2, m3, m4, m5;
    if (sscanf(device_id, "%02X-%02X-%02X-%02X-%02X-%02X",
               &m0, &m1, &m2, &m3, &m4, &m5) != 6) {
        SYS_LOG_ERR("Failed to parse device_id: %s", device_id);
        return;
    }
    mac[0] = (uint8_t)m0; mac[1] = (uint8_t)m1; mac[2] = (uint8_t)m2;
    mac[3] = (uint8_t)m3; mac[4] = (uint8_t)m4; mac[5] = (uint8_t)m5;

    // 查找缓存
    int idx = activate_cache_find(mac, product_id);
    if (idx < 0) {
        SYS_LOG_WRN("Cache miss for ACTIVATION_ACK deviceId=%s product=0x%02X",
                    device_id, product_id);
        return;
    }

    SYS_LOG_INF("ACTIVATION_ACK ACCEPTED -> sending permit to slave product=0x%02X",
                product_id);

    // 更新状态为 ACTIVATING
    activate_master.cache[idx].state = ACTIVATE_STATE_ACTIVATING;
    activate_master.cache[idx].timestamp = os_get_sys_time();

    // 双重加密 MAC 并发送给 slave
    const product_key_map_t *key_map = get_key_map_by_product_id(product_id);
    const uint8_t *internal_key = key_map ? key_map->internal_key : ACTIVATE_internal_KEY_def;
    const uint8_t *external_key = key_map ? key_map->external_key : ACTIVATE_external_KEY_def;

    uint8_t enc_int_mac[6];
    uint8_t enc_ext_mac[6];
    ky_aes_ctr_encrypt(mac, MAC_ADDR_SIZE, enc_int_mac, (uint8_t *)internal_key);
    ky_aes_ctr_encrypt(enc_int_mac, MAC_ADDR_SIZE, enc_ext_mac, (uint8_t *)external_key);

    activate_broadcast_data_t to_slave;
    memcpy(to_slave.mac, enc_ext_mac, 6);
    to_slave.product_id = product_id;
    to_slave.state = ACTIVATE_STATE_NOT_ACTIVATED;  // 0 = 激活许可标记

    sb_data_port_write(activate_master.espnow_master_port,
                       (uint8_t *)&to_slave, sizeof(to_slave), 0);

    SYS_LOG_INF("Activation permit sent to slave: "MACSTR" product=0x%02X",
                MAC2STR(mac), product_id);
}

int activate_master_init(void)
{
    // 初始化缓存队列
    activate_cache_init();

    // 初始化ESP-NOW主机 负责接收从机加密后的MAC数据 并重新加密一次后发送回去
    espnow_master_init(false);
    espnow_master_set_data_callback(espnow_slave_data_cb, NULL); // 设置回调
    espnow_master_start();
    // 设置数据接口
    activate_master.espnow_master_port = espnow_master_bind_port(NULL);
    sb_data_port_start(activate_master.espnow_master_port);
    // RGB灯
    rgb_led_word_start();
    rf_rgb_color_change(0,RGB_COLOR_GREEN);
    rf_rgb_update_cyle(0,1000);

    activate_master_start();

    // 初始化按键
    activate_key_init();

    // 初始化新激活协议（UART_QC），用于与 Host PC 通讯
    int ret = activator_proto_init();
    if (ret != 0) {
        SYS_LOG_ERR("activator_proto_init failed: %d", ret);
    }

    // 注册 ACTIVATION_ACK ACCEPTED 回调
    activator_proto_set_activation_accepted_cb(activation_accepted_cb);

    // 注册 ACTIVATION_ACK DUPLICATE 回调
    activator_proto_set_activation_duplicate_cb(activation_duplicate_cb);

    return 0;
}
int activate_master_sotp(void)
{
    SYS_LOG_INF("Pausing activate master for SOTP operation...\n");

    // 设置暂停标志
    activate_master.is_paused = true;

    // TODO: 在这里添加SOTP相关的操作
    // 例如：等待从APP接收SOTP数据、处理数据等

    SYS_LOG_INF("Activate master paused\n");

    return 0;
}
int activate_master_deinit(void)
{
    SYS_LOG_INF("Deinitializing activate master...\n");

    // 1. 停止工厂主机线程
    activate_master.is_paused = true;

    // 2. 反初始化激活协议
    activator_proto_deinit();

    // 3. 停止ESP-NOW主机
    espnow_master_stop();
    espnow_master_deinit();
    SYS_LOG_INF("ESP-NOW master deinitialized\n");

    // 4. 停止并清理ESP-NOW主机端口
    if (activate_master.espnow_master_port != NULL) {
        sb_data_port_stop(activate_master.espnow_master_port);
        activate_master.espnow_master_port = NULL;
        SYS_LOG_INF("ESP-NOW master port stopped\n");
    }

    // 5. 清空activate_master结构体
    memset(&activate_master, 0, sizeof(activate_master_t));

    SYS_LOG_INF("Activate master deinitialized successfully\n");

    return 0;
}
void factory_master_thread(void *arg)
{
    (void)arg;
    SYS_LOG_INF("factory_master_thread start");

    // 等待 ESP-NOW master port 就绪
    while (activate_master.espnow_master_port == NULL) {
        os_thread_sleep(10);
    }

    // 主循环：定期清理过期缓存条目
    // ACTIVATION 已发送但 APP_ACTIVATE_SEND_TO_APP S 内未收到 ACTIVATED 的条目，标记为可重发
    // 注意：临界区内禁止调用 printf/SYS_LOG（会死锁），只做状态标记
    while (true) {
        if (activate_master.is_paused) {
            os_thread_sleep(100);
            continue;
        }

        uint32_t now = os_get_sys_time();
        portENTER_CRITICAL(&s_cache_spinlock);
        for (int i = 0; i < ACTIVATE_CACHE_SIZE; i++) {
            if (activate_master.cache[i].valid &&
                activate_master.cache[i].activation_sent) {
                uint32_t elapsed = (now >= activate_master.cache[i].activation_sent_ts)
                    ? (now - activate_master.cache[i].activation_sent_ts)
                    : (0xFFFFFFFFU - activate_master.cache[i].activation_sent_ts + now);
                if (elapsed > APP_ACTIVATE_SEND_TO_APP) {
                    // 超时：标记为可重发（下次 slave 广播时重新发 ACTIVATION）
                    // 注意：此处不能调用 SYS_LOG，会死锁
                    activate_master.cache[i].activation_sent = false;
                }
            }
        }
        portEXIT_CRITICAL(&s_cache_spinlock);

        os_thread_sleep(1000);  // 每秒检查一次
    }
}
void activate_master_start(void)
{
    os_thread_create(&activate_master.factory_master_thread,
                     "factory_master_thread",
                     factory_master_thread,
                     NULL,
                     4096,
                     3);
}




int8_t Verify_mac_data()
{
    const product_key_map_t *key_map;
    uint8_t efuse_mac[MAC_ADDR_SIZE], factory_activation_mac[MAC_ADDR_SIZE];
    esp_err_t ret;

    // 获取密钥
    key_map = get_key_map_by_product_id(product_id_match(&g_cfg_app->product_id[0]));

    //获取加密后的efuse MAC 地址
    ret = esp_efuse_mac_get_default_id(efuse_mac);
    if (ret != ESP_OK) {
        printf("Failed to get efuse MAC: %d\n", ret);
        return -1;
    }

    const uint8_t *key = key_map ? key_map->internal_key : NULL;
    if (encrypt_mac_with_key(efuse_mac, key, factory_activation_mac) != 0) {
        printf("Failed to encrypt MAC\n");
        return -1;
    }

    printf("flag %d efuse mac: %02X:%02X:%02X:%02X:%02X:%02X\n",
           g_cfg_app->factory_activation, efuse_mac[0], efuse_mac[1], efuse_mac[2],
           efuse_mac[3], efuse_mac[4], efuse_mac[5]);
    printf("factory activation mac: %02X:%02X:%02X:%02X:%02X:%02X\n",
           g_cfg_app->factory_activation_mac[0], g_cfg_app->factory_activation_mac[1],
           g_cfg_app->factory_activation_mac[2], g_cfg_app->factory_activation_mac[3],
           g_cfg_app->factory_activation_mac[4], g_cfg_app->factory_activation_mac[5]);

    if(g_cfg_app->factory_activation == true &&
       memcmp(factory_activation_mac, g_cfg_app->factory_activation_mac, MAC_ADDR_SIZE) == 0)
    {
        printf("factory_activation success \n");
        return 0;
    } else {

        printf("factory_activation failed %d  %d \n",g_cfg_app->factory_activation, memcmp(factory_activation_mac, g_cfg_app->factory_activation_mac, MAC_ADDR_SIZE));
    }
    return -1;
}