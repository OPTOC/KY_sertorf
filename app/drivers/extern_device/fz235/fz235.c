/**
 * @file fz235.c
 * @brief FZ235 电子负载设备驱动实现
 * @version 1.0
 * @date 2026-03-30
 */

#include "fz235.h"
#include "drivers/data_port/sb_data_port.h"
#include "drivers/data_port/ch9434/ch9434_port.h"
#include "drivers/extern_device/ch9434/ch9434.h"
#include "os/os.h"
#include "sys_log.h"
#include <string.h>
#include <stdio.h>

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
#define SYS_LOG_DOMAIN "FZ235"

/* ============================================================================
 * 内部数据结构
 * ============================================================================ */

/**
 * @brief 设备内部数据
 */
typedef struct {
    sb_data_port_t *data_port;      /* 数据端口（UART） */
    os_thread_t rx_thread;          /* 接收处理线程 */
    bool rx_thread_running;         /* 线程运行标志 */
    os_mutex_t lock;                /* 互斥锁 */
    uint8_t rx_buffer[256];         /* 接收缓冲区 */
    uint16_t rx_index;              /* 接收索引 */
    os_time_t last_rx_time;         /* 上次接收时间 */
    bool response_pending;          /* 等待响应标志 */
    char response_buffer[128];      /* 响应缓冲区 */
    uint32_t response_length;       /* 响应长度 */
} fz235_internal_t;

/**
 * @brief 设备管理器
 */
typedef struct {
    fz235_device_t *devices[FZ235_MAX_DEVICES];
    uint8_t device_count;
    os_mutex_t lock;
} fz235_device_manager_t;

/* ============================================================================
 * 全局变量
 * ============================================================================ */

static fz235_device_manager_t s_manager = {0};

/* ============================================================================
 * 内部函数声明
 * ============================================================================ */

static void _fz235_rx_work_handler(void *arg);
static int _fz235_parse_realtime_data(fz235_device_t *device, const char *data, uint16_t len);
static int _fz235_parse_response(fz235_device_t *device, const char *data, uint16_t len);
static fz235_protect_type_t _fz235_parse_protection_type(const char *str);
static void _fz235_notify_callback(fz235_device_t *device);

/* ============================================================================
 * 内部函数实现
 * ============================================================================ */

/**
 * @brief 解析保护类型字符串
 */
static fz235_protect_type_t _fz235_parse_protection_type(const char *str)
{
    if (strstr(str, "OVP") || strstr(str, "ovp")) {
        return FZ235_PROTECT_OVP;
    } else if (strstr(str, "OCP") || strstr(str, "ocp")) {
        return FZ235_PROTECT_OCP;
    } else if (strstr(str, "OPP") || strstr(str, "opp")) {
        return FZ235_PROTECT_OPP;
    } else if (strstr(str, "LVP") || strstr(str, "lvp")) {
        return FZ235_PROTECT_LVP;
    } else if (strstr(str, "OAH") || strstr(str, "oah")) {
        return FZ235_PROTECT_OAH;
    } else if (strstr(str, "OHP") || strstr(str, "ohp")) {
        return FZ235_PROTECT_OHP;
    } else if (strstr(str, "OTP") || strstr(str, "otp")) {
        return FZ235_PROTECT_OTP;
    }
    return (fz235_protect_type_t)-1;
}

/**
 * @brief 判断数据类型
 * @return 0=未知, 1=实时数据, 2=命令响应, 3=保护触发
 */
