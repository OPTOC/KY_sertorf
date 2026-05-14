/**
 * @file ch9434_port.c
 * @brief CH9434 4路UART数据端口实现
 *
 * 将CH9434封装为sb_data_port_t统一接口，复用底层ch9434驱动。
 * 接收靠软件轮询（SYS滴答），每5ms检查一次FIFO状态。
 */

#include "ch9434_port.h"
#include "drivers/extern_device/ch9434/ch9434.h"
#include "drivers/extern_device/ch9434/ch9434_priv.h"
#include "drivers/data_port/sb_data_port.h"

#include "os/os.h"
#include "os/os_thread.h"
#include "os/os_work.h"

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
#undef SYS_LOG_DOMAIN
#define SYS_LOG_DOMAIN "CH9434_PORT"

/* CH9434最多4路UART */
#define CH9434_PORT_MAX_NUM  4

/* RX轮询间隔(ms) */
#define CH9434_RX_POLL_MS    5

/* 每轮询最大读取字节数 */
#define CH9434_RX_BATCH_SIZE  256

/* ============================================================================
 * 私有数据结构
 * ============================================================================ */

typedef struct {
    uint8_t uart_idx;           /* UART通道号(0-3) */
    uint32_t baudrate;          /* 波特率 */
    uint8_t data_bits;          /* 数据位 */
    uint8_t stop_bits;          /* 停止位 */
    uint8_t parity;             /* 校验位 */
    uint16_t buffer_size;       /* 接收环形缓冲区大小 */
    os_work_t *rx_resume_work;   /* 数据到达时唤醒的工作项 */
    os_thread_t rx_thread_hdl;   /* 接收轮询线程句柄 */
    os_pipe_t rx_pipe;          /* 接收环形缓冲区 */
} __ch9434_port_data_t;

/* ============================================================================
 * 静态存储（最多4个端口）
 * ============================================================================ */

static sb_data_port_t s_ch9434_port[CH9434_PORT_MAX_NUM];
static __ch9434_port_data_t s_ch9434_data[CH9434_PORT_MAX_NUM];

/* 引用计数（保护CH9434初始化/反初始化） */
static int s_ref_count = 0;
static os_mutex_t s_ref_mutex;

/* ============================================================================
 * 内部函数
 * ============================================================================ */

/**
 * @brief RX轮询线程
 *
 * CH9434无硬件中断，靠SPI轮询获取数据。
 * 每5ms检查一次接收FIFO长度，有数据则读取写入pipe。
 */
static void _ch9434_rx_thread(void *param)
{
    sb_data_port_t *port = (sb_data_port_t *)param;
    __ch9434_port_data_t *data = port->data;
    uint8_t tmp_buf[CH9434_RX_BATCH_SIZE];

    SYS_LOG_INF("CH9434 UART%u RX thread started", data->uart_idx);

    while (os_thread_is_valid(&data->rx_thread_hdl)) {
        /* 检查接收FIFO长度 */
        uint16_t rx_len = ch9434_uart_rx_len(data->uart_idx);

        if (rx_len > 0) {
            /* 限制每次读取量 */
            uint16_t to_read = rx_len;
            if (to_read > CH9434_RX_BATCH_SIZE) {
                to_read = CH9434_RX_BATCH_SIZE;
            }

            /* 分批读取并写入pipe */
            while (to_read > 0) {
                uint16_t batch = to_read;
                if (batch > CH9434_RX_BATCH_SIZE) {
                    batch = CH9434_RX_BATCH_SIZE;
                }

                int ret = ch9434_uart_read(data->uart_idx, tmp_buf, batch);
                if (ret > 0) {
                    /* 写入ringbuffer，重试直到完成或管道满 */
                    uint8_t *p = tmp_buf;
                    int remain = ret;
                    for (int i = 0; i < 100 && remain > 0; i++) {
                        int written = os_pipe_fifo_fill(&data->rx_pipe, p, remain);
                        p = &((uint8_t *)p)[written];
                        remain -= written;
                        if (remain > 0) {
                            os_thread_sleep(1);
                        }
                    }
                    if (remain > 0) {
                        SYS_LOG_WRN("UART%u pipe full, dropped %d bytes",
                                    data->uart_idx, remain);
                    }
                }

                to_read -= (uint16_t)ret;
            }
        }

        os_thread_sleep(CH9434_RX_POLL_MS);
    }

    SYS_LOG_INF("CH9434 UART%u RX thread exited", data->uart_idx);
}

