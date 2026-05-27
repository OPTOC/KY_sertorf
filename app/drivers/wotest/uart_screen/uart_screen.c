/**
 * @file uart_screen.c
 * @brief 串口屏幕驱动实现
 * @version 1.0
 * @date 2026-04-01
 */

#define SYS_LOG_DOMAIN "uart_screen"

#include "uart_screen.h"
#include "drivers/data_port/uart/uart_port.h"
#include "drivers/data_port/sb_data_port.h"
#include "sys_log.h"
#include <string.h>

/* ============================================================================
 * 私有定义
 * ============================================================================ */

/**
 * @brief 接收状态机
 */
typedef enum {
    RX_STATE_HEAD,
    RX_STATE_CMD,
    RX_STATE_LEN,
    RX_STATE_DATA,
    RX_STATE_CRC,
    RX_STATE_TAIL,
} rx_state_t;

/**
 * @brief 接收上下文
 */
typedef struct {
    rx_state_t state;
    uint8_t cmd;
    uint8_t len;
    uint8_t data_buf[UART_SCREEN_MAX_DATA_LEN];
    uint8_t data_idx;
    uint8_t crc;
} rx_ctx_t;

/* ============================================================================
 * 私有变量
 * ============================================================================ */

static sb_data_port_t *s_screen_port = NULL;
static bool s_is_initialized = false;
static uart_screen_cmd_callback_t s_cmd_callback = NULL;
static rx_ctx_t s_rx_ctx = {0};

/* ============================================================================
 * 私有函数
 * ============================================================================ */

/**
 * @brief 计算 CRC 校验和
 * @param data 数据缓冲区
 * @param len 数据长度
 * @return CRC 值
 */
static uint8_t _calc_crc(const uint8_t *data, uint32_t len)
{
    uint8_t crc = 0;
    for (uint32_t i = 0; i < len; i++) {
        crc += data[i];
    }
    return crc;
}

/**
 * @brief 浮点数转换为 uint16_t（x100）
 * @param value 浮点数值
 * @return uint16_t 值
 */
static uint16_t _float_to_uint16(float value)
{
    if (value < 0) {
        return 0;
    }
    if (value > 655.35f) {
        return 65535;
    }
    return (uint16_t)(value * 100.0f + 0.5f);
}

/**
 * @brief uint16_t 转换为浮点数（/100）
 * @param value uint16_t 值
 * @return 浮点数值
 */
static float _uint16_to_float(uint16_t value)
{
    return (float)value / 100.0f;
}

/**
 * @brief 发送帧到串口屏幕
 * @param cmd 命令字节
 * @param data 数据缓冲区
 * @param len 数据长度
 * @return 0=成功, <0=失败
 */
static int _send_frame(uint8_t cmd, const uint8_t *data, uint8_t len)
{
    if (!s_is_initialized || !s_screen_port) {
        return UART_SCREEN_ERR_NOT_INIT;
    }

    uint8_t frame[64];
    uint32_t idx = 0;

    /* 帧头 */
    frame[idx++] = UART_SCREEN_FRAME_HEAD;

    /* 命令和长度 */
    frame[idx++] = cmd;
    frame[idx++] = len;

    /* 数据 */
    if (data && len > 0) {
        memcpy(&frame[idx], data, len);
        idx += len;
    }

    /* CRC = CMD + LEN + DATA */
    uint8_t crc = cmd + len;
    for (uint8_t i = 0; i < len; i++) {
        crc += data[i];
    }
    frame[idx++] = crc;

    /* 帧尾 */
    frame[idx++] = UART_SCREEN_FRAME_TAIL;

    /* 发送 */
    int ret = sb_data_port_write(s_screen_port, frame, idx, 0);
    if (ret < 0) {
        SYS_LOG_WRN("Failed to send frame to screen: %d", ret);
        return UART_SCREEN_ERR_COMM;
    }

    return UART_SCREEN_OK;
}

/**
 * @brief 重置接收状态机
 */
static void _reset_rx_state(void)
{
    s_rx_ctx.state = RX_STATE_HEAD;
    s_rx_ctx.cmd = 0;
    s_rx_ctx.len = 0;
    s_rx_ctx.data_idx = 0;
    s_rx_ctx.crc = 0;
}

/**
 * @brief UART 接收回调函数
 * @param port 数据端口
 * @param context 用户数据
 */
