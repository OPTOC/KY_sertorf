#include "espnow_onetomany_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"


espnow_onetomany_master_t s_espnow_master;

// static const char *TAG = "ESPNOW_MASTER";

// #ifdef CONFIG_SYS_LOG_LEVEL
// #undef CONFIG_SYS_LOG_LEVEL
// #endif
// #define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_DBG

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
        SYS_LOG_ERR("Send callback mac_addr is NULL");
        return;
    }

    evt.id = ESPNOW_SEND_CB;
    memcpy(send_cb->mac_addr, mac_addr, 6);
    send_cb->status = status;

    if (xQueueSend(s_espnow_master.espnow_device.s_espnow_queue, &evt, 512 / portTICK_PERIOD_MS) != pdTRUE) {
        SYS_LOG_WRN("Send queue full");
    }

    // 只有在运行状态下才处理回调
    if (!s_espnow_master.espnow_device.is_running) {
        return;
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
        SYS_LOG_ERR("Receive callback invalid argument");
        return;
    }

    evt.id = ESPNOW_RECV_CB;
    memcpy(recv_cb->mac_addr, mac_addr, 6);

    // 分配内存并复制数据
    recv_cb->data = malloc(len);
    if (recv_cb->data == NULL) {
        SYS_LOG_ERR("Malloc receive data failed");
        return;
    }
    memcpy(recv_cb->data, data, len);
    recv_cb->data_len = len;

    if (xQueueSend(s_espnow_master.espnow_device.s_espnow_queue, &evt, 512 / portTICK_PERIOD_MS) != pdTRUE) {
        SYS_LOG_WRN("Receive queue full");
        free(recv_cb->data);
    }
}

// ============================================================================
// 从机管理函数
// ============================================================================
/**
 * 查找或添加从机
 */
static int find_or_add_slave(const uint8_t *mac_addr)
{
    // 查找已存在的从机
    for (int i = 0; i < s_espnow_master.s_slave_count; i++) {
        if (memcmp(s_espnow_master.s_slaves[i].mac_addr, mac_addr, 6) == 0) {
            s_espnow_master.s_slaves[i].last_seen = xTaskGetTickCount();
            return i;
        }
    }

    // 添加新从机
    if (s_espnow_master.s_slave_count < MAX_SLAVES) {
        memcpy(s_espnow_master.s_slaves[s_espnow_master.s_slave_count].mac_addr, mac_addr, 6);
        s_espnow_master.s_slaves[s_espnow_master.s_slave_count].is_active = true;
        s_espnow_master.s_slaves[s_espnow_master.s_slave_count].last_seen = xTaskGetTickCount();
        SYS_LOG_INF("New slave added: "MACSTR" (Total: %d)",
                 MAC2STR(mac_addr), s_espnow_master.s_slave_count + 1);
        return s_espnow_master.s_slave_count++;
    }

    SYS_LOG_WRN("Max slaves reached, cannot add more");
    return -1;
}

/**
 * 检查是否需要添加 peer
 */
static void ensure_peer_added(const uint8_t *mac_addr)
{
    if (esp_now_is_peer_exist(mac_addr)) {
        return;  // Peer 已存在
    }

    SYS_LOG_INF("Adding new peer: "MACSTR, MAC2STR(mac_addr));

    esp_now_peer_info_t *peer = malloc(sizeof(esp_now_peer_info_t));
    if (peer == NULL) {
        SYS_LOG_ERR("Malloc peer failed");
        return;
    }

    memset(peer, 0, sizeof(esp_now_peer_info_t));
    peer->channel = ESPNOW_CHANNEL;
    peer->ifidx = ESPNOW_WIFI_IF;
    peer->encrypt = false;
    memcpy(peer->peer_addr, mac_addr, 6);

    if (esp_now_add_peer(peer) != ESP_OK) {
        SYS_LOG_ERR("Failed to add peer: "MACSTR, MAC2STR(mac_addr));
    } else {
        SYS_LOG_INF("Peer added successfully: "MACSTR, MAC2STR(mac_addr));
    }

    free(peer);
}

/**
 * 检查并移除超时的从机
 */