static int _fz235_identify_data_type(const char *data, uint16_t len)
{
    if (!data || len == 0) {
        return 0;
    }
    /* 检查是否是实时数据：包含 V, A, Ah 等特征 */
    if (strstr(data, "V,") && (strstr(data, "A,") || strstr(data, "Ah"))) {
        return 1; /* 实时数据 */
    }
    /* 检查是否是命令响应：success 或 fail */
    if (strncasecmp(data, FZ235_RESPONSE_SUCCESS, strlen(FZ235_RESPONSE_SUCCESS)) == 0) {
        return 2; /* 命令响应 - 成功 */
    }
    if (strncasecmp(data, FZ235_RESPONSE_FAIL, strlen(FZ235_RESPONSE_FAIL)) == 0) {
        return 2; /* 命令响应 - 失败 */
    }

    /* 检查是否是保护触发消息 */
    if (strstr(data, "OVP") || strstr(data, "ovp") ||
        strstr(data, "OCP") || strstr(data, "ocp") ||
        strstr(data, "OPP") || strstr(data, "opp") ||
        strstr(data, "LVP") || strstr(data, "lvp") ||
        strstr(data, "OAH") || strstr(data, "oah") ||
        strstr(data, "OHP") || strstr(data, "ohp") ||
        strstr(data, "OTP") || strstr(data, "otp")) {
        return 3; /* 保护触发 */
    }

    return 0; /* 未知类型 */
}

/**
 * @brief 解析实时数据
 * 数据格式: xx.xxV,x.xxA,x.xxxAh,xx.xxW
 */
static int _fz235_parse_realtime_data(fz235_device_t *device, const char *data, uint16_t len)
{
    float voltage = 0, current = 0, capacity = 0, power = 0;
    int parsed = 0;

    /* 尝试解析标准格式: xx.xxV,x.xxA,x.xxxAh,xx.xxW */
    parsed = sscanf(data, "%fV,%fA,%fAh,%f", &voltage, &current, &capacity, &power);

    if (parsed >= 4) {
        /* 成功解析所有4个参数 */
        device->realtime_data.voltage = voltage;
        device->realtime_data.current = current;
        device->realtime_data.capacity = capacity;
        device->realtime_data.power = power;
        device->realtime_data.is_valid = true;

        SYS_LOG_DBG("Device %d: %.2fV, %.3fA, %.3fAh, %.2fW",
                    device->device_id, voltage, current, capacity, power);

        /* 通知回调函数 */
        _fz235_notify_callback(device);
        return 0;
    } else if (parsed == 0) {
        /* 可能是保护触发消息 */
        fz235_protect_type_t type = _fz235_parse_protection_type(data);
        if ((int)type >= 0 && device->protect_callback) {
            SYS_LOG_WRN("Device %d: Protection triggered: %s", device->device_id, data);
            device->protect_callback(device, type, device->callback_user_data);
        }
        return -1;
    }

    return -1;
}

/**
 * @brief 解析响应消息
 */
static int _fz235_parse_response(fz235_device_t *device, const char *data, uint16_t len)
{
    fz235_internal_t *internal = (fz235_internal_t *)device->internal_data;

    /* 检查是否是成功响应 - 兼容设备拼写错误 "sucess" */
    if (strncasecmp(data, FZ235_RESPONSE_SUCCESS, strlen(FZ235_RESPONSE_SUCCESS)) == 0) {
        strncpy(internal->response_buffer, FZ235_RESPONSE_SUCCESS, sizeof(internal->response_buffer) - 1);
        internal->response_length = strlen(FZ235_RESPONSE_SUCCESS);
        internal->response_pending = false;
        return 0;
    }

    /* 检查是否是失败响应 */
    if (strncasecmp(data, FZ235_RESPONSE_FAIL, strlen(FZ235_RESPONSE_FAIL)) == 0) {
        strncpy(internal->response_buffer, FZ235_RESPONSE_FAIL, sizeof(internal->response_buffer) - 1);
        internal->response_length = strlen(FZ235_RESPONSE_FAIL);
        internal->response_pending = false;
        return -1;
    }

    /* 其他数据保存到响应缓冲区 */
    uint16_t copy_len = (len < sizeof(internal->response_buffer) - 1) ?
                        len : sizeof(internal->response_buffer) - 1;
    strncpy(internal->response_buffer, data, copy_len);
    internal->response_buffer[copy_len] = '\0';
    internal->response_length = copy_len;
    internal->response_pending = false;

    return 0;
}

/**
 * @brief 接收数据处理线程（独立运行，不会被Shell阻塞）
 */
