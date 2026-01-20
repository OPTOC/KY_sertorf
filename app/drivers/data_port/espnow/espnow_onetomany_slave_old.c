/*
 * ESP-NOW 一对多通信 - 从机（Slave/Aircraft）端
 *
 * 功能：
 * 1. 持续向主机广播发送 "I'm from the aircraft."
 * 2. 接收主机的回复 "I am the host."
 * 3. 打印主机 MAC 地址和收到的数据
 *
 * 硬件：ESP32-S3 或 ESP32
 * 配置：确保与主机在同一 WiFi 信道
 */

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "nvs_flash.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_now.h"
#include "espnow_protocol.h"

static const char *TAG = "ESPNOW_SLAVE";

#define ESPNOW_QUEUE_SIZE 6

// WiFi 配置
#define ESPNOW_WIFI_MODE WIFI_MODE_STA
#define ESPNOW_WIFI_IF ESP_IF_WIFI_STA
#define ESPNOW_CHANNEL 1

// ============================================================================
// 数据结构定义
// ============================================================================

typedef enum {
    ESPNOW_SEND_CB,
    ESPNOW_RECV_CB,
} espnow_event_id_t;

typedef struct {
    uint8_t mac_addr[6];
    esp_now_send_status_t status;
} espnow_event_send_cb_t;

typedef struct {
    uint8_t mac_addr[6];
    uint8_t *data;
    int data_len;
} espnow_event_recv_cb_t;

typedef union {
    espnow_event_send_cb_t send_cb;
    espnow_event_recv_cb_t recv_cb;
} espnow_event_info_t;

typedef struct {
    espnow_event_id_t id;
    espnow_event_info_t info;
} espnow_event_t;

// ============================================================================
// 全局变量
// ============================================================================

