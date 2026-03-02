#include "activate.h"

//设置日志打印类型
#ifdef CONFIG_SYS_LOG_LEVEL
#undef CONFIG_SYS_LOG_LEVEL
#endif
#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_WRN

#ifdef SYS_LOG_DOMAIN
#undef SYS_LOG_DOMAIN
#endif
#define SYS_LOG_DOMAIN "activate"

activate_slave_t activate_slave;

// 密钥定义 - 方便统一管理和扩展
// 默认密钥
static uint8_t ACTIVATE_internal_KEY_def[16] = {0xF4, 0x24, 0x2A, 0xBD, 0x58, 0xB7, 0x17, 0x84, 0x18, 0x74, 0x89, 0x43, 0x51, 0x34, 0x56, 0x98};
static uint8_t ACTIVATE_external_KEY_def[16] = {0x3B, 0x0B, 0x2A, 0xFE, 0x7A, 0xF5, 0xA1, 0x3C, 0x21, 0x64, 0x89, 0x20, 0x04, 0x56, 0x49, 0x81};
// SERTRT密钥
static uint8_t ACTIVATE_internal_KEY_sertrf[16] = {0x7C, 0x9E, 0x34, 0xF2, 0x8A, 0x5D, 0xC1, 0xB6, 0x4F, 0xE7, 0x92, 0x38, 0x5A, 0x1C, 0x9F, 0x6D};
static uint8_t ACTIVATE_external_KEY_sertrf[16] = {0x2B, 0x8F, 0x7D, 0x4E, 0xC9, 0xA3, 0x56, 0x1F, 0x8E, 0x42, 0x7A, 0xC5, 0x9D, 0x3E, 0xF1, 0x6B};
// ELRS密钥

// 产品ID与密钥映射字典表 - 添加新产品时只需在此表新增一项即可
static product_key_map_t g_product_key_dict[] = {
    {"SBDEMO",  0x00, ACTIVATE_internal_KEY_def, ACTIVATE_external_KEY_def},  // 外部产品
    {"SERTRF",  0x02, ACTIVATE_internal_KEY_sertrf, ACTIVATE_external_KEY_sertrf}, // 内部产品
    {"EXTESE",  0x02, ACTIVATE_internal_KEY_def,  ACTIVATE_internal_KEY_def},  // 内部产品
    /* 在此处添加更多产品密钥映射，例如:
    {"NEWPROD", 0x03, new_product_key, new_product_key},
    */
};

#define PRODUCT_KEY_DICT_SIZE (sizeof(g_product_key_dict) / sizeof(product_key_map_t))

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
    return NULL;  // 未找到，调用方可决定使用默认密钥
}

