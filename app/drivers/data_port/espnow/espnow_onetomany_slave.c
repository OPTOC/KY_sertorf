#include "espnow_onetomany_slave.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#ifdef CONFIG_SYS_LOG_LEVEL
#undef CONFIG_SYS_LOG_LEVEL
#endif
#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_WRN

// static const char *TAG = "ESPNOW_SLAVE";
espnow_onetomany_slave_t s_espnow_slave;

// 数据端口接口
static sb_data_port_t s_espnow_port;
static bool s_port_started = false;

// 默认广播数据
static uint8_t s_default_broadcast_data[] = "Hello from ESP-NOW Slave";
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

    // 只有在运行状态下才处理回调
    if (!s_espnow_slave.espnow_device.is_running) {
        return;
    }

    // 将接收到的数据写入管道 (只写数据部分,不包含协议头)
    if (len >= ESPNOW_HEADER_LEN && os_pipe_is_valid(&s_espnow_slave.pipe_obj)) {
        espnow_data_header_t *header = (espnow_data_header_t *)data;

        // 验证协议头
        if (header->protocol_version == ESPNOW_PROTOCOL_VERSION &&
            header->device_type == ESPNOW_DEVICE_MASTER) {

            // 提取实际数据内容 (跳过协议头)
            uint8_t *payload = (uint8_t *)data + ESPNOW_HEADER_LEN;
            uint16_t payload_len = header->data_len;

            // 写入管道
            int write_result = os_pipe_fifo_fill(&s_espnow_slave.pipe_obj, payload, payload_len);
            if (write_result != (int)payload_len) {
                SYS_LOG_WRN("Write to pipe failed, written: %d/%d", write_result, payload_len);
            }
        }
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
// 从机任务处理函数
// ============================================================================

static void slave_task(void *pvParameter)
{
    espnow_event_t evt;

    SYS_LOG_DBG("Slave task started, beginning to send data...");

    while (s_espnow_slave.espnow_device.is_running) {
        // 等待事件（发送完成或收到数据）
        if (xQueueReceive(s_espnow_slave.espnow_device.s_espnow_queue, &evt, portMAX_DELAY) == pdTRUE) {
            switch (evt.id) {
                case ESPNOW_SEND_CB:
                    {
                        espnow_event_send_cb_t *send_cb = &evt.info.send_cb;

                        if (send_cb->status == ESP_NOW_SEND_SUCCESS) {
                            SYS_LOG_DBG("Send success to "MACSTR, MAC2STR(send_cb->mac_addr));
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
                                SYS_LOG_DBG("");
                                SYS_LOG_DBG("========== Receive from Host ==========");
                                SYS_LOG_DBG("Host MAC: "MACSTR, MAC2STR(recv_cb->mac_addr));
                                SYS_LOG_DBG("Protocol Version: 0x%02X", header->protocol_version);
                                SYS_LOG_DBG("Message Type: 0x%02X", header->msg_type);
                                SYS_LOG_DBG("Sequence Number: %d", header->seq_num);
                                if (payload_len > 0) {
                                    SYS_LOG_DBG("Payload: %.*s", payload_len, payload);
                                }
                                SYS_LOG_DBG("======================================");
                                SYS_LOG_DBG("");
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
    static uint32_t slave_task_timer = 0;
    slave_task_timer = os_get_sys_time();
    static uint8_t slave_task_count = 0;
    os_thread_sleep(1000);
    while (s_espnow_slave.espnow_device.is_running)
    {
        if(os_get_sys_time() - slave_task_timer > 1000) {
            // 周期性发送广播数据（Broadcast_data_len为0时停止广播）
            if (s_espnow_slave.Broadcast_data_len > 0 &&
                s_espnow_slave.Broadcast_Cycle > 0 &&
                (slave_task_count % s_espnow_slave.Broadcast_Cycle) == 0) {
                if (send_data_packet(s_espnow_broadcast_mac, ESPNOW_MSG_TYPE_DATA,
                                            (uint8_t *)s_espnow_slave.Broadcast_data,
                                            s_espnow_slave.Broadcast_data_len) != ESP_OK) {
                        SYS_LOG_ERR("Send error");
                    }
            }
            slave_task_timer = os_get_sys_time();
            slave_task_count ++;
        }
        os_thread_sleep(1);
    }

    vTaskDelete(NULL);
}

void espnow_slave_set_broadcast_data(uint8_t *data, uint16_t len, uint8_t cycle_s)
{
    if (data == NULL || len == 0) {
        // 停止广播：清空数据并置周期为0
        memset(s_espnow_slave.Broadcast_data, 0, sizeof(s_espnow_slave.Broadcast_data));
        s_espnow_slave.Broadcast_data_len = 0;
        s_espnow_slave.Broadcast_Cycle = 0;
        printf("Broadcast stopped\n");
        return;
    }

    memset(s_espnow_slave.Broadcast_data, 0, sizeof(s_espnow_slave.Broadcast_data));
    memcpy(s_espnow_slave.Broadcast_data, data, len);
    s_espnow_slave.Broadcast_data_len = len;
    s_espnow_slave.Broadcast_Cycle = cycle_s;
    printf("Set broadcast data success, len: %d, cycle: %d\n", len, cycle_s);
}
// ESPNOW 从机函数
void espnow_slave_init(bool enable_ordinary_task)
{
    // 如果已经初始化过，不做任何事
    if (s_espnow_slave.espnow_device.is_initialized) {
        SYS_LOG_WRN("Slave already initialized");
        return;
    }

    SYS_LOG_DBG("Initializing ESP-NOW Slave...");

    // 清空结构体
    memset(&s_espnow_slave, 0, sizeof(s_espnow_slave));
    s_espnow_slave.espnow_device.is_running = false;  // 确保停止状态
    s_espnow_slave.espnow_device.is_initialized = false;  // 标记为未初始化

    // 保存配置
    s_espnow_slave.enable_ordinary_task = enable_ordinary_task;

    // 设置设备类型
    s_espnow_slave.espnow_device.device_type = ESPNOW_DEVICE_SLAVE;

    // 设置默认广播数据
    s_espnow_slave.Broadcast_Cycle = BroadcastCycle;
    memcpy(s_espnow_slave.Broadcast_data, s_default_broadcast_data, sizeof(s_default_broadcast_data));
    s_espnow_slave.Broadcast_data_len = sizeof(s_default_broadcast_data);
    // 初始化 WiFi
    wifi_espnow_init(&s_espnow_slave.espnow_device);

    // 赋值回调函数
    s_espnow_slave.espnow_device.espnow_send_cb_s = espnow_send_cb;
    s_espnow_slave.espnow_device.espnow_recv_cb_s = espnow_recv_cb;

    // 初始化 ESP-NOW (不注册回调,防止队列溢出)
    ESP_ERROR_CHECK(espnow_init(&s_espnow_slave.espnow_device));

    // 创建管道缓冲区 (2KB)
    if (os_pipe_create(&s_espnow_slave.pipe_obj, 2048) != OS_OK) {
        SYS_LOG_ERR("Create pipe failed");
        espnow_deinit(&s_espnow_slave.espnow_device);
        return;
    }

    s_espnow_slave.espnow_device.is_initialized = true;  // 标记为已初始化

    SYS_LOG_DBG("ESP-NOW Slave initialized (ready to start), ordinary_task: %s",
                enable_ordinary_task ? "enabled" : "disabled");
}

/**
 * @brief 反初始化从机（完全清理资源）
 */
void espnow_slave_deinit(void)
{
    // 先停止
    if (s_espnow_slave.espnow_device.is_running) {
        SYS_LOG_DBG("Stopping slave before deinit...");
        s_espnow_slave.espnow_device.is_running = false;
        os_thread_sleep(200);
    }

    SYS_LOG_DBG("Deinitializing ESP-NOW Slave...");

    // 删除管道
    if (os_pipe_is_valid(&s_espnow_slave.pipe_obj)) {
        os_pipe_delete(&s_espnow_slave.pipe_obj);
    }

    // 反初始化 ESP-NOW (包括删除队列、注销回调、esp_now_deinit)
    espnow_deinit(&s_espnow_slave.espnow_device);

    // 清空主机 MAC
    memset(s_espnow_slave.s_master_mac, 0, sizeof(s_espnow_slave.s_master_mac));

    // 清空设备信息
    memset(&s_espnow_slave.espnow_device, 0, sizeof(s_espnow_slave.espnow_device));

    SYS_LOG_DBG("ESP-NOW Slave deinitialized (need init before start)");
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

    // 根据配置决定是否创建 Ordinary_task
    if (s_espnow_slave.enable_ordinary_task) {
        os_thread_create(&s_espnow_slave.Ordinary_task,
                         "Ordinary_task",
                         Ordinary_task,
                         NULL,
                         2048,
                         3);
    }

    SYS_LOG_DBG("ESP-NOW Slave started");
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

    SYS_LOG_DBG("Stopping ESP-NOW Slave...");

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

    SYS_LOG_DBG("ESP-NOW Slave stopped (can restart with start)");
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

/**
 * @brief 获取 slave 实例指针
 */
espnow_onetomany_slave_t* espnow_slave_get_instance(void)
{
    return &s_espnow_slave;
}

// ============================================================================
// 数据端口接口实现
// ============================================================================

/**
 * @brief 启动数据端口
 */
static int _espnow_port_start(sb_data_port_t *port)
{
    if (!s_espnow_slave.espnow_device.is_initialized) {
        SYS_LOG_ERR("Slave not initialized");
        return -1;
    }

    if (!s_espnow_slave.espnow_device.is_running) {
        espnow_slave_start();
    }

    s_port_started = true;
    return 0;
}

/**
 * @brief 停止数据端口
 */
static int _espnow_port_stop(sb_data_port_t *port)
{
    if (s_espnow_slave.espnow_device.is_running) {
        espnow_slave_stop();
    }

    s_port_started = false;
    return 0;
}

/**
 * @brief 写数据到端口（广播数据）
 */
static int _espnow_port_write(sb_data_port_t *port, const void *data, uint32_t size)
{
    if (!s_espnow_slave.espnow_device.is_running) {
        SYS_LOG_WRN("Slave not running");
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
 * @brief 从端口读数据（从管道读取主机发送的数据）
 */
static int _espnow_port_read(sb_data_port_t *port, void *data, uint32_t size)
{
    if (!s_espnow_slave.espnow_device.is_running) {
        SYS_LOG_WRN("Slave not running");
        return -1;
    }

    if (data == NULL || size == 0) {
        SYS_LOG_ERR("Invalid read parameters");
        return -1;
    }

    if (!os_pipe_is_valid(&s_espnow_slave.pipe_obj)) {
        SYS_LOG_ERR("Pipe not valid");
        return -1;
    }

    // 从管道读取数据
    int ret = os_pipe_fifo_read(&s_espnow_slave.pipe_obj, data, size);

    return ret;
}

/**
 * @brief 获取端口是否已启动
 */
static bool _espnow_port_is_started(sb_data_port_t *port)
{
    return s_port_started && s_espnow_slave.espnow_device.is_running;
}

/**
 * @brief 获取可读数据长度
 */
static uint32_t _espnow_port_get_rx_length(sb_data_port_t *port)
{
    if (!s_espnow_slave.espnow_device.is_running) {
        return 0;
    }

    if (!os_pipe_is_valid(&s_espnow_slave.pipe_obj)) {
        return 0;
    }

    return os_pipe_get_valid_size(&s_espnow_slave.pipe_obj);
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
sb_data_port_t* espnow_slave_bind_port(os_work_t *rx_resume_work)
{
    if (!s_espnow_slave.espnow_device.is_initialized) {
        SYS_LOG_ERR("Slave not initialized");
        return NULL;
    }

    // 初始化端口
    s_espnow_port.vtable = &s_espnow_vtable;
    s_espnow_port.data = &s_espnow_slave;

    // 注册工作队列到管道（用于异步通知）
    if (rx_resume_work != NULL) {
        os_pipe_regist(&s_espnow_slave.pipe_obj, rx_resume_work, 0);
    }

    SYS_LOG_DBG("ESPNOW port bound successfully");
    return &s_espnow_port;
}