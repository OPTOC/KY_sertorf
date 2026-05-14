/**
 * @file ch9434_port.c
 * @brief CH9434 sb_data_port 适配层实现
 * @version 1.1
 * @date 2026-05-14
 *
 * 实现 CH9434 UART 通道到 sb_data_port 接口的适配，
 * 参考 uart_port.c 的实现模式。
 */

#include "ch9434_port.h"
#include "drivers/data_port/sb_data_port.h"
#include "sys_log.h"
#include "os/os.h"
#include <string.h>

#define CONFIG_SYS_LOG_DUMP_ON 0
#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_WRN
#define SYS_LOG_DOMAIN "CH9434_PORT"

#define CH9434_PORT_IN_TASK_STK_SIZE 4096

/** @brief CH9434 端口最大数量 (每设备 4 路) */
#define CH9434_MAX_PORTS 8

typedef struct {
    uint16_t size;
    uint8_t data[0];
} __fifo_data_t;

typedef struct {
    /* CH9434 相关 */
    ch9434_device_t *device;
    uint8_t uart_ch;

    /* 配置 */
    uint32_t baudrate;
    uint16_t buffer_size;
    uint8_t frame_ms;
    os_work_t *rx_resume_work;

    /* 接收相关 */
    os_thread_t rx_thread_hdl;
    bool rx_thread_running;
    volatile uint16_t buffer_used;
    union {
        os_pipe_t rx_pipe;
        os_fifo_t rx_fifo;
    };
} __ch9434_data_t;

/* ============================================================================
 * 静态变量
 * ============================================================================ */

static sb_data_port_t s_ch9434_port[CH9434_MAX_PORTS];
static __ch9434_data_t s_ch9434_data[CH9434_MAX_PORTS];
static uint8_t s_port_count = 0;

/* ============================================================================
 * vtable 函数声明
 * ============================================================================ */

static int _ch9434_port_start(sb_data_port_t *port);
static int _ch9434_port_stop(sb_data_port_t *port);
static int _ch9434_port_write(sb_data_port_t *port, const void *data, uint32_t size);
static int _ch9434_port_read(sb_data_port_t *port, void *data, uint32_t size);
static bool _ch9434_port_is_start(sb_data_port_t *port);
static uint32_t _ch9434_port_get_rx_length(sb_data_port_t *port);

/* ============================================================================
 * vtable 定义
 * ============================================================================ */

static sb_data_port_vtable_t const s_ch9434_vtable = {
    .start = _ch9434_port_start,
    .stop = _ch9434_port_stop,
    .write = _ch9434_port_write,
    .read = _ch9434_port_read,
    .is_started = _ch9434_port_is_start,
    .get_rx_length = _ch9434_port_get_rx_length,
};

/* ============================================================================
 * 接收线程
 * ============================================================================ */

/**
 * @brief CH9434 接收线程 (轮询模式)
 * @param params sb_data_port_t 指针
 */
static void _ch9434_rx_thread(void *params)
{
    sb_data_port_t *port = (sb_data_port_t *)params;
    __ch9434_data_t *ch9434_data = port->data;

    const uint32_t TMP_BUF_LEN = 256;
    uint8_t tmp_buffer[TMP_BUF_LEN];
    uint16_t recv_total = 0;
    os_time_t rx_time = 0;

    while (ch9434_data->rx_thread_running) {
        /* 查询接收 FIFO 长度 */
        uint16_t rx_len = ch9434_uart_get_rx_fifo_len(ch9434_data->device, ch9434_data->uart_ch);

        if (rx_len > 0) {
            uint16_t to_read = rx_len > TMP_BUF_LEN ? TMP_BUF_LEN : rx_len;

            int ret = ch9434_uart_get_rx_fifo_data(ch9434_data->device, ch9434_data->uart_ch,
                                                   tmp_buffer, to_read);

            if (ret == CH9434_OK && to_read > 0) {
                if (ch9434_data->frame_ms == 0) {
                    /* 流模式：写入管道 */
                    uint8_t *p = tmp_buffer;
                    int remaining = to_read;
                    for (int i = 0; i < 100 && remaining > 0; i++) {
                        int written = os_pipe_fifo_fill(&ch9434_data->rx_pipe, p, remaining);
                        p = &p[written];
                        remaining -= written;
                        if (remaining > 0) {
                            os_thread_sleep(10);
                        }
                    }
                } else {
                    /* 帧模式：累积到临时缓冲区 */
                    if (recv_total + to_read <= TMP_BUF_LEN) {
                        memcpy(&tmp_buffer[recv_total], tmp_buffer, to_read);
                    }
                    recv_total += to_read;
                    if (recv_total >= TMP_BUF_LEN) {
                        rx_time = os_get_sys_time() - ch9434_data->frame_ms - 1;
                    } else {
                        rx_time = os_get_sys_time();
                    }
                }
            }
        }

        /* 帧模式超时检测 */
        if (ch9434_data->frame_ms > 0 && recv_total > 0) {
            if (os_get_sys_time() - rx_time > ch9434_data->frame_ms) {
                while (ch9434_data->buffer_used >= ch9434_data->buffer_size) {
                    os_thread_sleep(1);
                }

                __fifo_data_t *fifo_data = os_fifo_alloc(sizeof(__fifo_data_t) + recv_total);
                if (fifo_data) {
                    os_scheduler_suspend();
                    ch9434_data->buffer_used += recv_total + sizeof(((__fifo_data_t *)0)->size);
                    os_scheduler_resume();

                    fifo_data->size = recv_total;
                    memcpy(fifo_data->data, tmp_buffer, recv_total);
                    os_fifo_put(&ch9434_data->rx_fifo, fifo_data);
                }
                recv_total = 0;
            }
        }

        os_thread_sleep(1);
    }
}

