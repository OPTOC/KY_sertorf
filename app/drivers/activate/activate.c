#include "activate.h"
#include "../data_port/uart/uart_port.h"

//设置日志打印类型
#ifdef CONFIG_SYS_LOG_LEVEL
#undef CONFIG_SYS_LOG_LEVEL
#endif
#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_DBG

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
    {"EXTESE",  0x02, ACTIVATE_internal_KEY_def,  ACTIVATE_internal_KEY_def},  // 内部产品
    {"SWC3V0",  0x03, ACTIVATE_internal_KEY_swc3v0, ACTIVATE_external_KEY_swc3v0}, // SWC3V0产品
    /* 在此处添加更多产品密钥映射，例如:
    {"NEWPROD", 0x03, new_product_key, new_product_key},
    */
};

#define PRODUCT_KEY_DICT_SIZE (sizeof(g_product_key_dict) / sizeof(product_key_map_t))
#define MAC_ADDR_SIZE         6
#define BROADCAST_DATA_SIZE   sizeof(activate_broadcast_data_t)

//==============================================================================
// APP 传输层抽象实现
// 当前默认使用 UART，协议层与传输层解耦
// 添加新协议时只需在对应位置补充函数实现并注册到 vtable
//==============================================================================

// 当前使用的传输层 port（统一管理，不再区分 UART/BLE/USB）
static sb_data_port_t *s_app_port = NULL;

// 当前传输协议类型
static activate_transport_type_t s_transport_type = ACTIVATE_TRANSPORT_UART;

// 端口耗尽（清空接收缓冲）
static void port_drain(sb_data_port_t *port);

// 当前激活的传输层类型
activate_transport_type_t activate_app_transport_get_type(void)
{
    return s_transport_type;
}

//----------------------------------------------------------------------------
// UART 传输层实现（当前默认）
//----------------------------------------------------------------------------
static int _transport_uart_init(void)
{
    // 已在 activate_master_init 中通过 sb_uart_port_bind 绑定了 port
    // 这里只做状态检查
    if (s_app_port == NULL) {
        // 延迟绑定：首次调用时从 g_cfg_board 读取配置并创建 UART port
        s_app_port = sb_uart_port_bind(
            g_cfg_board->uart_fc.id,
            g_cfg_board->uart_fc.br,
            g_cfg_board->uart_fc.pin_txd.pin,
            g_cfg_board->uart_fc.pin_rxd.pin,
            g_cfg_board->uart_fc.irq_prior,
            2048,
            0,
            NULL);
        if (s_app_port == NULL) {
            SYS_LOG_ERR("UART port bind failed");
            return -1;
        }
        sb_data_port_start(s_app_port);
    }
    return 0;
}

static int _transport_uart_send(const uint8_t *data, uint16_t len)
{
    if (s_app_port == NULL) return -1;
    return sb_data_port_write(s_app_port, data, len, 0);
}

static int _transport_uart_recv(uint8_t *buf, uint16_t buf_size, uint32_t wait_ms)
{
    if (s_app_port == NULL) return -1;
    // 先消耗残余数据帧头不对齐的数据
    port_drain(s_app_port);

    uint32_t deadline = os_get_sys_time() + wait_ms;
    while (os_get_sys_time() < deadline) {
        uint32_t available = sb_data_port_get_rx_length(s_app_port);
        if (available >= sizeof(activate_app_cmd_t)) {
            int read_len = (available < buf_size) ? available : buf_size;
            return sb_data_port_read(s_app_port, buf, read_len, 0);
        }
        os_thread_sleep(1);
    }
    return 0; // 无数据
}

static int _transport_uart_deinit(void)
{
    if (s_app_port != NULL) {
        sb_data_port_stop(s_app_port);
        s_app_port = NULL;
    }
    return 0;
}

//----------------------------------------------------------------------------
// BLE SPP 传输层实现（预留扩展）
// 未来在此处补充 BLE 实现：
//   1. 初始化 ble_server_port_bind_cmd / ble_server_port_bind_val
//   2. 通过 ble_server 的 notify 通道发送数据
//   3. 通过 ble_server 的 cmd 通道接收 APP 命令
//----------------------------------------------------------------------------
#if 0  // 设置为 1 启用 BLE 传输层
static int _transport_ble_init(void)
{
    // TODO: 初始化 BLE server port
    // 示例:
    // sb_ble_server_port_init(&(ble_server_init_t){
    //     .device_name = "ACTIVATE_MASTER",
    //     .manufacturer_data = NULL,
    //     .connect_cb = NULL,
    // });
    // s_app_port = ble_server_port_bind_cmd(2048, NULL);
    // s_transport_type = ACTIVATE_TRANSPORT_BLE;
    return -1; // 暂未实现
}