static void _uart_rx_callback(sb_data_port_t *port, void *context)
{
    uint8_t buffer[128];
    int len;

    while ((len = sb_data_port_get_rx_length(port)) > 0) {
        if (len > sizeof(buffer)) {
            len = sizeof(buffer);
        }
        len = sb_data_port_read(port, buffer, len, 0);
        if (len > 0) {
            uart_screen_process_rx(buffer, len);
        }
    }
}

/* ============================================================================
 * 公共接口实现
 * ============================================================================ */

int uart_screen_init(void)
{
    if (s_is_initialized) {
        return UART_SCREEN_OK;
    }

    SYS_LOG_INF("Initializing UART screen (UART%d, %d baud)...",
                UART_SCREEN_UART_NUM, UART_SCREEN_BAUDRATE);

    /* 初始化 UART 端口 */
    sb_uart_port_init();

    /* 绑定 UART 端口 */
    s_screen_port = sb_uart_port_bind(
        UART_SCREEN_UART_NUM,
        UART_SCREEN_BAUDRATE,
        UART_SCREEN_TX_PIN,
        UART_SCREEN_RX_PIN,
        OS_PRIORITY_NORMAL,
        UART_SCREEN_BUFFER_SIZE,
        UART_SCREEN_FRAME_MS,
        NULL
    );

    if (s_screen_port == NULL) {
        SYS_LOG_ERR("Failed to bind UART port");
        return UART_SCREEN_ERR_INIT;
    }

    /* 启动数据端口 */
    sb_data_port_start(s_screen_port);

    /* 初始化接收状态机 */
    _reset_rx_state();

    s_is_initialized = true;
    SYS_LOG_INF("UART screen initialized");

    return UART_SCREEN_OK;
}

void uart_screen_deinit(void)
{
    if (!s_is_initialized) {
        return;
    }

    if (s_screen_port) {
        sb_data_port_stop(s_screen_port);
        sb_uart_port_unbind(s_screen_port);
        s_screen_port = NULL;
    }

    s_is_initialized = false;
    s_cmd_callback = NULL;
    _reset_rx_state();

    SYS_LOG_DBG("UART screen deinitialized");
}

int uart_screen_send_data(const uart_screen_data_t *data)
{
    if (!data) {
        return UART_SCREEN_ERR_PARAM;
    }

    uint8_t buf[12];  /* 6 x uint16_t */
    
    /* 大端模式打包: FC_VAT, FC_CUR, SE_VAT, SE_CUR, SUM_VAT, SUM_CUR */
    buf[0]  = (uint8_t)(_float_to_uint16(data->fc_voltage) / 100);
    buf[1]  = (uint8_t)(_float_to_uint16(data->fc_voltage) % 100 );
    buf[2]  = (uint8_t)(_float_to_uint16(data->fc_current) / 100);
    buf[3]  = (uint8_t)(_float_to_uint16(data->fc_current) % 100);
    buf[4]  = (uint8_t)(_float_to_uint16(data->servo_voltage) / 100);
    buf[5]  = (uint8_t)(_float_to_uint16(data->servo_voltage) % 100);
    buf[6]  = (uint8_t)(_float_to_uint16(data->servo_current) / 100);
    buf[7]  = (uint8_t)(_float_to_uint16(data->servo_current) % 100);
    buf[8]  = (uint8_t)(_float_to_uint16(data->total_voltage) / 100);
    buf[9]  = (uint8_t)(_float_to_uint16(data->total_voltage) % 100);
    buf[10] = (uint8_t)(_float_to_uint16(data->total_current) / 100);
    buf[11] = (uint8_t)(_float_to_uint16(data->total_current) % 100);
    
    return _send_frame(UART_SCREEN_CMD_REPORT_DATA, buf, 12);
}

int uart_screen_send_status(const uint8_t status[6])
{
    if (!status) {
        return UART_SCREEN_ERR_PARAM;
    }

    uint8_t buf[12] = {0};
    memcpy(&buf,status,6);
    return _send_frame(UART_SCREEN_CMD_REPORT_STATUS, status, 12);
}

int uart_screen_send_total_status(bool passed)
{
    uint8_t status = passed ? 1 : 0;
    return _send_frame(UART_SCREEN_CMD_REPORT_TOTAL, &status, 1);
}