static void _fz235_rx_work_handler(void *arg)
{
    fz235_device_t *device = (fz235_device_t *)arg;
    if (!device || !device->internal_data) {
        SYS_LOG_WRN("FZ235 device NULL");
        return;
    }

    fz235_internal_t *internal = (fz235_internal_t *)device->internal_data;

    SYS_LOG_INF("RX thread started for device %d", device->device_id);

    while(1)
    {
        // /* 线程循环：持续读取UART数据 */
        while (internal->rx_thread_running && sb_data_port_is_started(internal->data_port)) {
            uint8_t buf[128];
            int r_size = sb_data_port_read(internal->data_port, buf, sizeof(buf) - 1, 0);

            if (r_size > 0) {
                os_mutex_lock(&internal->lock, OS_WAIT_FOREVER);
                buf[r_size] = '\0';
                SYS_LOG_DBG("Device %d size: %d received: %s ", device->device_id, r_size, (char *)buf);

                /* 逐字节处理，查找完整的数据帧
                 * 注意：命令响应 "sucess"/"fail" 可能跨多个数据包到达，
                 * 需要在累积过程中实时检测，避免响应丢失导致超时 */
                for (int i = 0; i < r_size; i++) {
                    uint8_t ch = buf[i];

                    /* 跳过换行符，继续处理已有数据 */
                    if (ch == '\n' || ch == '\r') {
                        if (internal->rx_index > 0) {
                            internal->rx_buffer[internal->rx_index] = '\0';
                            /* 在累积缓冲区中实时检测命令响应 */
                            if (strncasecmp((char *)internal->rx_buffer,
                                           FZ235_RESPONSE_SUCCESS,
                                           strlen(FZ235_RESPONSE_SUCCESS)) == 0) {
                                /* 命令响应已完整（实时数据帧可能也以换行结束，同一处理） */
                                _fz235_parse_response(device, (char *)internal->rx_buffer,
                                                    internal->rx_index);
                            } else {
                                /* 实时数据或保护消息 */
                                int data_type = _fz235_identify_data_type(
                                    (char *)internal->rx_buffer, internal->rx_index);

                                switch (data_type) {
                                    case 1: /* 实时数据 */
                                        _fz235_parse_realtime_data(device, (char *)internal->rx_buffer,
                                                                internal->rx_index);
                                        break;

                                    case 3: /* 保护触发 */
                                        if (device->protect_callback) {
                                            fz235_protect_type_t type = _fz235_parse_protection_type(
                                                (char *)internal->rx_buffer);
                                            if ((int)type >= 0) {
                                                SYS_LOG_WRN("Device %d: Protection triggered: %s",
                                                        device->device_id, (char *)internal->rx_buffer);
                                                device->protect_callback(device, type,
                                                                    device->callback_user_data);
                                            }
                                        }
                                        break;

                                    default:
                                        break;
                                }
                            }
                            internal->rx_index = 0;
                        }
                    } else {
                        /* 累积数据到缓冲区，同时实时检测命令响应 "sucess"/"fail" 的开头字符
                 * 如果累积过程中已包含完整响应，立即处理（即使还没遇到换行符） */
                if (internal->rx_index < sizeof(internal->rx_buffer) - 1) {
                    internal->rx_buffer[internal->rx_index++] = ch;
                }
                /* 检测命令响应是否已完整（累积过程中实时检测，无需等换行符）
                 * 响应 "sucess" 长度=5，逐字符累积时一旦 >=5 就检查
                 * 响应 "fail" 长度=4，逐字符累积时一旦 >=4 就检查 */
                if (internal->response_pending && internal->rx_index >= strlen(FZ235_RESPONSE_SUCCESS)) {
                    internal->rx_buffer[internal->rx_index] = '\0';
                    if (strncasecmp((char *)internal->rx_buffer,
                                   FZ235_RESPONSE_SUCCESS,
                                   strlen(FZ235_RESPONSE_SUCCESS)) == 0) {
                        /* 响应已完整，立即处理 */
                        _fz235_parse_response(device, (char *)internal->rx_buffer,
                                            internal->rx_index);
                        internal->rx_index = 0;
                    }
                }
                /* 缓冲区满时强制重置（防止异常数据卡死） */
                if (internal->rx_index >= sizeof(internal->rx_buffer) - 1) {
                    internal->rx_index = 0;
                }
                    }
                }

                os_mutex_unlock(&internal->lock);
            }
        
        /* 短暂休眠避免CPU空转 */
        os_thread_sleep(10);
        }
    }

    SYS_LOG_INF("RX thread stopped for device %d", device->device_id);
}

