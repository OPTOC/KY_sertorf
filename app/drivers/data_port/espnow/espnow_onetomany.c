#include "espnow_onetomany.h"



// static const char *TAG = "ESPNOW_ONETOMANY";
// 广播地址
uint8_t s_espnow_broadcast_mac[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// ============================================================================
// WiFi 初始化
// ============================================================================

static bool s_wifi_initialized = false;  // WiFi初始化标志

void wifi_espnow_init(espnow_onetomany_device_t* espnow_device)
{
    // 防止重复初始化WiFi
    if (s_wifi_initialized) {
        SYS_LOG_INF("WiFi already initialized, skipping");
        // 只获取MAC地址
        esp_read_mac(espnow_device->s_own_mac, ESP_MAC_WIFI_STA);
        return;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(ESPNOW_WIFI_MODE));

    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE));

    s_wifi_initialized = true;  // 标记WiFi已初始化

    // 获取并保存本机 MAC 地址
    esp_read_mac(espnow_device->s_own_mac, ESP_MAC_WIFI_STA);
    SYS_LOG_INF("==============================================");
    SYS_LOG_INF("ESP-NOW Master (Host) Mode");
    SYS_LOG_INF("==============================================");
    SYS_LOG_INF("Own MAC: "MACSTR, MAC2STR(espnow_device->s_own_mac));
    SYS_LOG_INF("WiFi Channel: %d", ESPNOW_CHANNEL);
    SYS_LOG_INF("Protocol Version: 0x%02X", ESPNOW_PROTOCOL_VERSION);
    SYS_LOG_INF("==============================================");
}

// ============================================================================
// ESP-NOW 初始化
// ============================================================================

esp_err_t espnow_init(espnow_onetomany_device_t* espnow_device)
{
    // 创建队列
    espnow_device->s_espnow_queue = xQueueCreate(ESPNOW_QUEUE_SIZE, sizeof(espnow_event_t));
    if (espnow_device->s_espnow_queue == NULL) {
        SYS_LOG_ERR("Create queue failed");
        return ESP_FAIL;
    }

    // 初始化 ESP-NOW (不注册回调,防止start前队列溢出)
    ESP_ERROR_CHECK(esp_now_init());

    if(espnow_device->device_type == ESPNOW_DEVICE_SLAVE)
    {
        // 添加广播 peer
        esp_now_peer_info_t *peer = malloc(sizeof(esp_now_peer_info_t));
        if (peer == NULL) {
            SYS_LOG_ERR("Malloc peer failed");
            vQueueDelete(espnow_device->s_espnow_queue);
            esp_now_deinit();
            return ESP_FAIL;
        }

        memset(peer, 0, sizeof(esp_now_peer_info_t));
        peer->channel = ESPNOW_CHANNEL;
        peer->ifidx = ESPNOW_WIFI_IF;
        peer->encrypt = false;
        memcpy(peer->peer_addr, s_espnow_broadcast_mac, 6);
        ESP_ERROR_CHECK(esp_now_add_peer(peer));
        free(peer);
    }

    espnow_device->is_initialized = true;   // 标记已初始化
    espnow_device->is_running = false;      // 标记未运行

    SYS_LOG_INF("ESP-NOW initialized (callbacks not registered yet)");

    return ESP_OK;
}

// ============================================================================
// ESP-NOW 回调注册/注销
// ============================================================================

esp_err_t espnow_register_callbacks(espnow_onetomany_device_t* espnow_device)
{
    if (!espnow_device->is_initialized) {
        SYS_LOG_ERR("Device not initialized");
        return ESP_FAIL;
    }

    // 注册发送和接收回调
    ESP_ERROR_CHECK(esp_now_register_send_cb(espnow_device->espnow_send_cb_s));
    ESP_ERROR_CHECK(esp_now_register_recv_cb(espnow_device->espnow_recv_cb_s));

    SYS_LOG_INF("ESP-NOW callbacks registered");

    return ESP_OK;
}

void espnow_unregister_callbacks(espnow_onetomany_device_t* espnow_device)
{
    // 注销回调,防止stop后继续接收数据
    esp_now_unregister_send_cb();
    esp_now_unregister_recv_cb();

    SYS_LOG_INF("ESP-NOW callbacks unregistered");
}

// ============================================================================
// ESP-NOW 反初始化
// ============================================================================

void espnow_deinit(espnow_onetomany_device_t* espnow_device)
{
    // 注销回调
    espnow_unregister_callbacks(espnow_device);

    // 反初始化 ESP-NOW
    esp_now_deinit();

    // 删除队列
    if (espnow_device->s_espnow_queue != NULL) {
        vQueueDelete(espnow_device->s_espnow_queue);
        espnow_device->s_espnow_queue = NULL;
    }

    // 清空标志
    espnow_device->is_initialized = false;
    espnow_device->is_running = false;

    SYS_LOG_INF("ESP-NOW deinitialized");
}