int uart_screen_send_reference(const uart_screen_reference_t *reference)
{
    if (!reference) {
        return UART_SCREEN_ERR_PARAM;
    }

    uint8_t buf[12];  /* 6 x int16_t */

    /* 打包参考值 (int16_t ×100) */

    buf[0]  = (uint8_t)((uint16_t)reference->fc_voltage / 100);
    buf[1]  = (uint8_t)((uint16_t)reference->fc_voltage % 100);
    buf[2]  = (uint8_t)((uint16_t)reference->fc_current / 100);
    buf[3]  = (uint8_t)((uint16_t)reference->fc_current % 100);
    buf[4]  = (uint8_t)((uint16_t)reference->servo_voltage / 100);
    buf[5]  = (uint8_t)((uint16_t)reference->servo_voltage % 100);
    buf[6]  = (uint8_t)((uint16_t)reference->servo_current / 100);
    buf[7]  = (uint8_t)((uint16_t)reference->servo_current % 100);
    buf[8]  = (uint8_t)((uint16_t)reference->total_voltage / 100);
    buf[9]  = (uint8_t)((uint16_t)reference->total_voltage % 100);
    buf[10] = (uint8_t)((uint16_t)reference->total_current / 100);
    buf[11] = (uint8_t)((uint16_t)reference->total_current % 100);

    return _send_frame(UART_SCREEN_CMD_REPORT_STATIC_REF, buf, 12);  /* 使用命令 0x04 发送静态参考值 */
}

void uart_screen_set_callback(uart_screen_cmd_callback_t callback)
{
    s_cmd_callback = callback;
}

void uart_screen_process_rx(const uint8_t *data, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++) {
        uint8_t byte = data[i];

        switch (s_rx_ctx.state) {
            case RX_STATE_HEAD:
                if (byte == UART_SCREEN_FRAME_HEAD) {
                    s_rx_ctx.state = RX_STATE_CMD;
                }
                break;

            case RX_STATE_CMD:
                s_rx_ctx.cmd = byte;
                s_rx_ctx.crc = byte;
                s_rx_ctx.state = RX_STATE_LEN;
                break;

            case RX_STATE_LEN:
                s_rx_ctx.len = byte;
                s_rx_ctx.crc += byte;
                s_rx_ctx.data_idx = 0;
                if (s_rx_ctx.len > 0) {
                    if (s_rx_ctx.len <= UART_SCREEN_MAX_DATA_LEN) {
                        s_rx_ctx.state = RX_STATE_DATA;
                    } else {
                        /* 数据长度超限，重新开始 */
                        SYS_LOG_WRN("Screen frame data length too large: %d", s_rx_ctx.len);
                        s_rx_ctx.state = RX_STATE_HEAD;
                    }
                } else {
                    s_rx_ctx.state = RX_STATE_CRC;
                }
                break;

            case RX_STATE_DATA:
                s_rx_ctx.data_buf[s_rx_ctx.data_idx] = byte;
                s_rx_ctx.crc += byte;
                s_rx_ctx.data_idx++;
                if (s_rx_ctx.data_idx >= s_rx_ctx.len) {
                    s_rx_ctx.state = RX_STATE_CRC;
                }
                break;

            case RX_STATE_CRC:
                if (1 || byte == s_rx_ctx.crc) {// 暂时不校准CRC
                    s_rx_ctx.state = RX_STATE_TAIL;
                } else {
                    /* CRC 错误，重新开始 */
                    SYS_LOG_WRN("Screen frame CRC error (calc=0x%02X, recv=0x%02X)",
                                s_rx_ctx.crc, byte);
                    s_rx_ctx.state = RX_STATE_HEAD;
                }
                break;

            case RX_STATE_TAIL:
                if (byte == UART_SCREEN_FRAME_TAIL) {
                    /* 帧接收完成，处理命令 */
                    if (s_cmd_callback) {
                        s_cmd_callback(s_rx_ctx.cmd, s_rx_ctx.data_buf, s_rx_ctx.len);
                    }
                } else {
                    SYS_LOG_WRN("Screen frame tail error (0x%02X)", byte);
                }
                s_rx_ctx.state = RX_STATE_HEAD;
                break;
        }
    }
}

void uart_screen_rx()
{
    if (!s_is_initialized || !s_screen_port ) {
        return ;
    }
    _uart_rx_callback(s_screen_port,NULL);
}
bool uart_screen_is_initialized(void)
{
    return s_is_initialized;
}