/**
 * @brief 通知数据回调
 */
static void _fz235_notify_callback(fz235_device_t *device)
{
    if (device && device->data_callback) {
        device->data_callback(device, device->callback_user_data);
    }
}

/* ============================================================================
 * API 接口实现 - 基础控制
 * ============================================================================ */

int fz235_init(fz235_device_t *device, const fz235_config_t *config)
{
    if (!device || !config) {
        return FZ235_ERR_INVALID_PARAM;
    }

    if (device->is_initialized) {
        SYS_LOG_WRN("Device already initialized");
        return FZ235_ERR_ALREADY_INIT;
    }

    /* 保存 device_id，因为 memset 会清零它 */
    uint8_t saved_device_id = device->device_id;

    /* 清零设备结构 */
    memset(device, 0, sizeof(fz235_device_t));

    /* 恢复 device_id */
    device->device_id = saved_device_id;

    /* 分配内部数据 */
    fz235_internal_t *internal = (fz235_internal_t *)calloc(1, sizeof(fz235_internal_t));
    if (!internal) {
        SYS_LOG_WRN("Failed to allocate internal data");
        return FZ235_ERR_NO_MEMORY;
    }

    /* 创建互斥锁 */
    if (os_mutex_create(&internal->lock) != OS_OK) {
        free(internal);
        return FZ235_ERR_NO_MEMORY;
    }

    /* 绑定 CH9434 端口 */
    ch9434_device_t *ch9434_dev = ch9434_manager_get_device(config->ch9434_device_id);
    if (!ch9434_dev || !ch9434_dev->is_initialized) {
        SYS_LOG_WRN("CH9434 device %d not initialized", config->ch9434_device_id);
        os_mutex_delete(&internal->lock);
        free(internal);
        return FZ235_ERR_DEVICE_NOT_FOUND;
    }

    internal->data_port = sb_ch9434_port_bind(
        ch9434_dev,
        config->uart_ch,
        config->baudrate > 0 ? config->baudrate : FZ235_DEFAULT_BAUDRATE,
        config->buffer_size > 0 ? config->buffer_size : FZ235_DEFAULT_BUFFER_SIZE,
        config->frame_timeout_ms,
        NULL
    );

    if (!internal->data_port) {
        SYS_LOG_WRN("Failed to bind UART port");
        os_mutex_delete(&internal->lock);
        free(internal);
        return FZ235_ERR_COMM_FAIL;
    }

    /* 启动数据端口 */
    if (sb_data_port_start(internal->data_port) != 0) {
        SYS_LOG_WRN("Failed to start data port");
        sb_ch9434_port_unbind(internal->data_port);
        os_mutex_delete(&internal->lock);
        free(internal);
        return FZ235_ERR_COMM_FAIL;
    }

    /* 初始化设备结构 */
    device->internal_data = internal;
    device->is_initialized = true;
    device->is_uploading = false;
    device->is_loading = false;

    /* 创建接收线程 - 独立线程不会被Shell阻塞 */
    internal->rx_thread_running = true;
    char thread_name[32];
    snprintf(thread_name, sizeof(thread_name), "fz235_rx_%d", device->device_id);
    if (os_thread_create(&internal->rx_thread, thread_name, _fz235_rx_work_handler,
                         device, 4096, OS_PRIORITY_NORMAL) != OS_OK) {
        SYS_LOG_WRN("Failed to create RX thread");
        sb_data_port_stop(internal->data_port);
        sb_ch9434_port_unbind(internal->data_port);
        os_mutex_delete(&internal->lock);
        free(internal);
        return FZ235_ERR_NO_MEMORY;
    }

    /* 初始化保护参数默认值 */
    device->protection.lvp = 0.0f;
    device->protection.ovp = 30.0f;
    device->protection.ocp = 10.0f;
    device->protection.opp = 200.0f;
    device->protection.oah = 100.0f;
    device->protection.ohp_hour = 10;
    device->protection.ohp_min = 0;

    SYS_LOG_INF("Device initialized (CH9434%d, CH%d, %lu baud)",
                config->ch9434_device_id, config->uart_ch, (unsigned long)config->baudrate);

    return FZ235_OK;
}