static void check_and_remove_timeout_slaves(void)
{
    uint32_t current_time = xTaskGetTickCount();
    uint32_t timeout_ticks = pdMS_TO_TICKS(SLAVE_TIMEOUT_SEC * 1000);
    bool removed = false;

    for (int i = 0; i < s_espnow_master.s_slave_count; ) {
        if (s_espnow_master.s_slaves[i].is_active &&
            (current_time - s_espnow_master.s_slaves[i].last_seen) > timeout_ticks) {

            // 从机超时，移除
            SYS_LOG_WRN("Slave timeout, removing: "MACSTR" (idle for %d seconds)",
                     MAC2STR(s_espnow_master.s_slaves[i].mac_addr), SLAVE_TIMEOUT_SEC);

            // 删除 peer
            if (esp_now_del_peer(s_espnow_master.s_slaves[i].mac_addr) == ESP_OK) {
                SYS_LOG_INF("Peer removed: "MACSTR, MAC2STR(s_espnow_master.s_slaves[i].mac_addr));
            }

            // 移动数组，填补空缺
            for (int j = i; j < s_espnow_master.s_slave_count - 1; j++) {
                memcpy(&s_espnow_master.s_slaves[j], &s_espnow_master.s_slaves[j + 1], sizeof(slave_info_t));
            }

            s_espnow_master.s_slave_count--;
            removed = true;
            // 不增加 i，因为当前位置已经被后面的元素替换
        } else {
            i++;
        }
    }

    if (removed) {
        SYS_LOG_INF("Slave count updated: %d", s_espnow_master.s_slave_count);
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
        SYS_LOG_ERR("Data too long: %d (max: %d)", data_len, ESPNOW_MAX_DATA_LEN);
        return ESP_ERR_INVALID_SIZE;
    }

    // 分配数据包内存
    uint16_t packet_len = ESPNOW_HEADER_LEN + data_len;
    uint8_t *packet = malloc(packet_len);
    if (packet == NULL) {
        SYS_LOG_ERR("Malloc packet failed");
        return ESP_ERR_NO_MEM;
    }

    // 初始化协议头
    espnow_data_header_t *header = (espnow_data_header_t *)packet;
    espnow_init_header(header, ESPNOW_DEVICE_MASTER, msg_type, data_len, s_espnow_master.espnow_device.s_own_mac);
    header->seq_num = s_espnow_master.espnow_device.s_seq_num++;

    // 复制数据
    if (data != NULL && data_len > 0) {
        memcpy(packet + ESPNOW_HEADER_LEN, data, data_len);
    }

    // 打印调试信息
    SYS_LOG_INF("Sending packet: dest="MACSTR", len=%d, proto_ver=0x%02X, dev_type=0x%02X, msg_type=0x%02X, seq=%d",
                MAC2STR(dest_mac), packet_len, header->protocol_version, header->device_type, header->msg_type, header->seq_num);

    // 发送数据包
    esp_err_t ret = esp_now_send(dest_mac, packet, packet_len);

    if (ret != ESP_OK) {
        SYS_LOG_ERR("esp_now_send failed: %d", ret);
    }

    free(packet);
    return ret;
}

// ============================================================================
// 主机任务处理函数
// ============================================================================