/* ============================================================================
 * vtable 接口实现
 * ============================================================================ */

static int _ch9434_port_start(sb_data_port_t *port)
{
    __ch9434_data_t *ch9434_data = port->data;

    SYS_LOG_INF("CH9434 port start, ch=%d", ch9434_data->uart_ch);

    if (ch9434_data->frame_ms == 0) {
        if (!os_pipe_is_valid(&ch9434_data->rx_pipe)) {
            if (os_pipe_create(&ch9434_data->rx_pipe, ch9434_data->buffer_size) != OS_OK) {
                port->vtable->stop(port);
                return -1;
            }
            os_pipe_regist(&ch9434_data->rx_pipe, ch9434_data->rx_resume_work, 0);
        }
    } else {
        if (!os_fifo_q_is_valid(&ch9434_data->rx_fifo)) {
            if (os_fifo_q_create(&ch9434_data->rx_fifo) != OS_OK) {
                port->vtable->stop(port);
                return -1;
            }
            os_fifo_q_regist(&ch9434_data->rx_fifo, ch9434_data->rx_resume_work, 0);
        }
        ch9434_data->buffer_used = 0;
    }

    /* 配置 UART 参数 */
    ch9434_uart_config_t uart_config = {
        .baudrate = ch9434_data->baudrate,
        .data_bits = 8,
        .stop_bits = 1,
        .parity = 0,
    };
    ch9434_uart_config(ch9434_data->device, ch9434_data->uart_ch, &uart_config);

    /* 使能 UART 通道 */
    ch9434_uart_enable(ch9434_data->device, ch9434_data->uart_ch, true);

    /* 启动接收线程 */
    ch9434_data->rx_thread_running = true;
    if (!os_thread_is_valid(&ch9434_data->rx_thread_hdl)) {
        if (os_thread_create(&ch9434_data->rx_thread_hdl,
                             "ch9434_rx",
                             _ch9434_rx_thread,
                             port,
                             CH9434_PORT_IN_TASK_STK_SIZE,
                             OS_PRIORITY_NORMAL) != OS_OK) {
            SYS_LOG_WRN("task create fail");
            ch9434_data->rx_thread_running = false;
            port->vtable->stop(port);
            return -1;
        }
    }

    return 0;
}

static int _ch9434_port_stop(sb_data_port_t *port)
{
    __ch9434_data_t *ch9434_data = port->data;

    if (os_thread_is_valid(&ch9434_data->rx_thread_hdl)) {
        ch9434_data->rx_thread_running = false;
        os_thread_delete(&ch9434_data->rx_thread_hdl);
    }

    /* 禁用 UART 通道 */
    ch9434_uart_enable(ch9434_data->device, ch9434_data->uart_ch, false);

    if (ch9434_data->frame_ms == 0) {
        if (os_pipe_is_valid(&ch9434_data->rx_pipe)) {
            os_pipe_delete(&ch9434_data->rx_pipe);
        }
    } else {
        if (os_fifo_q_is_valid(&ch9434_data->rx_fifo)) {
            os_fifo_q_delete(&ch9434_data->rx_fifo);
        }
    }

    return 0;
}