void fz235_deinit(fz235_device_t *device)
{
    if (!device || !device->is_initialized) {
        return;
    }

    fz235_internal_t *internal = (fz235_internal_t *)device->internal_data;
    if (internal) {
        /* 停止设备 */
        fz235_stop(device);
        fz235_load_off(device);

        /* 停止接收线程 */
        if (internal->rx_thread_running) {
            internal->rx_thread_running = false;
            /* 等待线程退出（最多等待500ms） */
            os_time_t start = os_get_sys_time();
            while ((os_get_sys_time() - start) < 500) {
                if (!os_thread_is_valid(&internal->rx_thread)) {
                    break;
                }
                os_thread_sleep(10);
            }
            /* 删除线程 */
            os_thread_delete(&internal->rx_thread);
        }

        /* 停止数据端口 */
        if (internal->data_port) {
            sb_data_port_stop(internal->data_port);
            sb_ch9434_port_unbind(internal->data_port);
        }

        /* 删除互斥锁 */
        os_mutex_delete(&internal->lock);

        /* 释放内存 */
        free(internal);
    }

    device->is_initialized = false;
    device->internal_data = NULL;

    SYS_LOG_INF("Device deinitialized");
}

int fz235_start(fz235_device_t *device)
{
    if (!device || !device->is_initialized) {
        return FZ235_ERR_NOT_INITIALIZED;
    }

    int ret = fz235_cmd_start(device);
    if (ret == FZ235_OK) {
        device->is_uploading = true;
        SYS_LOG_INF("Device %d: Data upload started", device->device_id);
    }

    return ret;
}

int fz235_stop(fz235_device_t *device)
{
    if (!device || !device->is_initialized) {
        return FZ235_ERR_NOT_INITIALIZED;
    }

    int ret = fz235_cmd_stop(device);
    if (ret == FZ235_OK) {
        device->is_uploading = false;
        SYS_LOG_INF("Device %d: Data upload stopped", device->device_id);
    }

    return ret;
}

/* ============================================================================
 * API 接口实现 - 负载控制
 * ============================================================================ */

int fz235_load_on(fz235_device_t *device)
{
    if (!device || !device->is_initialized) {
        return FZ235_ERR_NOT_INITIALIZED;
    }

    int ret = fz235_cmd_on(device);
    if (ret == FZ235_OK) {
        device->is_loading = true;
        SYS_LOG_INF("Device %d: Load enabled", device->device_id);
    }

    return ret;
}

int fz235_load_off(fz235_device_t *device)
{
    if (!device || !device->is_initialized) {
        return FZ235_ERR_NOT_INITIALIZED;
    }

    int ret = fz235_cmd_off(device);
    if (ret == FZ235_OK) {
        device->is_loading = false;
        SYS_LOG_INF("Device %d: Load disabled", device->device_id);
    }

    return ret;
}

/* ============================================================================
 * API 接口实现 - 命令发送
 * ============================================================================ */