static int _transport_ble_send(const uint8_t *data, uint16_t len)
{
    // TODO: 通过 ble_server 的 notify 通道发送
    return -1;
}

static int _transport_ble_recv(uint8_t *buf, uint16_t buf_size, uint32_t wait_ms)
{
    // TODO: 通过 ble_server 的 cmd 通道接收
    return -1;
}

static int _transport_ble_deinit(void)
{
    // TODO: 清理 BLE port
    return 0;
}
#endif

//----------------------------------------------------------------------------
// USB CDC 传输层实现（预留扩展）
// 未来在此处补充 USB 实现：
//   1. 初始化 USB CDC port
//   2. 通过 USB 发送/接收数据
//----------------------------------------------------------------------------
#if 0  // 设置为 1 启用 USB 传输层
static int _transport_usb_init(void)
{
    // TODO: 初始化 USB CDC port
    // 示例:
    // s_app_port = sb_usb_cdc_port_bind(2048, NULL);
    // s_transport_type = ACTIVATE_TRANSPORT_USB;
    return -1;
}

static int _transport_usb_send(const uint8_t *data, uint16_t len)
{
    // TODO: 通过 USB 发送
    return -1;
}

static int _transport_usb_recv(uint8_t *buf, uint16_t buf_size, uint32_t wait_ms)
{
    // TODO: 通过 USB 接收
    return -1;
}

static int _transport_usb_deinit(void)
{
    // TODO: 清理 USB port
    return 0;
}
#endif

//----------------------------------------------------------------------------
// WiFi TCP/UDP 传输层实现（预留扩展）
// 未来在此处补充 WiFi 实现：
//   1. 初始化 WiFi socket server
//   2. 通过 TCP/UDP 发送/接收数据
//----------------------------------------------------------------------------
#if 0  // 设置为 1 启用 WiFi 传输层
static int _transport_wifi_init(void)
{
    // TODO: 初始化 WiFi socket server
    // 示例:
    // s_app_port = sb_wifi_socket_server_bind(8080, 2048, NULL);
    // s_transport_type = ACTIVATE_TRANSPORT_WIFI;
    return -1;
}

static int _transport_wifi_send(const uint8_t *data, uint16_t len)
{
    // TODO: 通过 WiFi socket 发送
    return -1;
}

static int _transport_wifi_recv(uint8_t *buf, uint16_t buf_size, uint32_t wait_ms)
{
    // TODO: 通过 WiFi socket 接收
    return -1;
}

static int _transport_wifi_deinit(void)
{
    // TODO: 清理 WiFi socket
    return 0;
}
#endif

//----------------------------------------------------------------------------
// 传输层函数表（当前使用 UART）
// 如需切换协议，将下方指针替换为对应实现的函数即可
//----------------------------------------------------------------------------
static activate_app_transport_vtable_t const s_transport_vtable = {
    .init  = _transport_uart_init,
    .send  = _transport_uart_send,
    .recv  = _transport_uart_recv,
    .deinit = _transport_uart_deinit,
};

// 发送协议帧到 APP（内部自动选择传输层）
int activate_app_transport_send(const uint8_t *data, uint16_t len)
{
    if (s_transport_vtable.send == NULL) return -1;
    return s_transport_vtable.send(data, len);
}