static int _ch9434_port_write(sb_data_port_t *port, const void *data, uint32_t size)
{
    __ch9434_data_t *ch9434_data = port->data;

    int ret = ch9434_uart_write(ch9434_data->device, ch9434_data->uart_ch,
                                 (const uint8_t *)data, (uint16_t)size);
    if (ret > 0) {
        SYS_LOG_DUMP(data, ret, 0, 0);
    }
    return ret;
}

static int _ch9434_port_read(sb_data_port_t *port, void *data, uint32_t size)
{
    __ch9434_data_t *ch9434_data = port->data;
    int ret;

    if (ch9434_data->frame_ms == 0) {
        ret = os_pipe_fifo_read(&ch9434_data->rx_pipe, data, size);
    } else {
        __fifo_data_t *fifo_data = os_fifo_take(&ch9434_data->rx_fifo, 0);
        if (fifo_data) {
            ret = size < fifo_data->size ? size : fifo_data->size;
            if (data) {
                memcpy(data, fifo_data->data, ret);
            }
            os_fifo_free(fifo_data);

            os_scheduler_suspend();
            ch9434_data->buffer_used -= ret + sizeof(((__fifo_data_t *)0)->size);
            os_scheduler_resume();
        } else {
            ret = 0;
        }
    }

    if (ret > 0) {
        SYS_LOG_DUMP(data, ret, 0, 0);
    }
    return ret;
}

static bool _ch9434_port_is_start(sb_data_port_t *port)
{
    if (port == NULL || port->data == NULL) {
        return false;
    }

    __ch9434_data_t *ch9434_data = port->data;

    if (ch9434_data->frame_ms == 0) {
        return os_pipe_is_valid(&ch9434_data->rx_pipe);
    } else {
        return os_fifo_q_is_valid(&ch9434_data->rx_fifo);
    }
}

static uint32_t _ch9434_port_get_rx_length(sb_data_port_t *port)
{
    __ch9434_data_t *ch9434_data = port->data;

    if (ch9434_data->frame_ms == 0) {
        return os_pipe_get_valid_size(&ch9434_data->rx_pipe);
    } else {
        __fifo_data_t *fifo_data = os_fifo_peek_head(&ch9434_data->rx_fifo);
        if (fifo_data) {
            return fifo_data->size;
        }
        return 0;
    }
}

/* ============================================================================
 * 公开接口
 * ============================================================================ */

int sb_ch9434_port_init(void)
{
    s_port_count = 0;
    memset(s_ch9434_port, 0, sizeof(s_ch9434_port));
    memset(s_ch9434_data, 0, sizeof(s_ch9434_data));
    return 0;
}

sb_data_port_t *sb_ch9434_port_bind(ch9434_device_t *device,
                                   uint8_t uart_ch,
                                   uint32_t baudrate,
                                   uint16_t buffer_size,
                                   uint8_t frame_ms,
                                   os_work_t *rx_resume_work)
{
    if (!device || !device->is_initialized) {
        SYS_LOG_WRN("CH9434 device not initialized");
        return NULL;
    }

    if (uart_ch >= CH9434_UART_CHANNELS) {
        SYS_LOG_WRN("Invalid UART channel: %d", uart_ch);
        return NULL;
    }

    if (s_port_count >= CH9434_MAX_PORTS) {
        SYS_LOG_WRN("CH9434 port count exceeded");
        return NULL;
    }

    uint8_t port_index = s_port_count++;
    sb_data_port_t *port = &s_ch9434_port[port_index];
    __ch9434_data_t *ch9434_data = &s_ch9434_data[port_index];

    if (port->data != NULL) {
        SYS_LOG_WRN("Port already bound");
        return NULL;
    }

    ch9434_data->device = device;
    ch9434_data->uart_ch = uart_ch;
    ch9434_data->baudrate = baudrate;
    ch9434_data->buffer_size = buffer_size;
    ch9434_data->frame_ms = frame_ms;
    ch9434_data->rx_resume_work = rx_resume_work;
    ch9434_data->rx_thread_running = false;

    port->vtable = &s_ch9434_vtable;
    port->data = ch9434_data;

    SYS_LOG_INF("CH9434 port bound: device=%d, ch=%d, baud=%lu",
                device->device_id, uart_ch, (unsigned long)baudrate);

    return port;
}

void sb_ch9434_port_unbind(sb_data_port_t *port)
{
    if (_ch9434_port_is_start(port)) {
        _ch9434_port_stop(port);
    }

    if (port && port->data) {
        __ch9434_data_t *ch9434_data = port->data;
        SYS_LOG_INF("CH9434 port unbound: ch=%d", ch9434_data->uart_ch);
        port->data = NULL;
    }
}