int uart_screen_send_test_result(uint8_t result_code)
{
    uint8_t data[12] = {0};
    data[0] = result_code;
    return _send_frame(UART_SCREEN_CMD_TEST_RESULT, &data, 12);
}

int uart_screen_send_test_status(uint8_t phase, uint8_t static_passed,
                                   uint8_t dynamic_passed, uint8_t current_item,
                                   uint16_t send_count)
{
    uint8_t buf[12];

    buf[0] = phase;
    buf[1] = static_passed;
    buf[2] = dynamic_passed;
    buf[3] = current_item;
    buf[4] = (uint8_t)(send_count >> 8);  /* 高字节 */
    buf[5] = (uint8_t)(send_count & 0xFF); /* 低字节 */
    buf[6] = 0; /* 预留 */
    buf[7] = 0; /* 预留 */
    buf[8] = 0; /* 预留 */
    buf[9] = 0; /* 预留 */
    buf[10] = 0; /* 预留 */
    buf[11] = 0; /* 预留 */

    return _send_frame(UART_SCREEN_CMD_TEST_STATUS, buf, 12);
}

int uart_screen_send_dynamic_reference(const uart_screen_reference_t *reference)
{
    if (!reference) {
        return UART_SCREEN_ERR_PARAM;
    }

    uint8_t buf[12];  /* 6 x int16_t */

    /* 打包动态参考值 (int16_t ×100) */
    buf[0]  = (uint8_t)((uint16_t)reference->fc_voltage / 100);
    buf[1]  = (uint8_t)((uint16_t)reference->fc_voltage % 100);
    buf[2]  = (uint8_t)((uint16_t)reference->fc_current / 100);
    buf[3]  = (uint8_t)((uint16_t)reference->fc_current % 100);
    buf[4]  = (uint8_t)((uint16_t)reference->servo_voltage / 100);
    buf[5]  = (uint8_t)((uint16_t)reference->servo_voltage % 100);
    buf[6]  = (uint8_t)((uint16_t)reference->servo_current / 100);
    buf[7]  = (uint8_t)((uint16_t)reference->servo_current % 100);
    buf[8]  = (uint8_t)((uint16_t)reference->total_voltage / 100);
    buf[9]  = (uint8_t)((uint16_t)reference->total_voltage % 100);
    buf[10] = (uint8_t)((uint16_t)reference->total_current / 100);
    buf[11] = (uint8_t)((uint16_t)reference->total_current % 100);

    /* 使用新命令 0x52 发送动态参考值 */
    return _send_frame(UART_SCREEN_CMD_REPORT_DYNAMIC_REF, buf, 12);
}

int uart_screen_send_key_trigger_mode(bool enabled)
{
    uint8_t data = enabled ? 1 : 0;
    return _send_frame(UART_SCREEN_CMD_KEY_TRIGGER_MODE, &data, 1);
}

int uart_screen_send_static_tolerance(const int16_t tolerance[6])
{
    if (!tolerance) {
        return UART_SCREEN_ERR_PARAM;
    }
    uint8_t buf[12];
    for (int i = 0; i < 6; i++) {
        buf[i * 2] = (uint8_t)((uint16_t)tolerance[i] / 100);
        buf[i * 2 + 1] = (uint8_t)((uint16_t)tolerance[i] % 100);
    }
    SYS_LOG_WRN("Send static tolerance to screen");
    return _send_frame(UART_SCREEN_CMD_REQ_STATIC_TOL, buf, 12);
}

int uart_screen_send_dynamic_tolerance(const int16_t tolerance[6])
{
    if (!tolerance) {
        return UART_SCREEN_ERR_PARAM;
    }
    uint8_t buf[12];
    for (int i = 0; i < 6; i++) {
        buf[i * 2] = (uint8_t)((uint16_t)tolerance[i] / 100);
        buf[i * 2 + 1] = (uint8_t)((uint16_t)tolerance[i] % 100);
    }
    return _send_frame(UART_SCREEN_CMD_REQ_DYNAMIC_TOL, buf, 12);
}

int uart_screen_send_key_release(void)
{
    uint8_t data = 0;
    return _send_frame(UART_SCREEN_CMD_KEY_RELEASE, &data, 1);
}