// 产品ID字典表 - 根据实际需求添加或修改
static const product_id_map_t g_product_id_dict[] = {
    {"SERTRF", 0x02},    // Sertorf 产品
    {"SBDEMO", 0x00},    // SB Demo 产品
    {"EXTESE", 0x02},    // CW Extender 产品
    /* 添加更多产品ID映射 */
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

    // 将6字节数组转换为字符串进行比较
    char id_str[7] = {0};
    memcpy(id_str, product_id, 6);

    // 遍历字典表进行匹配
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
    
    // 获取密钥
    activate_slave.key_map = get_key_map_by_product_id(product_id_match(&g_cfg_app->product_id[0]));

    //获取加密后的efuse MAC 地址
    if(!esp_efuse_mac_get_default_id(activate_slave.efuse_mac))
    {
        if(activate_slave.key_map)
            ky_aes_ctr_encrypt(activate_slave.efuse_mac, 6, activate_slave.efuse_mac_encrypt, (uint8_t *)activate_slave.key_map->internal_key); 
        else
            ky_aes_ctr_encrypt(activate_slave.efuse_mac, 6, activate_slave.efuse_mac_encrypt, (uint8_t *)ACTIVATE_internal_KEY_def);
    }
    SYS_LOG_DBG("mac: %02X:%02X:%02X:%02X:%02X:%02X\n enmac: %02X:%02X:%02X:%02X:%02X:%02X\n", 
                 activate_slave.efuse_mac[0], activate_slave.efuse_mac[1], activate_slave.efuse_mac[2], activate_slave.efuse_mac[3], activate_slave.efuse_mac[4], activate_slave.efuse_mac[5],
                 activate_slave.efuse_mac_encrypt[0], activate_slave.efuse_mac_encrypt[1], activate_slave.efuse_mac_encrypt[2], activate_slave.efuse_mac_encrypt[3], activate_slave.efuse_mac_encrypt[4], activate_slave.efuse_mac_encrypt[5]);
    // 将数据存入到广播数据结构中
    memcpy(activate_slave.broadcast_data.mac, activate_slave.efuse_mac_encrypt, 6);
    activate_slave.broadcast_data.product_id = product_id_match(&g_cfg_app->product_id[0]);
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
    // 接收数据
    while(true)
    {
        uint32_t data_len = sb_data_port_get_rx_length(activate_slave.espnow_slave_port);
        if(data_len == sizeof(activate_broadcast_data_t)){
            // 获取广播数据
            activate_broadcast_data_t broadcast_data;
            if(sb_data_port_read(activate_slave.espnow_slave_port, (uint8_t *)(&broadcast_data), sizeof(activate_broadcast_data_t), 0) < 0){
                continue;
            }
            SYS_LOG_DBG("Received activation data: %02X:%02X:%02X:%02X:%02X:%02X\n", broadcast_data.mac[0], broadcast_data.mac[1], broadcast_data.mac[2], broadcast_data.mac[3], broadcast_data.mac[4], broadcast_data.mac[5]);
            // 将数据进行解密
            if(activate_slave.key_map)
                ky_aes_ctr_decrypt((uint8_t *)(&broadcast_data), 6, activate_slave.efuse_mac_decrypt, (uint8_t *)activate_slave.key_map->external_key);
            else
                ky_aes_ctr_decrypt((uint8_t *)(&broadcast_data), 6, activate_slave.efuse_mac_decrypt, (uint8_t *)ACTIVATE_external_KEY_def);

            // 比较解密后的数据和mac加密数据是否一致
            if(memcmp(activate_slave.efuse_mac_encrypt, activate_slave.efuse_mac_decrypt, 6) == 0)
            {
                SYS_LOG_INF("Factory activated successfully!");
                // 将工厂标志位置 为 1
                app_cfg_set_factory_activation_value(true,activate_slave.efuse_mac_decrypt);
                // RGB灯显示激活成功
                rf_rgb_color_change(0,RGB_COLOR_YELLOW);
                rf_rgb_update_cyle(0,1000);
                // 关闭espnow并退出线程
                espnow_slave_deinit();
                break;
            }
            else
            {
                SYS_LOG_WRN("Factory activation failed!");
            }
        } else {
            if(data_len > 0){
                SYS_LOG_DBG("Received activation data: %d\n", data_len);
                uint8_t data[data_len];
                if(sb_data_port_read(activate_slave.espnow_slave_port, data, data_len, 0) < 0){
                }
            }       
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
activate_master_t activate_master;

// 主机函数接受到从机时的回调
int espnow_slave_data_cb(const uint8_t *mac_addr, const uint8_t *data, uint16_t len, void *user_data, espnow_send_func_t send_func)
{
    uint8_t data_out[len];
    const product_key_map_t *key_map;

    printf("Received data from slave %02X:%02X:%02X:%02X:%02X:%02X: %d "MACSTR"\n",
           mac_addr[0], mac_addr[1], mac_addr[2],
           mac_addr[3], mac_addr[4], mac_addr[5],
           len, MAC2STR(data));

    // 对收到的数据进行处理
    if(len == sizeof(activate_broadcast_data_t)){
        memcpy((uint8_t *)(&activate_master.broadcast_data), data, sizeof(activate_broadcast_data_t));

        // 根据product_id查找密钥映射
        key_map = get_key_map_by_product_id(activate_master.broadcast_data.product_id);

        // 未找到映射时使用默认密钥(ACTIVATE_internal_KEY_def)
        uint8_t *external_encrypt = key_map ? key_map->external_key : ACTIVATE_external_KEY_def;
        uint8_t *internal_decrypt = key_map ? key_map->internal_key : ACTIVATE_internal_KEY_def;
        if (key_map) {

            printf("Use %s key for product_id=0x%02X\n", key_map->name, activate_master.broadcast_data.product_id);
        } else {
            printf("Use default ACTIVATE_internal_KEY_def for unknown product_id=0x%02X\n", activate_master.broadcast_data.product_id);
        }

        // 加密后发送回从机
        ky_aes_ctr_encrypt(activate_master.broadcast_data.mac, 6, data_out, external_encrypt);
        // 解密获取真正的MAC
        ky_aes_ctr_decrypt(activate_master.broadcast_data.mac, 6, activate_master.efuse_mac_decrypt, internal_decrypt);
    } else {
        memcpy(data_out, data, len);
        // 非标准数据长度，使用默认密钥解密
        ky_aes_ctr_decrypt(activate_master.broadcast_data.mac, 6, activate_master.efuse_mac_decrypt, ACTIVATE_internal_KEY_def);
    }
    // 封装数据
    activate_master.send_app_data.header = 0XFA;
    memcpy(activate_master.send_app_data.mac, activate_master.efuse_mac_decrypt, 6);
    activate_master.send_app_data.product_id = activate_master.broadcast_data.product_id; // 发送产品标识
    activate_master.send_app_data.crc = ky_crc_calculate((uint8_t *)&activate_master.send_app_data.mac, sizeof(activate_master_sendapp_t) - 3);
    // 赋值产品ID
    
    // 通过UART发送给APP
    sb_data_port_write(activate_master.uart_port, (uint8_t *)&activate_master.send_app_data, sizeof(activate_master_sendapp_t),0);

    // 重新发送给从机
    send_func(mac_addr, ESPNOW_MSG_TYPE_DATA, data_out, len);
    return 0;
}

int activate_master_init(void)
{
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
    activate_master.uart_port = sb_uart_port_bind(g_cfg_board->uart_fc.id, g_cfg_board->uart_fc.br, g_cfg_board->uart_fc.pin_txd.pin, g_cfg_board->uart_fc.pin_rxd.pin, g_cfg_board->uart_fc.irq_prior, 2048, 0, NULL);
    if(activate_master.uart_port == NULL){
        SYS_LOG_WRN("uart init error");}
    sb_data_port_start(activate_master.uart_port);
    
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

    // 3. 停止并清理UART端口
    if (activate_master.uart_port != NULL) {
        sb_data_port_stop(activate_master.uart_port);
        // UART端口可能需要额外清理，具体取决于sb_uart_port的实现
        activate_master.uart_port = NULL;
        SYS_LOG_INF("UART port stopped\n");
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
    uint32_t factory_time = os_get_sys_time();
    while(true)
    {
        // 检查暂停标志
        if (activate_master.is_paused) {
            os_thread_sleep(100); // 暂停时短暂休眠，避免CPU占用过高
            continue;
        }
        static uint8_t data_sum = 0;
        
        activate_master.send_app_data.header = 0XFA;
        activate_master.send_app_data.mac[0] = 0X00;
        activate_master.send_app_data.mac[1] = 0X11 + data_sum;
        activate_master.send_app_data.mac[2] = 0X22;
        activate_master.send_app_data.mac[3] = 0X33 + data_sum;
        activate_master.send_app_data.mac[4] = 0X44;
        activate_master.send_app_data.mac[5] = 0X55 + data_sum;
        activate_master.send_app_data.product_id = product_id_match(&g_cfg_app->product_id[0]);
        activate_master.send_app_data.crc = ky_crc_calculate((uint8_t *)&activate_master.send_app_data.mac, sizeof(activate_master_sendapp_t) - 3);

        if(os_get_sys_time() - factory_time > 5000){ // 每5秒增加一次数据
            data_sum++;
            factory_time = os_get_sys_time();
        }
        if(key_single){
            sb_data_port_write(activate_master.uart_port, (uint8_t *)&activate_master.send_app_data, sizeof(activate_master_sendapp_t),0);
            key_single = 0;
        }
        os_thread_sleep(1);  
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
    uint8_t efuse_mac[6], factory_activation_mac[6];
    // 获取密钥
    key_map = get_key_map_by_product_id(product_id_match(&g_cfg_app->product_id[0]));
    //获取加密后的efuse MAC 地址
    if(!esp_efuse_mac_get_default_id(efuse_mac))
    {
        if(key_map)
            ky_aes_ctr_encrypt(efuse_mac, 6, factory_activation_mac, (uint8_t *)key_map->internal_key);
        else
            ky_aes_ctr_encrypt(efuse_mac, 6, factory_activation_mac, (uint8_t *)ACTIVATE_internal_KEY_def);
    }
    printf("flag %d efuse mac: %02X:%02X:%02X:%02X:%02X:%02X\n", g_cfg_app->factory_activation, efuse_mac[0], efuse_mac[1], efuse_mac[2], efuse_mac[3], efuse_mac[4], efuse_mac[5]);
    printf("factory activation mac: %02X:%02X:%02X:%02X:%02X:%02X\n", g_cfg_app->factory_activation_mac[0], g_cfg_app->factory_activation_mac[1], g_cfg_app->factory_activation_mac[2], g_cfg_app->factory_activation_mac[3], g_cfg_app->factory_activation_mac[4], g_cfg_app->factory_activation_mac[5]);
    if(g_cfg_app->factory_activation == true && memcmp(factory_activation_mac, g_cfg_app->factory_activation_mac, 6) == 0)
        return 0;
    
    return -1;
}