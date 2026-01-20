#include "espnow_onetomany_slave.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"


// static const char *TAG = "ESPNOW_SLAVE";
espnow_onetomany_slave_t s_espnow_slave;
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

    if (xQueueSend(s_espnow_slave.espnow_device.s_espnow_queue, &evt, 512 / portTICK_PERIOD_MS) != pdTRUE) {
        SYS_LOG_WRN("Send queue full");
    }

    // 只有在运行状态下才处理回调
    if (!s_espnow_slave.espnow_device.is_running) {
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

    if (xQueueSend(s_espnow_slave.espnow_device.s_espnow_queue, &evt, 512 / portTICK_PERIOD_MS) != pdTRUE) {
        SYS_LOG_WRN("Receive queue full");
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
    espnow_init_header(header, ESPNOW_DEVICE_SLAVE, msg_type, data_len, s_espnow_slave.espnow_device.s_own_mac);
    header->seq_num = s_espnow_slave.espnow_device.s_seq_num++;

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
// 从机任务处理函数
// ============================================================================

static void slave_task(void *pvParameter)
{
    espnow_event_t evt;

    SYS_LOG_INF("Slave task started, beginning to send data...");

    while (s_espnow_slave.espnow_device.is_running) {
        // 等待事件（发送完成或收到数据）
        if (xQueueReceive(s_espnow_slave.espnow_device.s_espnow_queue, &evt, portMAX_DELAY) == pdTRUE) {
            switch (evt.id) {
                case ESPNOW_SEND_CB:
                    {
                        espnow_event_send_cb_t *send_cb = &evt.info.send_cb;

                        if (send_cb->status == ESP_NOW_SEND_SUCCESS) {
                            SYS_LOG_INF("Send success to "MACSTR, MAC2STR(send_cb->mac_addr));
                        } else {
                            SYS_LOG_ERR("Send failed to "MACSTR, MAC2STR(send_cb->mac_addr));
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

                            // 检查是否是主机发送的消息
                            if (header->device_type == ESPNOW_DEVICE_MASTER) {
                                // 保存主机 MAC 地址
                                memcpy(s_espnow_slave.s_master_mac, recv_cb->mac_addr, 6);

                                // 提取实际数据内容
                                uint8_t *payload = recv_cb->data + ESPNOW_HEADER_LEN;
                                uint16_t payload_len = header->data_len;

                                // 打印主机信息
                                SYS_LOG_INF("");
                                SYS_LOG_INF("========== Receive from Host ==========");
                                SYS_LOG_INF("Host MAC: "MACSTR, MAC2STR(recv_cb->mac_addr));
                                SYS_LOG_INF("Protocol Version: 0x%02X", header->protocol_version);
                                SYS_LOG_INF("Message Type: 0x%02X", header->msg_type);
                                SYS_LOG_INF("Sequence Number: %d", header->seq_num);
                                if (payload_len > 0) {
                                    SYS_LOG_INF("Payload: %.*s", payload_len, payload);
                                }
                                SYS_LOG_INF("======================================");
                                SYS_LOG_INF("");
                            } else {
                                // SYS_LOG_DBG("Received from another slave: "MACSTR,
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
        os_thread_sleep(1);  
    }

    vTaskDelete(NULL);
}

static void Ordinary_task()
{
    const char *hello_msg = "I'm from the aircraft.";
    static uint32_t slave_task_timer = 0;
    slave_task_timer = os_get_sys_time();
    static uint8_t slave_task_count = 0;
    os_thread_sleep(1000);
    while (s_espnow_slave.espnow_device.is_running)
    {
        if(os_get_sys_time() - slave_task_timer > 1000) {
            // 周期性发送广播数据
            if( slave_task_count % (BroadcastCycle / 1000) == 0){
                if (send_data_packet(s_espnow_broadcast_mac, ESPNOW_MSG_TYPE_DATA,
                                            (uint8_t *)hello_msg,
                                            strlen(hello_msg) + 1) != ESP_OK) {
                        SYS_LOG_ERR("Send error");
                    }
            }
            slave_task_timer = os_get_sys_time();
            slave_task_count ++;
        }
        os_thread_sleep(1);  
    }
    
}
// ESPNOW 从机函数
void espnow_slave_init(void)
{
    // 如果已经初始化过，不做任何事
    if (s_espnow_slave.espnow_device.is_initialized) {
        SYS_LOG_WRN("Slave already initialized");
        return;
    }

    SYS_LOG_INF("Initializing ESP-NOW Slave...");

    // 清空结构体
    memset(&s_espnow_slave, 0, sizeof(s_espnow_slave));
    s_espnow_slave.espnow_device.is_running = false;  // 确保停止状态
    s_espnow_slave.espnow_device.is_initialized = false;  // 标记为未初始化

    // 设置设备类型
    s_espnow_slave.espnow_device.device_type = ESPNOW_DEVICE_SLAVE;

    // 初始化 WiFi
    wifi_espnow_init(&s_espnow_slave.espnow_device);

    // 赋值回调函数
    s_espnow_slave.espnow_device.espnow_send_cb_s = espnow_send_cb;
    s_espnow_slave.espnow_device.espnow_recv_cb_s = espnow_recv_cb;

    // 初始化 ESP-NOW (不注册回调,防止队列溢出)
    ESP_ERROR_CHECK(espnow_init(&s_espnow_slave.espnow_device));

    s_espnow_slave.espnow_device.is_initialized = true;  // 标记为已初始化

    SYS_LOG_INF("ESP-NOW Slave initialized (ready to start)");
}

/**
 * @brief 反初始化从机（完全清理资源）
 */
void espnow_slave_deinit(void)
{
    // 先停止
    if (s_espnow_slave.espnow_device.is_running) {
        SYS_LOG_INF("Stopping slave before deinit...");
        s_espnow_slave.espnow_device.is_running = false;
        os_thread_sleep(200);
    }

    SYS_LOG_INF("Deinitializing ESP-NOW Slave...");

    // 反初始化 ESP-NOW (包括删除队列、注销回调、esp_now_deinit)
    espnow_deinit(&s_espnow_slave.espnow_device);

    // 清空主机 MAC
    memset(s_espnow_slave.s_master_mac, 0, sizeof(s_espnow_slave.s_master_mac));

    // 清空设备信息
    memset(&s_espnow_slave.espnow_device, 0, sizeof(s_espnow_slave.espnow_device));

    SYS_LOG_INF("ESP-NOW Slave deinitialized (need init before start)");
}

/**
 * @brief 启动从机
 */
void espnow_slave_start(void)
{
    // 检查是否已初始化
    if (!s_espnow_slave.espnow_device.is_initialized) {
        SYS_LOG_ERR("Cannot start: Slave not initialized, call espnow_slave_init() first");
        return;
    }

    // 检查是否已运行
    if (s_espnow_slave.espnow_device.is_running) {
        SYS_LOG_WRN("Slave already running");
        return;
    }

    // 注册回调(在start时才注册,防止init后队列溢出)
    ESP_ERROR_CHECK(espnow_register_callbacks(&s_espnow_slave.espnow_device));

    s_espnow_slave.espnow_device.is_running = true;

    // 创建从机任务
    os_thread_create(&s_espnow_slave.slave_task,
                     "slave_task",
                     slave_task,
                     NULL,
                     4096,
                     3);
    os_thread_create(&s_espnow_slave.Ordinary_task,
                     "Ordinary_task",
                     Ordinary_task,
                     NULL,
                     2048,
                     3);

    SYS_LOG_INF("ESP-NOW Slave started");
}

/**
 * @brief 停止从机（暂停，不释放资源）
 */
void espnow_slave_stop(void)
{
    // 检查是否已初始化
    if (!s_espnow_slave.espnow_device.is_initialized) {
        SYS_LOG_ERR("Cannot stop: Slave not initialized");
        return;
    }

    // 检查是否已运行
    if (!s_espnow_slave.espnow_device.is_running) {
        SYS_LOG_WRN("Slave not running");
        return;
    }

    SYS_LOG_INF("Stopping ESP-NOW Slave...");

    // 设置停止标志
    s_espnow_slave.espnow_device.is_running = false;

    // 注销回调,防止继续接收数据到队列
    espnow_unregister_callbacks(&s_espnow_slave.espnow_device);

    // 等待任务退出
    os_thread_sleep(200);

    // 清空队列中剩余的事件
    espnow_event_t evt;
    while (xQueueReceive(s_espnow_slave.espnow_device.s_espnow_queue, &evt, 0) == pdTRUE) {
        // 释放接收事件中分配的内存
        if (evt.id == ESPNOW_RECV_CB) {
            if (evt.info.recv_cb.data != NULL) {
                free(evt.info.recv_cb.data);
            }
        }
    }

    SYS_LOG_INF("ESP-NOW Slave stopped (can restart with start)");
}

/**
 * @brief 获取从机运行状态
 * @return true 运行中
 * @return false 已停止
 */
bool espnow_slave_is_running(void)
{
    return s_espnow_slave.espnow_device.is_running;
}