/**
 * @brief 增加引用计数，初始化CH9434驱动
 */
static int _ref_count_inc(void)
{
    os_mutex_lock(&s_ref_mutex, OS_WAIT_FOREVER);

    if (s_ref_count == 0) {
        int ret = ch9434_init(CH9434_SPI_DEFAULT_FREQ);
        if (ret != CH9434_OK) {
            os_mutex_unlock(&s_ref_mutex);
            SYS_LOG_ERR("CH9434 init failed: %d", ret);
            return ret;
        }
        SYS_LOG_INF("CH9434 driver initialized");
    }

    s_ref_count++;

    os_mutex_unlock(&s_ref_mutex);

    SYS_LOG_DBG("ref_count: %d", s_ref_count);
    return CH9434_OK;
}

/**
 * @brief 减少引用计数，反初始化CH9434驱动
 */
static int _ref_count_dec(void)
{
    os_mutex_lock(&s_ref_mutex, OS_WAIT_FOREVER);

    if (s_ref_count > 0) {
        s_ref_count--;
    }

    if (s_ref_count == 0) {
        ch9434_deinit();
        SYS_LOG_INF("CH9434 driver deinitialized");
    }

    os_mutex_unlock(&s_ref_mutex);

    SYS_LOG_DBG("ref_count: %d", s_ref_count);
    return CH9434_OK;
}

/* ============================================================================
 * VTable实现
 * ============================================================================ */

static int _ch9434_port_start(sb_data_port_t *port)
{
    __ch9434_port_data_t *data = port->data;

    SYS_LOG_INF("CH9434 UART%u start", data->uart_idx);

    /* 增加引用计数，初始化CH9434驱动 */
    int ret = _ref_count_inc();
    if (ret != CH9434_OK) {
        return ret;
    }

    /* 配置UART参数 */
    ret = ch9434_uart_config(data->uart_idx, data->baudrate,
                              data->data_bits, data->stop_bits, data->parity);
    if (ret != CH9434_OK) {
        SYS_LOG_ERR("UART%u config failed: %d", data->uart_idx, ret);
        _ref_count_dec();
        return ret;
    }

    /* 创建接收环形缓冲区 */
    if (!os_pipe_is_valid(&data->rx_pipe)) {
        if (os_pipe_create(&data->rx_pipe, data->buffer_size) != OS_OK) {
            SYS_LOG_ERR("UART%u pipe create failed", data->uart_idx);
            _ref_count_dec();
            return -1;
        }
        os_pipe_regist(&data->rx_pipe, data->rx_resume_work, 0);
    }

    /* 启动RX轮询线程 */
    if (!os_thread_is_valid(&data->rx_thread_hdl)) {
        if (os_thread_create(&data->rx_thread_hdl,
                             "ch9434_rx",
                             _ch9434_rx_thread,
                             port,
                             4096,
                             10) != OS_OK) {
            SYS_LOG_ERR("UART%u RX thread create failed", data->uart_idx);
            os_pipe_delete(&data->rx_pipe);
            _ref_count_dec();
            return -1;
        }
    }

    SYS_LOG_INF("CH9434 UART%u started (pipe=%u bytes)", data->uart_idx, data->buffer_size);
    return 0;
}