int fz235_send_command(fz235_device_t *device,
                        const char *cmd,
                        char *response,
                        uint32_t resp_size,
                        uint32_t timeout_ms)
{
    if (!device || !device->is_initialized || !cmd) {
        return FZ235_ERR_INVALID_PARAM;
    }

    fz235_internal_t *internal = (fz235_internal_t *)device->internal_data;
    if (!internal || !internal->data_port) {
        return FZ235_ERR_NOT_INITIALIZED;
    }

    /* 超时重试次数（避免无限重试） */
#define FZ235_SEND_RETRY_MAX  2

    for (int retry = 0; retry <= FZ235_SEND_RETRY_MAX; retry++) {
        os_mutex_lock(&internal->lock, OS_WAIT_FOREVER);

        /* 清空响应缓冲区，重置响应状态 */
        memset(internal->response_buffer, 0, sizeof(internal->response_buffer));
        internal->response_pending = true;
        internal->response_length = 0;

        /* 在实时数据上传期间（多设备同时竞争 SPI），发送前短暂休眠减少碰撞概率 */
        os_thread_sleep(5);

        /* 发送命令（可重试一次） */
        int ret = sb_data_port_write(internal->data_port, cmd, strlen(cmd), 0);
        if (ret <= 0) {
            SYS_LOG_WRN("Device %d: Failed to send command: %s, retrying...", device->device_id, cmd);
            os_thread_sleep(50);
            ret = sb_data_port_write(internal->data_port, cmd, strlen(cmd), 0);
            if (ret <= 0) {
                SYS_LOG_WRN("Device %d: Send command failed again: %s", device->device_id, cmd);
                internal->response_pending = false;
                os_mutex_unlock(&internal->lock);
                return FZ235_ERR_COMM_FAIL;
            }
        }

        SYS_LOG_DBG("Device %d: Sent command: %s", device->device_id, cmd);
        os_mutex_unlock(&internal->lock);

        /* 等待响应 - 独立 RX 线程在后台接收并处理数据
         * 在轮询等待期间让出 CPU，减少与 RX 线程的竞争 */
        os_time_t start_time = os_get_sys_time();
        bool got_response = false;

        while (1) {
            os_mutex_lock(&internal->lock, OS_WAIT_FOREVER);
            if (!internal->response_pending) {
                /* 响应已到达（由 RX 线程通过 _fz235_parse_response 设置） */
                got_response = true;
                os_mutex_unlock(&internal->lock);
                break;
            }
            if (os_get_sys_time() - start_time >= timeout_ms) {
                /* 超时了，但不要立即返回。
                 * 可能存在竞态：超时检查通过后，RX 线程刚好收到响应。
                 * 这种情况极少发生，通过重试解决。 */
                SYS_LOG_WRN("Device %d: Command timeout (cmd=%s, retry=%d/%d)",
                            device->device_id, cmd, retry, FZ235_SEND_RETRY_MAX);
                internal->response_pending = false;
                os_mutex_unlock(&internal->lock);
                break;  /* 退出等待循环，由外层 for 决定是否重试 */
            }
            os_mutex_unlock(&internal->lock);
            os_thread_sleep(20);  /* 短暂休眠让出 CPU */
        }

        /* 收到响应则处理并返回 */
        if (got_response) {
            os_mutex_lock(&internal->lock, OS_WAIT_FOREVER);

            /* 复制响应到用户缓冲区 */
            if (response && resp_size > 0) {
                uint32_t copy_len = (internal->response_length < resp_size - 1) ?
                                    internal->response_length : resp_size - 1;
                strncpy(response, internal->response_buffer, copy_len);
                response[copy_len] = '\0';
            }

            /* 检查响应是否成功 */
            ret = (strncasecmp(internal->response_buffer, FZ235_RESPONSE_SUCCESS,
                               strlen(FZ235_RESPONSE_SUCCESS)) == 0) ? FZ235_OK : FZ235_ERR_COMM_FAIL;

            os_mutex_unlock(&internal->lock);
            return ret;
        }

        /* 超时：准备重试。短暂休眠让设备准备好接收下一条命令 */
        os_thread_sleep(50);
    }

    /* 全部重试耗尽，仍然超时 */
    SYS_LOG_WRN("Device %d: Command failed after %d retries: %s",
                device->device_id, FZ235_SEND_RETRY_MAX + 1, cmd);
    return FZ235_ERR_TIMEOUT;
}

