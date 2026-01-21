#include "espnow_onetomany_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#ifdef CONFIG_SYS_LOG_LEVEL
#undef CONFIG_SYS_LOG_LEVEL
#endif
#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_WRN

espnow_onetomany_master_t s_espnow_master;

// 数据端口接口
static sb_data_port_t s_espnow_port;
static bool s_port_started = false;

// static const char *TAG = "ESPNOW_MASTER";

// #ifdef CONFIG_SYS_LOG_LEVEL
// #undef CONFIG_SYS_LOG_LEVEL
// #endif
// #define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_DBG
// 声明函数
static esp_err_t send_data_packet(const uint8_t *dest_mac,
                                   espnow_msg_type_t msg_type,
                                   const uint8_t *data,
                                   uint16_t data_len);
static void ensure_peer_added(const uint8_t *mac_addr);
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

    // 只有在运行状态下才处理回调
    if (!s_espnow_master.espnow_device.is_running) {
        return;
    }

    // 将接收到的数据写入管道 (只写数据部分,不包含协议头)
    if (len >= ESPNOW_HEADER_LEN && os_pipe_is_valid(&s_espnow_master.pipe_obj) && s_espnow_master.enable_pipe_receive) {
        espnow_data_header_t *header = (espnow_data_header_t *)data;

        // 验证协议头
        if (header->protocol_version == ESPNOW_PROTOCOL_VERSION &&
            header->device_type == ESPNOW_DEVICE_SLAVE) {

            // 提取实际数据内容 (跳过协议头)
            uint8_t *payload = (uint8_t *)data + ESPNOW_HEADER_LEN;
            uint16_t payload_len = header->data_len;

            // 写入管道
            int write_result = os_pipe_fifo_fill(&s_espnow_master.pipe_obj, payload, payload_len);
            if (write_result != (int)payload_len) {
                SYS_LOG_WRN("Write to pipe failed, written: %d/%d", write_result, payload_len);
            }
        }
    }

    // 触发用户数据回调 (用于向从机发送响应数据)
    if (s_espnow_master.data_callback != NULL && len >= ESPNOW_HEADER_LEN) {
        espnow_data_header_t *header = (espnow_data_header_t *)data;

        // 验证协议头
        if (header->protocol_version == ESPNOW_PROTOCOL_VERSION &&
            header->device_type == ESPNOW_DEVICE_SLAVE) {

            // 提取实际数据内容 (跳过协议头)
            uint8_t *payload = (uint8_t *)data + ESPNOW_HEADER_LEN;
            uint16_t payload_len = header->data_len;
            // 确保 peer 已添加（用于回复）
            ensure_peer_added(mac_addr);
            // 调用用户回调,传递 send_data_packet 函数指针
            int response_len = s_espnow_master.data_callback(mac_addr, payload, payload_len,
                                                              s_espnow_master.callback_user_data,
                                                              send_data_packet);

            // 如果回调返回需要发送数据,则发送
            if (response_len > 0) {
                SYS_LOG_DBG("Callback indicated response needed: %d bytes", response_len);
            }
        }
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
        SYS_LOG_DBG("New slave added: "MACSTR" (Total: %d)",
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

    SYS_LOG_DBG("Adding new peer: "MACSTR, MAC2STR(mac_addr));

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
        SYS_LOG_DBG("Peer added successfully: "MACSTR, MAC2STR(mac_addr));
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
                SYS_LOG_DBG("Peer removed: "MACSTR, MAC2STR(s_espnow_master.s_slaves[i].mac_addr));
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
        SYS_LOG_DBG("Slave count updated: %d", s_espnow_master.s_slave_count);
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
    SYS_LOG_DBG("Sending packet: dest="MACSTR", len=%d, proto_ver=0x%02X, dev_type=0x%02X, msg_type=0x%02X, seq=%d",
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
    // const char *reply_msg = "I am the host.";

    SYS_LOG_DBG("Master task started, waiting for slaves...");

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
                                SYS_LOG_DBG("");
                                SYS_LOG_DBG("========== Receive from Slave ==========");
                                SYS_LOG_DBG("Slave MAC: "MACSTR, MAC2STR(recv_cb->mac_addr));
                                SYS_LOG_DBG("Protocol Version: 0x%02X", header->protocol_version);
                                SYS_LOG_DBG("Message Type: 0x%02X", header->msg_type);
                                SYS_LOG_DBG("Sequence Number: %d", header->seq_num);
                                if (payload_len > 0) {
                                    SYS_LOG_DBG("Payload: %.*s", payload_len, payload);
                                }
                                SYS_LOG_DBG("Slave Index: %d / %d", slave_idx + 1, s_espnow_master.s_slave_count);
                                SYS_LOG_DBG("=======================================");
                                SYS_LOG_DBG("");

                                // 确保 peer 已添加（用于回复）
                                ensure_peer_added(recv_cb->mac_addr);

                                // 延迟一小段时间后回复
                                vTaskDelay(100 / portTICK_PERIOD_MS);

                                // // 回复从机
                                // if (send_data_packet(recv_cb->mac_addr, ESPNOW_MSG_TYPE_ACK,
                                //                      (uint8_t *)reply_msg,
                                //                      strlen(reply_msg) + 1) != ESP_OK) {
                                //     SYS_LOG_ERR("Send reply failed");
                                // }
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

    vTaskDelete(NULL);
}
// ESPNOW 主机函数
void espnow_master_init(bool enable_pipe_receive)
{
    // 如果已经初始化过，不做任何事
    if (s_espnow_master.espnow_device.is_initialized) {
        SYS_LOG_WRN("Master already initialized");
        return;
    }

    SYS_LOG_DBG("Initializing ESP-NOW Master...");

    // 清空结构体
    memset(&s_espnow_master, 0, sizeof(s_espnow_master));
    s_espnow_master.espnow_device.is_running = false;  // 确保停止状态

    // 保存配置
    s_espnow_master.enable_pipe_receive = enable_pipe_receive;
    s_espnow_master.data_callback = NULL;
    s_espnow_master.callback_user_data = NULL;

    // 设置设备类型
    s_espnow_master.espnow_device.device_type = ESPNOW_DEVICE_MASTER;

    // 初始化 WiFi
    wifi_espnow_init(&s_espnow_master.espnow_device);

    // 赋值回调函数
    s_espnow_master.espnow_device.espnow_send_cb_s = espnow_send_cb;
    s_espnow_master.espnow_device.espnow_recv_cb_s = espnow_recv_cb;

    // 初始化 ESP-NOW (不注册回调,防止队列溢出)
    ESP_ERROR_CHECK(espnow_init(&s_espnow_master.espnow_device));

    // 如果启用管道接收,创建管道缓冲区 (2KB)
    if (enable_pipe_receive) {
        if (os_pipe_create(&s_espnow_master.pipe_obj, 2048) != OS_OK) {
            SYS_LOG_ERR("Create pipe failed");
            espnow_deinit(&s_espnow_master.espnow_device);
            return;
        }
    }

    SYS_LOG_DBG("ESP-NOW Master initialized (ready to start), pipe_receive: %s",
                enable_pipe_receive ? "enabled" : "disabled");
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

    SYS_LOG_DBG("ESP-NOW Master started");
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

    SYS_LOG_DBG("Stopping ESP-NOW Master...");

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

    SYS_LOG_DBG("ESP-NOW Master stopped (can restart with start)");
}

/**
 * @brief 反初始化主机（完全清理资源）
 */
void espnow_master_deinit(void)
{
    // 先停止
    if (s_espnow_master.espnow_device.is_running) {
        SYS_LOG_DBG("Stopping master before deinit...");
        s_espnow_master.espnow_device.is_running = false;
        os_thread_sleep(200);
    }

    SYS_LOG_DBG("Deinitializing ESP-NOW Master...");

    // 删除管道
    if (os_pipe_is_valid(&s_espnow_master.pipe_obj)) {
        os_pipe_delete(&s_espnow_master.pipe_obj);
    }

    // 反初始化 ESP-NOW (包括删除队列、注销回调、esp_now_deinit)
    espnow_deinit(&s_espnow_master.espnow_device);

    // 清空从机列表
    s_espnow_master.s_slave_count = 0;
    memset(s_espnow_master.s_slaves, 0, sizeof(s_espnow_master.s_slaves));

    // 清空设备信息
    memset(&s_espnow_master.espnow_device, 0, sizeof(s_espnow_master.espnow_device));

    SYS_LOG_DBG("ESP-NOW Master deinitialized (need init before start)");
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

/**
 * @brief 设置数据接收回调
 */
void espnow_master_set_data_callback(espnow_slave_data_cb_t callback, void *user_data)
{
    s_espnow_master.data_callback = callback;
    s_espnow_master.callback_user_data = user_data;
}

/**
 * @brief 获取 master 实例指针
 */
espnow_onetomany_master_t* espnow_master_get_instance(void)
{
    return &s_espnow_master;
}

// ============================================================================
// 数据端口接口实现
// ============================================================================

/**
 * @brief 启动数据端口
 */
static int _espnow_port_start(sb_data_port_t *port)
{
    if (!s_espnow_master.espnow_device.is_initialized) {
        SYS_LOG_ERR("Master not initialized");
        return -1;
    }

    if (!s_espnow_master.espnow_device.is_running) {
        espnow_master_start();
    }

    s_port_started = true;
    return 0;
}

/**
 * @brief 停止数据端口
 */
static int _espnow_port_stop(sb_data_port_t *port)
{
    if (s_espnow_master.espnow_device.is_running) {
        espnow_master_stop();
    }

    s_port_started = false;
    return 0;
}

/**
 * @brief 写数据到端口（广播数据）
 */
static int _espnow_port_write(sb_data_port_t *port, const void *data, uint32_t size)
{
    if (!s_espnow_master.espnow_device.is_running) {
        SYS_LOG_WRN("Master not running");
        return -1;
    }

    if (data == NULL || size == 0) {
        SYS_LOG_ERR("Invalid write parameters");
        return -1;
    }

    if (size > ESPNOW_MAX_DATA_LEN) {
        SYS_LOG_ERR("Data too long: %d (max: %d)", size, ESPNOW_MAX_DATA_LEN);
        return -1;
    }

    // 广播数据
    esp_err_t ret = send_data_packet(s_espnow_broadcast_mac,
                                      ESPNOW_MSG_TYPE_DATA,
                                      (const uint8_t *)data,
                                      size);

    if (ret == ESP_OK) {
        return (int)size;
    }

    SYS_LOG_ERR("Send data failed: %d", ret);
    return -1;
}

/**
 * @brief 从端口读数据（从管道读取从机发送的数据）
 */
static int _espnow_port_read(sb_data_port_t *port, void *data, uint32_t size)
{
    if (!s_espnow_master.espnow_device.is_running) {
        SYS_LOG_WRN("Master not running");
        return -1;
    }

    if (data == NULL || size == 0) {
        SYS_LOG_ERR("Invalid read parameters");
        return -1;
    }

    // 如果未启用管道接收,直接返回0
    if (!s_espnow_master.enable_pipe_receive) {
        return 0;
    }

    if (!os_pipe_is_valid(&s_espnow_master.pipe_obj)) {
        SYS_LOG_ERR("Pipe not valid");
        return -1;
    }

    // 从管道读取数据
    int ret = os_pipe_fifo_read(&s_espnow_master.pipe_obj, data, size);

    return ret;
}

/**
 * @brief 获取端口是否已启动
 */
static bool _espnow_port_is_started(sb_data_port_t *port)
{
    return s_port_started && s_espnow_master.espnow_device.is_running;
}

/**
 * @brief 获取可读数据长度
 */
static uint32_t _espnow_port_get_rx_length(sb_data_port_t *port)
{
    if (!s_espnow_master.espnow_device.is_running) {
        return 0;
    }

    // 如果未启用管道接收,返回0
    if (!s_espnow_master.enable_pipe_receive) {
        return 0;
    }

    if (!os_pipe_is_valid(&s_espnow_master.pipe_obj)) {
        return 0;
    }

    return os_pipe_get_valid_size(&s_espnow_master.pipe_obj);
}

// 虚函数表
static const sb_data_port_vtable_t s_espnow_vtable = {
    .start = _espnow_port_start,
    .stop = _espnow_port_stop,
    .write = _espnow_port_write,
    .read = _espnow_port_read,
    .is_started = _espnow_port_is_started,
    .get_rx_length = _espnow_port_get_rx_length,
};

/**
 * @brief 绑定数据端口
 */
sb_data_port_t* espnow_master_bind_port(os_work_t *rx_resume_work)
{
    if (!s_espnow_master.espnow_device.is_initialized) {
        SYS_LOG_ERR("Master not initialized");
        return NULL;
    }

    // 初始化端口
    s_espnow_port.vtable = &s_espnow_vtable;
    s_espnow_port.data = &s_espnow_master;

    // 注册工作队列到管道（用于异步通知）
    if (rx_resume_work != NULL && s_espnow_master.enable_pipe_receive) {
        os_pipe_regist(&s_espnow_master.pipe_obj, rx_resume_work, 0);
    }

    SYS_LOG_DBG("ESPNOW Master port bound successfully");
    return &s_espnow_port;
}