static void master_task(void *pvParameter)
{
    espnow_event_t evt;
    const char *reply_msg = "I am the host.";

    SYS_LOG_INF("Master task started, waiting for slaves...");

    while (s_espnow_master.espnow_device.is_running) {
        // 等待事件（发送完成或收到数据）
        if (xQueueReceive(s_espnow_master.espnow_device.s_espnow_queue, &evt, portMAX_DELAY) == pdTRUE) {
            switch (evt.id) {
                case ESPNOW_SEND_CB:
                    {
                        espnow_event_send_cb_t *send_cb = &evt.info.send_cb;

                        if (send_cb->status == ESP_NOW_SEND_SUCCESS) {
                            SYS_LOG_DBG("Reply sent to "MACSTR, MAC2STR(send_cb->mac_addr));
                        } else {
                            SYS_LOG_ERR("Failed to reply to "MACSTR, MAC2STR(send_cb->mac_addr));
                        }
                    }
                    break;

                case ESPNOW_RECV_CB:
                    {
                        espnow_event_recv_cb_t *recv_cb = &evt.info.recv_cb;

                        // 检查数据长度是否至少包含协议头
                        if (recv_cb->data_len >= ESPNOW_HEADER_LEN && recv_cb->data[0] == ESPNOW_PROTOCOL_VERSION) {
                            espnow_data_header_t *header = (espnow_data_header_t *)recv_cb->data;

                            // 打印接收到的协议头信息用于调试
                            SYS_LOG_DBG("Received header: proto_ver=0x%02X (expected=0x%02X), dev_type=0x%02X, msg_type=0x%02X, data_len=%d",
                                        header->protocol_version, ESPNOW_PROTOCOL_VERSION,
                                        header->device_type, header->msg_type, header->data_len);

                            // 验证协议头
                            if (!espnow_validate_header(header)) {
                                SYS_LOG_WRN("Invalid protocol header from "MACSTR": proto_ver=0x%02X, dev_type=0x%02X",
                                         MAC2STR(recv_cb->mac_addr), header->protocol_version, header->device_type);

                                free(recv_cb->data);
                                break;
                            }

                            // 检查是否是从机发送的消息
                            if (header->device_type == ESPNOW_DEVICE_SLAVE) {
                                // 查找或添加从机
                                int slave_idx = find_or_add_slave(recv_cb->mac_addr);

                                // 提取实际数据内容
                                uint8_t *payload = recv_cb->data + ESPNOW_HEADER_LEN;
                                uint16_t payload_len = header->data_len;

                                // 打印从机信息
                                SYS_LOG_INF("");
                                SYS_LOG_INF("========== Receive from Slave ==========");
                                SYS_LOG_INF("Slave MAC: "MACSTR, MAC2STR(recv_cb->mac_addr));
                                SYS_LOG_INF("Protocol Version: 0x%02X", header->protocol_version);
                                SYS_LOG_INF("Message Type: 0x%02X", header->msg_type);
                                SYS_LOG_INF("Sequence Number: %d", header->seq_num);
                                if (payload_len > 0) {
                                    SYS_LOG_INF("Payload: %.*s", payload_len, payload);
                                }
                                SYS_LOG_INF("Slave Index: %d / %d", slave_idx + 1, s_espnow_master.s_slave_count);
                                SYS_LOG_INF("=======================================");
                                SYS_LOG_INF("");

                                // 确保 peer 已添加（用于回复）
                                ensure_peer_added(recv_cb->mac_addr);

                                // 延迟一小段时间后回复
                                vTaskDelay(100 / portTICK_PERIOD_MS);

                                // 回复从机
                                if (send_data_packet(recv_cb->mac_addr, ESPNOW_MSG_TYPE_ACK,
                                                     (uint8_t *)reply_msg,
                                                     strlen(reply_msg) + 1) != ESP_OK) {
                                    SYS_LOG_ERR("Send reply failed");
                                }
                            } else {
                                // SYS_LOG_DBG("Received from another master: "MACSTR,
                                //          MAC2STR(recv_cb->mac_addr));
                            }
                        } else {
                            // 旧格式数据或其他数据
                            // SYS_LOG_WRN("Received short data from "MACSTR": %d bytes",
                            //          MAC2STR(recv_cb->mac_addr), recv_cb->data_len);
                        }

                        free(recv_cb->data);
                    }
                    break;

                default:
                    SYS_LOG_ERR("Unknown event type: %d", evt.id);
                    break;
            }
        }
        
    }

    vTaskDelete(NULL);
}
static void Ordinary_task()
{
    static uint32_t master_task_timer = 0;
    master_task_timer = os_get_sys_time();
    static uint8_t master_task_count = 0;

    while (s_espnow_master.espnow_device.is_running)
    {
        // 处理超时从机
        if(os_get_sys_time() - master_task_timer > 1000){

            // 检查并移除超时的从机
            if(master_task_count % 5 == 0){
                check_and_remove_timeout_slaves();
            }
            
            master_task_timer = os_get_sys_time();
            master_task_count ++;
        }
        os_thread_sleep(1);  
    }
}
// ESPNOW 主机函数
void espnow_master_init(void)
{
    // 如果已经初始化过，不做任何事
    if (s_espnow_master.espnow_device.is_initialized) {
        SYS_LOG_WRN("Master already initialized");
        return;
    }

    SYS_LOG_INF("Initializing ESP-NOW Master...");

    // 清空结构体
    memset(&s_espnow_master, 0, sizeof(s_espnow_master));
    s_espnow_master.espnow_device.is_running = false;  // 确保停止状态

    // 设置设备类型
    s_espnow_master.espnow_device.device_type = ESPNOW_DEVICE_MASTER;

    // 初始化 WiFi
    wifi_espnow_init(&s_espnow_master.espnow_device);

    // 赋值回调函数
    s_espnow_master.espnow_device.espnow_send_cb_s = espnow_send_cb;
    s_espnow_master.espnow_device.espnow_recv_cb_s = espnow_recv_cb;

    // 初始化 ESP-NOW (不注册回调,防止队列溢出)
    ESP_ERROR_CHECK(espnow_init(&s_espnow_master.espnow_device));

    SYS_LOG_INF("ESP-NOW Master initialized (ready to start)");
}