/* ============================================================================
 * API 接口实现 - 参数设置
 * ============================================================================ */

int fz235_set_current(fz235_device_t *device, float current)
{
    if (!device || !device->is_initialized) {
        return FZ235_ERR_NOT_INITIALIZED;
    }

    char cmd[32];
    snprintf(cmd, sizeof(cmd), "%1.2fA", current);

    device->protection.ocp = current; /* 保存设置值 */
    return fz235_send_command(device, cmd, NULL, 0, FZ235_CMD_TIMEOUT_MS);
}

int fz235_set_lvp(fz235_device_t *device, float voltage)
{
    if (!device || !device->is_initialized) {
        return FZ235_ERR_NOT_INITIALIZED;
    }

    char cmd[32];
    snprintf(cmd, sizeof(cmd), "LVP:%.1f", voltage);

    device->protection.lvp = voltage;
    return fz235_send_command(device, cmd, NULL, 0, FZ235_CMD_TIMEOUT_MS);
}

int fz235_set_ovp(fz235_device_t *device, float voltage)
{
    if (!device || !device->is_initialized) {
        return FZ235_ERR_NOT_INITIALIZED;
    }

    char cmd[32];
    snprintf(cmd, sizeof(cmd), "OVP:%.1f", voltage);

    device->protection.ovp = voltage;
    return fz235_send_command(device, cmd, NULL, 0, FZ235_CMD_TIMEOUT_MS);
}

int fz235_set_ocp(fz235_device_t *device, float current)
{
    if (!device || !device->is_initialized) {
        return FZ235_ERR_NOT_INITIALIZED;
    }

    char cmd[32];
    snprintf(cmd, sizeof(cmd), "OCP:%.2f", current);

    device->protection.ocp = current;
    return fz235_send_command(device, cmd, NULL, 0, FZ235_CMD_TIMEOUT_MS);
}

int fz235_set_opp(fz235_device_t *device, float power)
{
    if (!device || !device->is_initialized) {
        return FZ235_ERR_NOT_INITIALIZED;
    }

    char cmd[32];
    snprintf(cmd, sizeof(cmd), "OPP:%.2f", power);

    device->protection.opp = power;
    return fz235_send_command(device, cmd, NULL, 0, FZ235_CMD_TIMEOUT_MS);
}

int fz235_set_oah(fz235_device_t *device, float capacity)
{
    if (!device || !device->is_initialized) {
        return FZ235_ERR_NOT_INITIALIZED;
    }

    char cmd[32];
    snprintf(cmd, sizeof(cmd), "OAH:%.3f", capacity);

    device->protection.oah = capacity;
    return fz235_send_command(device, cmd, NULL, 0, FZ235_CMD_TIMEOUT_MS);
}

int fz235_set_ohp(fz235_device_t *device, uint16_t hour, uint16_t minute)
{
    if (!device || !device->is_initialized) {
        return FZ235_ERR_NOT_INITIALIZED;
    }

    char cmd[32];
    snprintf(cmd, sizeof(cmd), "OHP:%d:%d", hour, minute);

    device->protection.ohp_hour = hour;
    device->protection.ohp_min = minute;
    return fz235_send_command(device, cmd, NULL, 0, FZ235_CMD_TIMEOUT_MS);
}

/* ============================================================================
 * API 接口实现 - 数据获取
 * ============================================================================ */

const fz235_realtime_data_t* fz235_get_realtime_data(fz235_device_t *device)
{
    if (!device || !device->is_initialized) {
        return NULL;
    }

    return &device->realtime_data;
}

const fz235_protection_t* fz235_get_protection(fz235_device_t *device)
{
    if (!device || !device->is_initialized) {
        return NULL;
    }

    return &device->protection;
}