// 接收来自 APP 的命令帧并解析（带协议解析）
// 协议帧格式: header(0xFB) + mac(6) + product_id(1) + crc(2) = 10字节
// CRC 校验范围: mac(6) + product_id(1) = 7字节
int activate_app_transport_recv_cmd(activate_app_cmd_t *cmd, uint32_t wait_ms)
{
    if (cmd == NULL || s_transport_vtable.recv == NULL) return -1;

    // 使用固定帧长避免 sizeof 在 incomplete type 上的编译警告
    static uint8_t s_recv_buf[20];
    static uint16_t s_recv_len = 0;
    const uint16_t kFrameSize = 10;  // 帧长: 1+6+1+2

    // 通过传输层读取原始数据
    int n = s_transport_vtable.recv(s_recv_buf + s_recv_len,
                                     sizeof(s_recv_buf) - s_recv_len,
                                     wait_ms > 0 ? wait_ms : 10);
    if (n > 0) {
        s_recv_len += n;
    }

    if (s_recv_len < kFrameSize) {
        return -1;
    }

    // 尝试找到一帧完整数据（header = 0xFB）
    for (uint16_t i = 0; i + kFrameSize <= s_recv_len; i++) {
        if (s_recv_buf[i] != 0xFB) continue;

        activate_app_cmd_t *p = (activate_app_cmd_t *)&s_recv_buf[i];
        uint16_t crc_expected = ky_crc_calculate((uint8_t *)&p->mac, 7);  // mac(6)+product_id(1)
        if (p->crc == crc_expected) {
            memcpy(cmd, p, kFrameSize);
            uint16_t consumed = i + kFrameSize;
            s_recv_len -= consumed;
            if (s_recv_len > 0) {
                memmove(s_recv_buf, &s_recv_buf[consumed], s_recv_len);
            }
            return 0;
        }
    }

    if (s_recv_len >= sizeof(s_recv_buf)) {
        s_recv_len = 0;
        SYS_LOG_WRN("recv buffer overflow, dropping data");
    }

    return -1;
}

