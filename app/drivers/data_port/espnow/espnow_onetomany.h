#pragma once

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

#include "os/os.h"
#include "sys_log.h"
#include "os/os_common.h"

#define ESPNOW_QUEUE_SIZE 6

// WiFi 配置
#define ESPNOW_WIFI_MODE WIFI_MODE_STA
#define ESPNOW_WIFI_IF ESP_IF_WIFI_STA
#define ESPNOW_CHANNEL 1

// 广播地址
extern uint8_t s_espnow_broadcast_mac[6];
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


typedef struct{
    QueueHandle_t s_espnow_queue;
    espnow_device_type_t device_type;

    uint8_t s_own_mac[6];   // 本机 MAC 地址
    uint8_t s_seq_num;      // 序列号

    void (*espnow_send_cb_s)(const uint8_t *mac_addr, esp_now_send_status_t status);
    void (*espnow_recv_cb_s)(const esp_now_recv_info_t *recv_info, const uint8_t *data, int len);

    bool is_initialized;    // 初始化状态标志
    bool is_running;        // 运行状态标志

}espnow_onetomany_device_t;

void wifi_espnow_init(espnow_onetomany_device_t* espnow_device);
esp_err_t espnow_init(espnow_onetomany_device_t* espnow_device);
esp_err_t espnow_register_callbacks(espnow_onetomany_device_t* espnow_device);
void espnow_unregister_callbacks(espnow_onetomany_device_t* espnow_device);
void espnow_deinit(espnow_onetomany_device_t* espnow_device);