void fz235_set_callback(fz235_device_t *device,
                        fz235_data_callback_t callback,
                        void *user_data)
{
    if (!device) {
        return;
    }

    device->data_callback = callback;
    device->callback_user_data = user_data;
}

void fz235_set_protect_callback(fz235_device_t *device,
                                 fz235_protect_callback_t callback,
                                 void *user_data)
{
    if (!device) {
        return;
    }

    device->protect_callback = callback;
    device->callback_user_data = user_data;
}

bool fz235_is_initialized(fz235_device_t *device)
{
    return (device && device->is_initialized);
}

bool fz235_is_uploading(fz235_device_t *device)
{
    return (device && device->is_uploading);
}

bool fz235_is_loading(fz235_device_t *device)
{
    return (device && device->is_loading);
}

/* ============================================================================
 * 设备管理器实现
 * ============================================================================ */

void fz235_manager_init(void)
{
    static bool is_initialized = false;

    if (is_initialized) {
        return;
    }

    memset(&s_manager, 0, sizeof(s_manager));
    os_mutex_create(&s_manager.lock);
    is_initialized = true;

    SYS_LOG_INF("Device manager initialized");
}

int fz235_manager_register_device(const fz235_config_t *config)
{
    if (!config) {
        return FZ235_ERR_INVALID_PARAM;
    }

    os_mutex_lock(&s_manager.lock, OS_WAIT_FOREVER);

    /* 查找空闲槽位 */
    int device_id = -1;
    for (int i = 0; i < FZ235_MAX_DEVICES; i++) {
        if (s_manager.devices[i] == NULL) {
            device_id = i;
            break;
        }
    }

    if (device_id < 0) {
        os_mutex_unlock(&s_manager.lock);
        SYS_LOG_WRN("No free device slot");
        return FZ235_ERR_MAX_DEVICES;
    }

    /* 分配设备实例 */
    fz235_device_t *device = (fz235_device_t *)calloc(1, sizeof(fz235_device_t));
    if (!device) {
        os_mutex_unlock(&s_manager.lock);
        return FZ235_ERR_NO_MEMORY;
    }

    /* 先设置设备ID，这样 fz235_init 可以创建唯一命名的线程 */
    device->device_id = device_id;

    /* 初始化设备 */
    int ret = fz235_init(device, config);
    if (ret != FZ235_OK) {
        free(device);
        os_mutex_unlock(&s_manager.lock);
        return ret;
    }

    s_manager.devices[device_id] = device;
    s_manager.device_count++;

    os_mutex_unlock(&s_manager.lock);

    SYS_LOG_INF("Device %d registered", device_id);
    return device_id;
}

fz235_device_t* fz235_manager_get_device(uint8_t device_id)
{
    if (device_id >= FZ235_MAX_DEVICES) {
        return NULL;
    }

    os_mutex_lock(&s_manager.lock, OS_WAIT_FOREVER);
    fz235_device_t *device = s_manager.devices[device_id];
    os_mutex_unlock(&s_manager.lock);

    return device;
}

int fz235_manager_unregister_device(uint8_t device_id)
{
    if (device_id >= FZ235_MAX_DEVICES) {
        return FZ235_ERR_DEVICE_NOT_FOUND;
    }

    os_mutex_lock(&s_manager.lock, OS_WAIT_FOREVER);

    fz235_device_t *device = s_manager.devices[device_id];
    if (!device) {
        os_mutex_unlock(&s_manager.lock);
        return FZ235_ERR_DEVICE_NOT_FOUND;
    }

    /* 反初始化设备 */
    fz235_deinit(device);
    free(device);

    s_manager.devices[device_id] = NULL;
    s_manager.device_count--;

    os_mutex_unlock(&s_manager.lock);

    SYS_LOG_INF("Device %d unregistered", device_id);
    return FZ235_OK;
}

uint8_t fz235_manager_get_device_count(void)
{
    os_mutex_lock(&s_manager.lock, OS_WAIT_FOREVER);
    uint8_t count = s_manager.device_count;
    os_mutex_unlock(&s_manager.lock);
    return count;
}