static int _ch9434_port_stop(sb_data_port_t *port)
{
    __ch9434_port_data_t *data = port->data;

    SYS_LOG_INF("CH9434 UART%u stop", data->uart_idx);

    /* 停止RX线程 */
    if (os_thread_is_valid(&data->rx_thread_hdl)) {
        os_thread_delete(&data->rx_thread_hdl);
    }

    /* 删除接收环形缓冲区 */
    if (os_pipe_is_valid(&data->rx_pipe)) {
        os_pipe_delete(&data->rx_pipe);
    }

    /* 减少引用计数 */
    _ref_count_dec();

    return 0;
}

static int _ch9434_port_write(sb_data_port_t *port, const void *data, uint32_t size)
{
    __ch9434_port_data_t *port_data = port->data;
    int ret = ch9434_uart_write(port_data->uart_idx, (const uint8_t *)data, (uint16_t)size);
    if (ret > 0) {
        SYS_LOG_DUMP(data, ret, 0, 0);
    }
    return ret;
}

static int _ch9434_port_read(sb_data_port_t *port, void *data, uint32_t size)
{
    __ch9434_port_data_t *port_data = port->data;
    int ret = os_pipe_fifo_read(&port_data->rx_pipe, data, size);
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
    __ch9434_port_data_t *data = port->data;
    return os_pipe_is_valid(&data->rx_pipe) && os_thread_is_valid(&data->rx_thread_hdl);
}

static uint32_t _ch9434_port_get_rx_length(sb_data_port_t *port)
{
    __ch9434_port_data_t *data = port->data;
    return os_pipe_get_valid_size(&data->rx_pipe);
}

/* ============================================================================
 * VTable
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
 * 公共API
 * ============================================================================ */

int sb_ch9434_port_init(void)
{
    if (!os_mutex_is_valid(&s_ref_mutex)) {
        os_mutex_create(&s_ref_mutex);
    }
    s_ref_count = 0;
    return 0;
}

sb_data_port_t *sb_ch9434_port_bind(uint8_t uart_idx,
                                     uint32_t baudrate,
                                     uint8_t data_bits,
                                     uint8_t stop_bits,
                                     uint8_t parity,
                                     uint16_t buffer_size,
                                     os_work_t *rx_resume_work)
{
    if (uart_idx >= CH9434_PORT_MAX_NUM) {
        SYS_LOG_ERR("Invalid UART index: %u (max=%u)", uart_idx, CH9434_PORT_MAX_NUM - 1);
        return NULL;
    }

    if (buffer_size == 0) {
        buffer_size = 2048;
    }

    /* 默认参数 */
    if (data_bits == 0) data_bits = 8;
    if (stop_bits == 0) stop_bits = 1;
    if (parity == 0) parity = 0;  /* 无校验 */

    sb_data_port_t *port = &s_ch9434_port[uart_idx];
    __ch9434_port_data_t *port_data = &s_ch9434_data[uart_idx];

    /* 检查是否已绑定 */
    if (port->data != NULL) {
        SYS_LOG_WRN("UART%u already bound", uart_idx);
        return port;
    }

    port_data->uart_idx = uart_idx;
    port_data->baudrate = baudrate;
    port_data->data_bits = data_bits;
    port_data->stop_bits = stop_bits;
    port_data->parity = parity;
    port_data->buffer_size = buffer_size;
    port_data->rx_resume_work = rx_resume_work;

    port->vtable = &s_ch9434_vtable;
    port->data = port_data;

    SYS_LOG_INF("CH9434 UART%u bound: %u bps, %u%u%u, buf=%u",
                uart_idx, baudrate, data_bits, stop_bits, parity, buffer_size);

    return port;
}

void sb_ch9434_port_unbind(sb_data_port_t *port)
{
    if (port == NULL || port->data == NULL) {
        return;
    }

    __ch9434_port_data_t *data = port->data;

    /* 如果已启动，先停止 */
    if (_ch9434_port_is_start(port)) {
        _ch9434_port_stop(port);
    }

    port->data = NULL;

    SYS_LOG_INF("CH9434 UART%u unbound", data->uart_idx);
}