static QueueHandle_t s_espnow_queue;
static uint8_t s_broadcast_mac[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static uint8_t s_host_mac[6] = { 0 };  // 主机 MAC 地址
static uint8_t s_own_mac[6] = { 0 };  // 本机 MAC 地址
static uint8_t s_seq_num = 0;  // 序列号

// ============================================================================
// 发送和接收回调函数
// ============================================================================

/**
 * ESP-NOW 发送回调
 */
static void espnow_send_cb(const uint8_t *mac_addr, esp_now_send_status_t status)
{
    espnow_event_t evt;
    espnow_event_send_cb_t *send_cb = &evt.info.send_cb;

    if (mac_addr == NULL) {
        ESP_LOGE(TAG, "Send callback mac_addr is NULL");
        return;
    }

    evt.id = ESPNOW_SEND_CB;
    memcpy(send_cb->mac_addr, mac_addr, 6);
    send_cb->status = status;

    if (xQueueSend(s_espnow_queue, &evt, 512 / portTICK_PERIOD_MS) != pdTRUE) {
        ESP_LOGW(TAG, "Send queue full");
    }
}

/**
 * ESP-NOW 接收回调
 */
static void espnow_recv_cb(const esp_now_recv_info_t *recv_info, const uint8_t *data, int len)
{
    espnow_event_t evt;
    espnow_event_recv_cb_t *recv_cb = &evt.info.recv_cb;
    uint8_t *mac_addr = recv_info->src_addr;

    if (mac_addr == NULL || data == NULL || len <= 0) {
        ESP_LOGE(TAG, "Receive callback invalid argument");
        return;
    }

    evt.id = ESPNOW_RECV_CB;
    memcpy(recv_cb->mac_addr, mac_addr, 6);

    // 分配内存并复制数据
    recv_cb->data = malloc(len);
    if (recv_cb->data == NULL) {
        ESP_LOGE(TAG, "Malloc receive data failed");
        return;
    }
    memcpy(recv_cb->data, data, len);
    recv_cb->data_len = len;

    if (xQueueSend(s_espnow_queue, &evt, 512 / portTICK_PERIOD_MS) != pdTRUE) {
        ESP_LOGW(TAG, "Receive queue full");
        free(recv_cb->data);
    }
}

// ============================================================================
// 数据发送函数
// ============================================================================

/**
 * @brief 发送数据包（带协议头）
 *
 * @param dest_mac 目标 MAC 地址
 * @param msg_type 消息类型
 * @param data 数据内容
 * @param data_len 数据长度
 * @return esp_err_t
 */
static esp_err_t send_data_packet(const uint8_t *dest_mac,
                                   espnow_msg_type_t msg_type,
                                   const uint8_t *data,
                                   uint16_t data_len)
{
    if (data_len > ESPNOW_MAX_DATA_LEN) {
        ESP_LOGE(TAG, "Data too long: %d (max: %d)", data_len, ESPNOW_MAX_DATA_LEN);
        return ESP_ERR_INVALID_SIZE;
    }

    // 分配数据包内存
    uint16_t packet_len = ESPNOW_HEADER_LEN + data_len;
    uint8_t *packet = malloc(packet_len);
    if (packet == NULL) {
        ESP_LOGE(TAG, "Malloc packet failed");
        return ESP_ERR_NO_MEM;
    }

    // 初始化协议头
    espnow_data_header_t *header = (espnow_data_header_t *)packet;
    espnow_init_header(header, ESPNOW_DEVICE_SLAVE, msg_type, data_len, s_own_mac);
    header->seq_num = s_seq_num++;

    // 复制数据
    if (data != NULL && data_len > 0) {
        memcpy(packet + ESPNOW_HEADER_LEN, data, data_len);
    }

    // 发送数据包
    esp_err_t ret = esp_now_send(dest_mac, packet, packet_len);

    free(packet);
    return ret;
}

// ============================================================================
// 从机任务处理函数
// ============================================================================

static void slave_task(void *pvParameter)
{
    espnow_event_t evt;
    const char *hello_msg = "I'm from the aircraft.";

    // 等待一会儿再开始发送
    vTaskDelay(2000 / portTICK_PERIOD_MS);
    ESP_LOGI(TAG, "Slave task started, beginning to send data...");

    // 首次发送广播数据
    if (send_data_packet(s_broadcast_mac, ESPNOW_MSG_TYPE_DATA,
                         (uint8_t *)hello_msg, strlen(hello_msg) + 1) != ESP_OK) {
        ESP_LOGE(TAG, "Send error");
    }

    while (1) {
        // 等待事件（发送完成或收到数据）
        if (xQueueReceive(s_espnow_queue, &evt, portMAX_DELAY) == pdTRUE) {
            switch (evt.id) {
                case ESPNOW_SEND_CB:
                    {
                        espnow_event_send_cb_t *send_cb = &evt.info.send_cb;

                        if (send_cb->status == ESP_NOW_SEND_SUCCESS) {
                            // ESP_LOGI(TAG, "Send success to "MACSTR, MAC2STR(send_cb->mac_addr));
                        } else {
                            ESP_LOGE(TAG, "Send failed to "MACSTR, MAC2STR(send_cb->mac_addr));
                        }

                        // 延迟后继续发送
                        vTaskDelay(1000 / portTICK_PERIOD_MS);  // 1 秒间隔

                        // 继续发送数据
                        ESP_LOGI(TAG, "Sending to: "MACSTR, MAC2STR(s_broadcast_mac));
                        if (send_data_packet(s_broadcast_mac, ESPNOW_MSG_TYPE_DATA,
                                             (uint8_t *)hello_msg,
                                             strlen(hello_msg) + 1) != ESP_OK) {
                            ESP_LOGE(TAG, "Send error");
                        }
                    }
                    break;

                case ESPNOW_RECV_CB:
                    {
                        espnow_event_recv_cb_t *recv_cb = &evt.info.recv_cb;

                        // 检查数据长度是否至少包含协议头
                        if (recv_cb->data_len >= ESPNOW_HEADER_LEN) {
                            espnow_data_header_t *header = (espnow_data_header_t *)recv_cb->data;

                            // 验证协议头
                            if (!espnow_validate_header(header)) {
                                ESP_LOGW(TAG, "Invalid protocol header from "MACSTR,
                                         MAC2STR(recv_cb->mac_addr));
                                free(recv_cb->data);
                                break;
                            }

                            // 检查是否是主机发送的消息
                            if (header->device_type == ESPNOW_DEVICE_MASTER) {
                                // 保存主机 MAC 地址
                                memcpy(s_host_mac, recv_cb->mac_addr, 6);

                                // 提取实际数据内容
                                uint8_t *payload = recv_cb->data + ESPNOW_HEADER_LEN;
                                uint16_t payload_len = header->data_len;

                                // 打印主机信息
                                ESP_LOGI(TAG, "");
                                ESP_LOGI(TAG, "========== Receive from Host ==========");
                                ESP_LOGI(TAG, "Host MAC: "MACSTR, MAC2STR(recv_cb->mac_addr));
                                ESP_LOGI(TAG, "Protocol Version: 0x%02X", header->protocol_version);
                                ESP_LOGI(TAG, "Message Type: 0x%02X", header->msg_type);
                                ESP_LOGI(TAG, "Sequence Number: %d", header->seq_num);
                                if (payload_len > 0) {
                                    ESP_LOGI(TAG, "Payload: %.*s", payload_len, payload);
                                }
                                ESP_LOGI(TAG, "======================================");
                                ESP_LOGI(TAG, "");
                            } else {
                                ESP_LOGD(TAG, "Received from another slave: "MACSTR,
                                         MAC2STR(recv_cb->mac_addr));
                            }
                        } else {
                            // 旧格式数据或其他数据
                            ESP_LOGW(TAG, "Received short data from "MACSTR": %d bytes",
                                     MAC2STR(recv_cb->mac_addr), recv_cb->data_len);
                        }

                        free(recv_cb->data);
                    }
                    break;

                default:
                    ESP_LOGE(TAG, "Unknown event type: %d", evt.id);
                    break;
            }
        }
    }

    vTaskDelete(NULL);
}

// ============================================================================
// WiFi 初始化
// ============================================================================

static void wifi_init(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(ESPNOW_WIFI_MODE));

    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE));

    // 获取并保存本机 MAC 地址
    esp_read_mac(s_own_mac, ESP_MAC_WIFI_STA);
    ESP_LOGI(TAG, "==============================================");
    ESP_LOGI(TAG, "ESP-NOW Slave (Aircraft) Mode");
    ESP_LOGI(TAG, "==============================================");
    ESP_LOGI(TAG, "Own MAC: "MACSTR, MAC2STR(s_own_mac));
    ESP_LOGI(TAG, "WiFi Channel: %d", ESPNOW_CHANNEL);
    ESP_LOGI(TAG, "Protocol Version: 0x%02X", ESPNOW_PROTOCOL_VERSION);
    ESP_LOGI(TAG, "==============================================");
}