//----------------------------------------------------------------------------
// 辅助函数：消耗端口接收缓冲区中的残余数据（用于对齐帧边界）
//----------------------------------------------------------------------------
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
    {"EXTESE", 0x02},    // CW Extender 产品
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
    activate_slave.broadcast_data.state = ACTIVATE_STATE_NOT_ACTIVATED; // 默认未激活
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
    uint8_t prev_state = ACTIVATE_STATE_NOT_ACTIVATED;

    while (activate_slave.espnow_slave_port == NULL) {
        os_thread_sleep(10);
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
                    prev_state = ACTIVATE_STATE_ACTIVATED;
                    activate_slave.broadcast_data.state = ACTIVATE_STATE_ACTIVATED;
                    // 立即广播一次激活成功状态
                    espnow_slave_set_broadcast_data((uint8_t *)(&activate_slave.broadcast_data),
                                                    sizeof(activate_broadcast_data_t),
                                                    ESPNOW_BROADCAST_CYCLE_S);
                    os_thread_sleep(50); // 等待广播发出
                    espnow_slave_deinit();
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
                    rf_rgb_color_change(0, RGB_COLOR_YELLOW);
                    rf_rgb_update_cyle(0, 1000);
                    activate_slave.broadcast_data.state = ACTIVATE_STATE_ACTIVATED;
                    espnow_slave_deinit();
                    break;
                }
            }
        } else {
            // 数据不完整时丢弃
            port_drain(activate_slave.espnow_slave_port);
        }

        // 如果状态已激活（boot阶段之前已激活），继续广播激活状态后退出
        if (g_cfg_app->factory_activation && prev_state == ACTIVATE_STATE_NOT_ACTIVATED) {
            prev_state = ACTIVATE_STATE_ACTIVATED;
            activate_slave.broadcast_data.state = ACTIVATE_STATE_ACTIVATED;
            // 激活成功后继续广播一次，然后退出
            espnow_slave_set_broadcast_data((uint8_t *)(&activate_slave.broadcast_data),
                                            sizeof(activate_broadcast_data_t),
                                            ESPNOW_BROADCAST_CYCLE_S);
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

// 主机函数接受到从机时的回调
// 该回调在espnow_master收到slave数据时被调用
// data: slave广播的payload（已去除ESPNOW协议头）
// len: payload长度
int espnow_slave_data_cb(const uint8_t *mac_addr, const uint8_t *data, uint16_t len, void *user_data, espnow_send_func_t send_func)
{
    if (len < sizeof(activate_broadcast_data_t)) {
        SYS_LOG_WRN("Data too short: %d < %d", len, (int)sizeof(activate_broadcast_data_t));
        return -1;
    }

    // 复制广播数据
    activate_broadcast_data_t *bd = (activate_broadcast_data_t *)data;
    const product_key_map_t *key_map = get_key_map_by_product_id(bd->product_id);
    const uint8_t *internal_key = key_map ? key_map->internal_key : ACTIVATE_internal_KEY_def;
    const uint8_t *external_key = key_map ? key_map->external_key : ACTIVATE_external_KEY_def;

    // // Slave用internal_key加密，我们收到的是enc_int_mac
    // // 第一步：用external_key解密（解开外层壳）→ 得到enc_int_mac
    // uint8_t dec_ext_mac[6];
    // ky_aes_ctr_decrypt(bd->mac, MAC_ADDR_SIZE, dec_ext_mac, (uint8_t *)external_key);

    // 第一步：用internal_key解密 → 得到真实MAC
    uint8_t real_mac[6];
    ky_aes_ctr_decrypt(bd->mac, MAC_ADDR_SIZE, real_mac, (uint8_t *)internal_key);

    SYS_LOG_INF("Recv from slave "MACSTR": mac="MACSTR" product=0x%02X state=%d",
                MAC2STR(mac_addr), MAC2STR(real_mac), bd->product_id, bd->state);
    for (size_t i = 0; i < 6; i++)
    {
        printf("%02X ", (real_mac[i]));
    }
    printf("\n");

    // 将slave状态加入缓存队列
    activate_cache_add(real_mac, bd->product_id, (activate_state_t)bd->state);
 
    // *************构造发给APP的数据   也就是基础协议  ， （如果华哥自定义协议，则修改这里）
    activate_master_sendapp_t app_pkt;
    app_pkt.header = 0xFA;
    memcpy(app_pkt.mac, real_mac, 6);
    app_pkt.product_id = bd->product_id;
    app_pkt.state = bd->state;
    app_pkt.crc = ky_crc_calculate((uint8_t *)&app_pkt.mac,
                                    sizeof(activate_master_sendapp_t) - 3);

    // 通过传输层发送给 APP（当前 UART，可切换为 BLE/USB/WiFi）
    activate_app_transport_send((uint8_t *)&app_pkt, sizeof(app_pkt));

    // 将解密后的MAC用external_key重新加密，发回给slave
    // 重要：这里不发回数据！只上报APP。让APP决定是否激活。
    // Master只在APP批准后（factory_master_thread中）才发激活许可给slave
    // 否则slave收到回复会误以为激活许可，导致绕过APP直接激活
    // send_func(mac_addr, ESPNOW_MSG_TYPE_DATA, (uint8_t *)&reply, sizeof(reply));

    return 0;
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

    // 创建串口，用于将数据发送给APP
    // TODO: 切换传输协议时，只需修改这里使用的传输层初始化函数
    // 例如 BLE: s_transport_vtable.init = _transport_ble_init;
    activate_master.app_transport_type = ACTIVATE_TRANSPORT_UART;
    activate_master.app_transport_port = sb_uart_port_bind(
        g_cfg_board->uart_fc.id,
        g_cfg_board->uart_fc.br,
        g_cfg_board->uart_fc.pin_txd.pin,
        g_cfg_board->uart_fc.pin_rxd.pin,
        g_cfg_board->uart_fc.irq_prior,
        2048,
        0,
        NULL);
    if (activate_master.app_transport_port == NULL) {
        SYS_LOG_WRN("APP transport port bind error");
    }
    sb_data_port_start(activate_master.app_transport_port);
    s_app_port = activate_master.app_transport_port;

    activate_master_start();

    // 初始化按键
    activate_key_init();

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
    // 注意: 由于线程是无限循环，需要通过标志或其他机制来停止它
    // 这里我们设置暂停标志，然后等待线程退出
    activate_master.is_paused = true;

    // 2. 停止ESP-NOW主机
    espnow_master_stop();
    espnow_master_deinit();
    SYS_LOG_INF("ESP-NOW master deinitialized\n");

    // 3. 停止并清理 APP 传输层端口（当前 UART，可切换为 BLE/USB/WiFi）
    if (activate_master.app_transport_port != NULL) {
        sb_data_port_stop(activate_master.app_transport_port);
        activate_master.app_transport_port = NULL;
        s_app_port = NULL;
        SYS_LOG_INF("APP transport port stopped\n");
    }

    // 4. 停止并清理ESP-NOW主机端口
    if (activate_master.espnow_master_port != NULL) {
        sb_data_port_stop(activate_master.espnow_master_port);
        activate_master.espnow_master_port = NULL;
        SYS_LOG_INF("ESP-NOW master port stopped\n");
    }
    
    // 6. 清空activate_master结构体
    memset(&activate_master, 0, sizeof(activate_master_t));

    SYS_LOG_INF("Activate master deinitialized successfully\n");

    return 0;
}
void factory_master_thread(void *arg)
{
    SYS_LOG_INF("factory_master_thread start");

    while (s_app_port == NULL) {
        os_thread_sleep(10);
    }

    while (true)
    {
        // 检查暂停标志
        if (activate_master.is_paused) {
            os_thread_sleep(100);
            continue;
        }
        // ************这部分是APP协议解析可以自定义*********
        // 协议帧格式: header(0xFB) + mac(6) + product_id(1) + crc(2) = 10字节
        // CRC 校验范围: mac + product_id 共 7 字节
        // 如果华哥自定义协议，则修改 activate_app_transport_recv_cmd() 中的解析逻辑
        // **************

     // 从 APP 传输层读取激活命令（已自动完成帧解析和 CRC 校验）
        activate_app_cmd_t cmd;
        int ret = activate_app_transport_recv_cmd(&cmd, 10);
        if (ret < 0) {
            // 无数据，稍后再试
            os_thread_sleep(1);
            continue;
        }
        
        SYS_LOG_INF("APP activate cmd: "MACSTR" product=0x%02X",
                    MAC2STR(cmd.mac), cmd.product_id);

        // 在缓存中查找对应的slave
        int cache_idx = activate_cache_find(cmd.mac, cmd.product_id);
        if (cache_idx < 0) {
            // 未找到对应MAC，发送错误码给APP
            // （如果华哥自定义协议，则修改这里）
            SYS_LOG_WRN("Cache miss for "MACSTR" product=0x%02X",
                        MAC2STR(cmd.mac), cmd.product_id);
            activate_master_sendapp_t err_pkt;
            err_pkt.header = 0xFA;
            memcpy(err_pkt.mac, cmd.mac, 6);
            err_pkt.product_id = cmd.product_id;
            err_pkt.state = 0xFF; // 错误码：未在缓存中找到
            err_pkt.crc = ky_crc_calculate((uint8_t *)&err_pkt.mac,
                                           sizeof(err_pkt) - 3);
            activate_app_transport_send((uint8_t *)&err_pkt, sizeof(err_pkt));
            continue;
        }

        // 找到缓存条目，更新状态为激活中，并通知slave
        activate_master.cache[cache_idx].state = ACTIVATE_STATE_ACTIVATING;
        activate_master.cache[cache_idx].timestamp = os_get_sys_time();

        // APP给的是原始MAC，发送给slave需要经过双重加密：
        // 第一步：用internal_key加密 → enc_int_mac
        // 第二步：用external_key再加密 → enc_ext_mac
        const product_key_map_t *key_map = get_key_map_by_product_id(cmd.product_id);
        const uint8_t *internal_key = key_map ? key_map->internal_key : ACTIVATE_internal_KEY_def;
        const uint8_t *external_key = key_map ? key_map->external_key : ACTIVATE_external_KEY_def;
        uint8_t enc_int_mac[6];
        uint8_t enc_ext_mac[6];
        ky_aes_ctr_encrypt(cmd.mac, MAC_ADDR_SIZE, enc_int_mac, (uint8_t *)internal_key);
        ky_aes_ctr_encrypt(enc_int_mac, MAC_ADDR_SIZE, enc_ext_mac, (uint8_t *)external_key);

        activate_broadcast_data_t to_slave;
        memcpy(to_slave.mac, enc_ext_mac, 6);
        to_slave.product_id = cmd.product_id;
        to_slave.state = ACTIVATE_STATE_NOT_ACTIVATED; // 0=作为激活许可标记

        // 通过espnow_master_port广播给slave（master广播，slave收到后会比对）
        sb_data_port_write(activate_master.espnow_master_port,
                           (uint8_t *)&to_slave, sizeof(to_slave), 0);
        SYS_LOG_INF("Activation permit sent to slave: "MACSTR" product=0x%02X",
                    MAC2STR(cmd.mac), cmd.product_id);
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