/**
 * @brief 启动主机
 */
void espnow_master_start(void)
{
    // 检查是否已初始化
    if (!s_espnow_master.espnow_device.is_initialized) {
        SYS_LOG_ERR("Cannot start: Master not initialized, call espnow_master_init() first");
        return;
    }

    // 检查是否已运行
    if (s_espnow_master.espnow_device.is_running) {
        SYS_LOG_WRN("Master already running");
        return;
    }

    // 注册回调(在start时才注册,防止init后队列溢出)
    ESP_ERROR_CHECK(espnow_register_callbacks(&s_espnow_master.espnow_device));

    s_espnow_master.espnow_device.is_running = true;

    // 创建主机任务
    os_thread_create(&s_espnow_master.master_task,
                     "master_task",
                     master_task,
                     NULL,
                     4096,
                     3);
    os_thread_create(&s_espnow_master.Ordinary_task,
                     "Ordinary_task",
                     Ordinary_task,
                     NULL,
                     2048,
                     3);

    SYS_LOG_INF("ESP-NOW Master started");
}

/**
 * @brief 停止主机（暂停，不释放资源）
 */
void espnow_master_stop(void)
{
    // 检查是否已初始化
    if (!s_espnow_master.espnow_device.is_initialized) {
        SYS_LOG_ERR("Cannot stop: Master not initialized");
        return;
    }

    // 检查是否已运行
    if (!s_espnow_master.espnow_device.is_running) {
        SYS_LOG_WRN("Master not running");
        return;
    }

    SYS_LOG_INF("Stopping ESP-NOW Master...");

    // 设置停止标志
    s_espnow_master.espnow_device.is_running = false;

    // 注销回调,防止继续接收数据到队列
    espnow_unregister_callbacks(&s_espnow_master.espnow_device);

    // 等待任务退出
    os_thread_sleep(200);

    // 清空队列中剩余的事件
    espnow_event_t evt;
    while (xQueueReceive(s_espnow_master.espnow_device.s_espnow_queue, &evt, 0) == pdTRUE) {
        // 释放接收事件中分配的内存
        if (evt.id == ESPNOW_RECV_CB) {
            if (evt.info.recv_cb.data != NULL) {
                free(evt.info.recv_cb.data);
            }
        }
    }

    SYS_LOG_INF("ESP-NOW Master stopped (can restart with start)");
}

/**
 * @brief 反初始化主机（完全清理资源）
 */
void espnow_master_deinit(void)
{
    // 先停止
    if (s_espnow_master.espnow_device.is_running) {
        SYS_LOG_INF("Stopping master before deinit...");
        s_espnow_master.espnow_device.is_running = false;
        os_thread_sleep(200);
    }

    SYS_LOG_INF("Deinitializing ESP-NOW Master...");

    // 反初始化 ESP-NOW (包括删除队列、注销回调、esp_now_deinit)
    espnow_deinit(&s_espnow_master.espnow_device);

    // 清空从机列表
    s_espnow_master.s_slave_count = 0;
    memset(s_espnow_master.s_slaves, 0, sizeof(s_espnow_master.s_slaves));

    // 清空设备信息
    memset(&s_espnow_master.espnow_device, 0, sizeof(s_espnow_master.espnow_device));

    SYS_LOG_INF("ESP-NOW Master deinitialized (need init before start)");
}

/**
 * @brief 获取主机运行状态
 * @return true 运行中
 * @return false 已停止
 */
bool espnow_master_is_running(void)
{
    return s_espnow_master.espnow_device.is_running;
}