// ============================================================================
// ESP-NOW 初始化
// ============================================================================

static esp_err_t espnow_init(void)
{
    // 创建队列
    s_espnow_queue = xQueueCreate(ESPNOW_QUEUE_SIZE, sizeof(espnow_event_t));
    if (s_espnow_queue == NULL) {
        ESP_LOGE(TAG, "Create queue failed");
        return ESP_FAIL;
    }

    // 初始化 ESP-NOW
    ESP_ERROR_CHECK(esp_now_init());
    ESP_ERROR_CHECK(esp_now_register_send_cb(espnow_send_cb));
    ESP_ERROR_CHECK(esp_now_register_recv_cb(espnow_recv_cb));

    // 添加广播 peer
    esp_now_peer_info_t *peer = malloc(sizeof(esp_now_peer_info_t));
    if (peer == NULL) {
        ESP_LOGE(TAG, "Malloc peer failed");
        vQueueDelete(s_espnow_queue);
        esp_now_deinit();
        return ESP_FAIL;
    }

    memset(peer, 0, sizeof(esp_now_peer_info_t));
    peer->channel = ESPNOW_CHANNEL;
    peer->ifidx = ESPNOW_WIFI_IF;
    peer->encrypt = false;
    memcpy(peer->peer_addr, s_broadcast_mac, 6);
    ESP_ERROR_CHECK(esp_now_add_peer(peer));
    free(peer);

    ESP_LOGI(TAG, "ESP-NOW initialized");

    return ESP_OK;
}

// ============================================================================
// 主程序
// ============================================================================

void app_main(void)
{
    // 初始化 NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // 初始化 WiFi
    wifi_init();

    // 初始化 ESP-NOW
    ESP_ERROR_CHECK(espnow_init());

    // 创建从机任务
    xTaskCreate(slave_task, "slave_task", 4096, NULL, 4, NULL);

    ESP_LOGI(TAG, "Slave is ready and running...");
}
