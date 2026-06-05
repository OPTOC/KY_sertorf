#include "activator_proto.h"
#include "../data_port/uart/uart_port.h"
#include "../../utils/crc.h"
#include "../../utils/ring_buff.h"
#include "../../utils/ky_mac.h"
#include "../../config/app_config.h"
#include "../../config/board_config.h"
#include "sys_log.h"
#include "os/os.h"
#include "os/os_common.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "cJSON.h"

#ifdef CONFIG_SYS_LOG_LEVEL
#undef CONFIG_SYS_LOG_LEVEL
#endif
#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_WRN

#ifdef SYS_LOG_DOMAIN
#undef SYS_LOG_DOMAIN
#endif
#define SYS_LOG_DOMAIN "activator_proto"

//==============================================================================
// 常量
//==============================================================================
#define ACTIVATOR_MAX_FRAME_SIZE   1032   // 6 + 1026
#define ACTIVATOR_RX_BUFFER_SIZE   2048   // 环形缓冲区大小
#define ACTIVATOR_HEARTBEAT_MS     2000   // 心跳周期
#define ACTIVATION_PENDING_MAX     16     // 最大待确认 ACTIVATION 数

//==============================================================================
// 内部状态
//==============================================================================
static activator_state_t s_state = ACTIVATOR_STATE_IDLE;
static uint32_t s_quota = 0;
static uint32_t s_activated_count = 0;
static uint8_t  s_tx_seq = 0;
static uint8_t  s_last_rx_seq = 0;           // 被 ACK 的最后一条 ACTIVATION 的 SEQ

static sb_data_port_t *s_proto_port = NULL;
static int s_uart_num = -1;
static os_thread_t s_proto_thread;
static volatile bool s_proto_running = false;
static uint32_t s_last_heartbeat_tick = 0;    // 上次发 HEARTBEAT 的系统 tick

//==============================================================================
// ACTIVATION_ACK ACCEPTED 回调 + pending 表
//==============================================================================
static activator_activation_accepted_cb_t s_activation_accepted_cb = NULL;
static activator_activation_duplicate_cb_t s_activation_duplicate_cb = NULL;

// Pending ACTIVATION 表：记录每条 ACTIVATION 的 seq -> (mac, product_id)
// 用于在 ACTIVATION_ACK ACCEPTED 时，通知应用层向对应 slave 发激活许可
typedef struct {
    uint8_t seq;
    uint8_t product_id;
    uint8_t mac[6];
    bool valid;
} pending_activation_t;
static pending_activation_t s_pending[ACTIVATION_PENDING_MAX];

//==============================================================================
// 环形接收缓冲区
//==============================================================================
static uint8_t s_rx_buf[ACTIVATOR_RX_BUFFER_SIZE];
static ring_buff_t s_ring;
static bool s_ring_init = false;

//==============================================================================
// 帧解析状态机
//==============================================================================
typedef enum {
    PARSER_SOF_FIRST,   // 等待 0xAA
    PARSER_SOF_SECOND,   // 已收到 0xAA，等待 0x55
    PARSER_LEN_LO,       // 读 LEN 低字节
    PARSER_LEN_HI,       // 读 LEN 高字节
    PARSER_OPCODE,
    PARSER_SEQ,
    PARSER_PAYLOAD,
    PARSER_CRC_LO,
    PARSER_CRC_HI,
} parser_state_t;

static parser_state_t s_parser_state = PARSER_SOF_FIRST;
static uint16_t s_frame_body_len = 0;         // LEN 字段值（OPCODE+SEQ+PAYLOAD）
static uint16_t s_payload_idx = 0;            // 当前读到的 payload 位置
static uint8_t  s_frame[ACTIVATOR_MAX_FRAME_SIZE];
static uint16_t s_frame_pos = 0;              // 已组装的字节数

//==============================================================================
// 辅助：重置解析器到 SOF 搜索状态
//==============================================================================
static void parser_reset(void)
{
    s_parser_state = PARSER_SOF_FIRST;
    s_frame_pos = 0;
    s_frame_body_len = 0;
    s_payload_idx = 0;
}

//==============================================================================
// 辅助：从环形缓冲区取 N 字节（不删除）
//==============================================================================
static size_t ring_peek(uint8_t *buf, size_t len)
{
    return ring_buff_peek(&s_ring, buf, len);
}

//==============================================================================
// 辅助：丢弃环形缓冲区前 N 字节
//==============================================================================
static void ring_drop(size_t n)
{
    uint8_t tmp[64];
    while (n > 0) {
        size_t drop = n > sizeof(tmp) ? sizeof(tmp) : n;
        ring_buff_read(&s_ring, tmp, drop);
        n -= drop;
    }
}

//==============================================================================
// 辅助：读取一字节（消费）
//==============================================================================
static int ring_read_byte(void)
{
    uint8_t b;
    if (ring_buff_read(&s_ring, &b, 1) == 1) {
        return b;
    }
    return -1;
}

//==============================================================================
// 辅助：计算可用字节数
//==============================================================================
static size_t ring_available(void)
{
    return ring_buff_get_count(&s_ring);
}

//==============================================================================
// Pending ACTIVATION 表操作（按 MAC 索引，替代 SEQ）
//==============================================================================
static void pending_add_by_mac(const uint8_t mac[6], uint8_t product_id)
{
    if (mac == NULL) return;

    // 先查找是否已存在该 MAC
    for (int i = 0; i < ACTIVATION_PENDING_MAX; i++) {
        if (s_pending[i].valid && memcmp(s_pending[i].mac, mac, 6) == 0) {
            // 已存在，更新 product_id（不更新 seq，因为不需要了）
            s_pending[i].product_id = product_id;
            s_pending[i].seq = 0; // seq 不再使用
            return;
        }
    }

    // 找空位或覆盖最老的
    int slot = -1;
    for (int i = 0; i < ACTIVATION_PENDING_MAX; i++) {
        if (!s_pending[i].valid) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        slot = 0; // 覆盖最老的
    }

    memcpy(s_pending[slot].mac, mac, 6);
    s_pending[slot].product_id = product_id;
    s_pending[slot].seq = 0;
    s_pending[slot].valid = true;
}

static bool pending_find_by_mac(const uint8_t mac[6], uint8_t *product_id)
{
    if (mac == NULL) return false;

    for (int i = 0; i < ACTIVATION_PENDING_MAX; i++) {
        if (s_pending[i].valid && memcmp(s_pending[i].mac, mac, 6) == 0) {
            if (product_id != NULL) *product_id = s_pending[i].product_id;
            return true;
        }
    }
    return false;
}

static void pending_remove_by_mac(const uint8_t mac[6])
{
    if (mac == NULL) return;

    for (int i = 0; i < ACTIVATION_PENDING_MAX; i++) {
        if (s_pending[i].valid && memcmp(s_pending[i].mac, mac, 6) == 0) {
            s_pending[i].valid = false;
            break;
        }
    }
}

static void pending_clear(void)
{
    for (int i = 0; i < ACTIVATION_PENDING_MAX; i++) {
        s_pending[i].valid = false;
    }
}

//==============================================================================
// 回调注册
//==============================================================================
void activator_proto_set_activation_accepted_cb(activator_activation_accepted_cb_t cb)
{
    s_activation_accepted_cb = cb;
}

void activator_proto_set_activation_duplicate_cb(activator_activation_duplicate_cb_t cb)
{
    s_activation_duplicate_cb = cb;
}

//==============================================================================
// 帧构建 + 发送
//==============================================================================
static size_t activator_build_frame(uint8_t *out, size_t out_size,
    uint8_t opcode, uint8_t seq, const void *payload, size_t p_len)
{
    size_t body_len = 2 + p_len; // OPCODE + SEQ + PAYLOAD
    if (body_len > 1026) return 0;
    size_t total = 6 + body_len; // SOF(2) + body + CRC(2)
    if (out_size < total) return 0;

    out[0] = 0xAA;
    out[1] = 0x55;
    out[2] = (uint8_t)(body_len & 0xFF);
    out[3] = (uint8_t)((body_len >> 8) & 0xFF);
    out[4] = opcode;
    out[5] = seq;
    if (p_len > 0 && payload != NULL) {
        memcpy(&out[6], payload, p_len);
    }

    // CRC-16/CCITT-FALSE 覆盖 LEN + OPCODE + SEQ + PAYLOAD
    // body_len = OPCODE(1) + SEQ(1) + PAYLOAD(n)，CRC 范围从 LEN_L 开始
    uint16_t crc = crc16_ccitt_false(&out[2], 2 + body_len);
    out[6 + p_len + 0] = (uint8_t)(crc & 0xFF);
    out[6 + p_len + 1] = (uint8_t)((crc >> 8) & 0xFF);

    return total;
}

static int activator_send_raw(uint8_t opcode, uint8_t seq, const void *payload, size_t p_len)
{
    uint8_t frame[ACTIVATOR_MAX_FRAME_SIZE];
    size_t frame_len = activator_build_frame(frame, sizeof(frame), opcode, seq, payload, p_len);
    if (frame_len == 0) {
        SYS_LOG_ERR("Frame build failed");
        return -1;
    }
    if (s_proto_port == NULL) {
        SYS_LOG_ERR("Port not initialized");
        return -1;
    }
    SYS_LOG_DBG("proto,TX frame: opcode=0x%02X seq=%u len=%u %02X%02X%02X%02X%02X%02X%02X%02X", opcode, seq, frame_len,
             frame[0], frame[1], frame[2], frame[3], frame[4], frame[5], frame[6], frame[7]);
    int ret = sb_data_port_write(s_proto_port, frame, frame_len, 0);
    SYS_LOG_DBG("sb_data_port_write ret=%d", ret);
    // Flush TX to ensure data actually goes out
    if (s_uart_num >= 0) {
        uart_wait_tx_done(s_uart_num, 100 / portTICK_PERIOD_MS);
    }
    return ret;
}

//==============================================================================
// HELLO_ACK 响应（硬件/固件信息）
//==============================================================================
// HELLO_ACK payload: proto_ver(1) + hw_major(1) + hw_minor(1) + hw_patch(1)
//                   + activator_uid(16) + firmware(null-term)
static int responder_hello_ack(uint8_t rx_seq)
{
    uint8_t payload[64];
    int pos = 0;
    // proto_ver
    payload[pos++] = 0x01; // 协议版本 v1
    // hw 版本（从 app_config 读取）
    payload[pos++] = 0x01; // hw_major (暂时写死)
    payload[pos++] = 0x00; // hw_minor
    payload[pos++] = 0x00; // hw_patch
    // activator_uid (读取 efuse MAC 作为 UID)
    uint8_t mac[6];
    if (esp_efuse_mac_get_default_id(mac) != ESP_OK) {
        memset(mac, 0, 6);
    }
    memcpy(&payload[pos], mac, 6);
    pos += 6;
    // firmware 版本字符串 (null-terminated)
    const char *fw = (const char *)g_cfg_app->product_id;
    size_t fw_len = strlen(fw);
    if (fw_len > sizeof(payload) - pos - 1) fw_len = sizeof(payload) - pos - 1;
    memcpy(&payload[pos], fw, fw_len);
    pos += (uint16_t)fw_len;
    payload[pos++] = 0x00; // null terminator

    return activator_send_raw(ACTIVATOR_OP_HELLO_ACK, rx_seq, payload, pos);
}

//==============================================================================
// START_ACK 响应
//==============================================================================
static int responder_start_ack(uint8_t rx_seq, uint8_t status)
{
    uint8_t payload[2];
    payload[0] = rx_seq;
    payload[1] = status;
    return activator_send_raw(ACTIVATOR_OP_START_ACK, s_tx_seq++, payload, 2);
}

//==============================================================================
// STOP_ACK 响应
//==============================================================================
static int responder_stop_ack(uint8_t rx_seq)
{
    uint8_t payload[5];
    payload[0] = rx_seq;
    payload[1] = (uint8_t)(s_activated_count & 0xFF);
    payload[2] = (uint8_t)((s_activated_count >> 8) & 0xFF);
    payload[3] = (uint8_t)((s_activated_count >> 16) & 0xFF);
    payload[4] = (uint8_t)((s_activated_count >> 24) & 0xFF);
    return activator_send_raw(ACTIVATOR_OP_STOP_ACK, s_tx_seq++, payload, 5);
}

//==============================================================================
// HEARTBEAT 发送（协议线程中轮询）
//==============================================================================
static void heartbeat_check(void)
{
    if (s_state != ACTIVATOR_STATE_READY) return;

    uint32_t now = os_get_sys_time();
    uint32_t elapsed_ms = (now >= s_last_heartbeat_tick)
        ? (now - s_last_heartbeat_tick)
        : (0xFFFFFFFFU - s_last_heartbeat_tick + now);

    if (elapsed_ms >= ACTIVATOR_HEARTBEAT_MS) {
        uint8_t payload[8];
        uint32_t activated = s_activated_count;
        uint32_t remaining = (s_quota > activated) ? (s_quota - activated) : 0;

        payload[0] = (uint8_t)(activated & 0xFF);
        payload[1] = (uint8_t)((activated >> 8) & 0xFF);
        payload[2] = (uint8_t)((activated >> 16) & 0xFF);
        payload[3] = (uint8_t)((activated >> 24) & 0xFF);
        payload[4] = (uint8_t)(remaining & 0xFF);
        payload[5] = (uint8_t)((remaining >> 8) & 0xFF);
        payload[6] = (uint8_t)((remaining >> 16) & 0xFF);
        payload[7] = (uint8_t)((remaining >> 24) & 0xFF);

        activator_send_raw(ACTIVATOR_OP_HEARTBEAT, s_tx_seq++, payload, 8);
        s_last_heartbeat_tick = now;
    }
}

//==============================================================================
// NACK 响应
//==============================================================================
static int responder_nack(uint8_t bad_seq, uint8_t reason)
{
    uint8_t payload[2];
    payload[0] = bad_seq;
    payload[1] = reason;
    return activator_send_raw(ACTIVATOR_OP_NACK, s_tx_seq++, payload, 2);
}

//==============================================================================
// 状态转换辅助
//==============================================================================
static void enter_ready(uint32_t quota)
{
    s_state = ACTIVATOR_STATE_READY;
    s_quota = quota;
    s_activated_count = 0;
    s_tx_seq = 0;
    s_last_heartbeat_tick = os_get_sys_time(); // 立即可发第一次心跳

    SYS_LOG_INF("State: IDLE -> READY (quota=%lu)", (unsigned long)quota);
}

static void enter_idle(void)
{
    s_state = ACTIVATOR_STATE_IDLE;
    s_quota = 0;
    SYS_LOG_INF("State: READY -> IDLE (session activations=%lu)", (unsigned long)s_activated_count);
}

//==============================================================================
// ACTIVATION_ACK 处理（来自上位机）
//==============================================================================
// ACTIVATION_ACK 处理（来自上位机）
// payload: [mac(6)][status(1)][reason(N+1)]
//==============================================================================
static void handle_activation_ack(const uint8_t *payload, size_t len)
{
    if (len < 7) { // 至少需要 MAC(6) + status(1)
        responder_nack(0xFF, ACTIVATOR_NACK_BAD_PAYLOAD);
        return;
    }

    uint8_t mac[6];
    memcpy(mac, payload, 6);
    uint8_t status = payload[6];

    SYS_LOG_INF("ACK for MAC "MACSTR" status=%d", MAC2STR(mac), status);

    switch (status) {
        case ACTIVATOR_ACK_ACCEPTED: {
            s_activated_count++;
            SYS_LOG_INF("ACK ACCEPTED for MAC "MACSTR" (count=%lu)",
                        MAC2STR(mac), (unsigned long)s_activated_count);

            // 触发回调，通知应用层向对应 slave 发送激活许可
            uint8_t product_id = 0;
            if (pending_find_by_mac(mac, &product_id)) {
                if (s_activation_accepted_cb != NULL) {
                    char device_id[18];
                    snprintf(device_id, sizeof(device_id),
                             "%02X-%02X-%02X-%02X-%02X-%02X",
                             mac[0], mac[1], mac[2],
                             mac[3], mac[4], mac[5]);
                    s_activation_accepted_cb(device_id, product_id);
                }
            }
            pending_remove_by_mac(mac);
            break;
        }
        case ACTIVATOR_ACK_DUPLICATE: {
            SYS_LOG_WRN("ACK DUPLICATE for MAC "MACSTR, MAC2STR(mac));
            // 先获取 product_id，再移除
            uint8_t dup_product_id = 0;
            pending_find_by_mac(mac, &dup_product_id);
            pending_remove_by_mac(mac);
            // 触发回调，通知应用层向对应 slave 发送错误通知（停止广播+红灯）
            if (s_activation_duplicate_cb != NULL) {
                SYS_LOG_WRN("Triggering duplicate callback for MAC "MACSTR" product_id=0x%02X",
                            MAC2STR(mac), dup_product_id);
                char device_id[18];
                snprintf(device_id, sizeof(device_id),
                         "%02X-%02X-%02X-%02X-%02X-%02X",
                         mac[0], mac[1], mac[2],
                         mac[3], mac[4], mac[5]);
                s_activation_duplicate_cb(device_id, dup_product_id);
            }
            break;
        }
        case ACTIVATOR_ACK_QUOTA_REACHED:
            SYS_LOG_INF("ACK QUOTA_REACHED, transitioning to IDLE");
            pending_clear();
            enter_idle();
            break;
        case ACTIVATOR_ACK_SERVER_ERROR:
            SYS_LOG_WRN("ACK SERVER_ERROR for MAC "MACSTR, MAC2STR(mac));
            pending_remove_by_mac(mac);
            break;
        case ACTIVATOR_ACK_INVALID:
            SYS_LOG_ERR("ACK INVALID for MAC "MACSTR, MAC2STR(mac));
            pending_remove_by_mac(mac);
            break;
        default:
            SYS_LOG_WRN("ACK unknown status=0x%02X for MAC "MACSTR, status, MAC2STR(mac));
            pending_remove_by_mac(mac);
            break;
    }
}

//==============================================================================
// 帧解析主循环（状态机驱动）
//==============================================================================
static void parser_loop(void)
{
    // 批量读取 UART 数据到环形缓冲区
    uint8_t tmp[128];
    int n = sb_data_port_read(s_proto_port, tmp, sizeof(tmp), 0);
    if (n > 0) {
        ring_buff_write(&s_ring, tmp, n);
    }

    while (ring_available() > 0) {
        uint8_t byte;
        if (ring_buff_peek(&s_ring, &byte, 1) == 0) break;

        bool consumed = false;

        switch (s_parser_state) {
            case PARSER_SOF_FIRST:
                if (byte == 0xAA) {
                    s_parser_state = PARSER_SOF_SECOND;
                    consumed = true;
                    ring_buff_read(&s_ring, &byte, 1); // 消费
                } else {
                    // 丢弃非 SOF 字节
                    ring_buff_read(&s_ring, &byte, 1);
                }
                break;

            case PARSER_SOF_SECOND:
                if (byte == 0x55) {
                    s_parser_state = PARSER_LEN_LO;
                    consumed = true;
                    ring_buff_read(&s_ring, &byte, 1);
                } else {
                    // 不是 0x55，重新找 SOF
                    parser_reset();
                }
                break;

            case PARSER_LEN_LO:
                s_frame[0] = 0xAA;
                s_frame[1] = 0x55;
                s_frame[2] = byte;
                s_frame_pos = 3;
                s_parser_state = PARSER_LEN_HI;
                consumed = true;
                ring_buff_read(&s_ring, &byte, 1);
                break;

            case PARSER_LEN_HI:
                s_frame[s_frame_pos++] = byte;
                s_frame_body_len = s_frame[2] | ((uint16_t)s_frame[3] << 8);
                if (s_frame_body_len > 1026) {
                    // LEN 超出范围，丢弃当前 0xAA，重新搜索 SOF
                    SYS_LOG_WRN("Frame LEN too large: %u", s_frame_body_len);
                    responder_nack(0xFF, ACTIVATOR_NACK_FRAME_TOO_LONG);
                    parser_reset();
                } else {
                    s_parser_state = PARSER_OPCODE;
                }
                consumed = true;
                ring_buff_read(&s_ring, &byte, 1);
                break;

            case PARSER_OPCODE:
                s_frame[s_frame_pos++] = byte;
                s_parser_state = PARSER_SEQ;
                consumed = true;
                ring_buff_read(&s_ring, &byte, 1);
                break;

            case PARSER_SEQ:
                s_frame[s_frame_pos++] = byte;
                s_payload_idx = 0;
                if (s_frame_body_len > 2) {
                    s_parser_state = PARSER_PAYLOAD;
                } else {
                    s_parser_state = PARSER_CRC_LO;
                }
                consumed = true;
                ring_buff_read(&s_ring, &byte, 1);
                break;

            case PARSER_PAYLOAD: {
                size_t payload_len = s_frame_body_len - 2;
                if (ring_available() >= payload_len - s_payload_idx) {
                    // payload 可一次读完
                    size_t to_read = payload_len - s_payload_idx;
                    size_t read = ring_buff_read(&s_ring, &s_frame[s_frame_pos], to_read);
                    s_frame_pos += read;
                    s_payload_idx += read;
                    s_parser_state = PARSER_CRC_LO;
                    consumed = true;
                } else {
                    // payload 还未完全到达，暂停解析，等下一批数据
                    consumed = false;
                }
                break;
            }

            case PARSER_CRC_LO:
                s_frame[s_frame_pos++] = byte;
                s_parser_state = PARSER_CRC_HI;
                consumed = true;
                ring_buff_read(&s_ring, &byte, 1);
                break;

            case PARSER_CRC_HI: {
                s_frame[s_frame_pos++] = byte;
                consumed = true;
                ring_buff_read(&s_ring, &byte, 1);

                // 验证 CRC
                // CRC 覆盖 LEN + OPCODE + SEQ + PAYLOAD，从 LEN_L 开始，长度 = body_len + 2
                uint16_t crc_stored = s_frame[s_frame_pos - 2] | ((uint16_t)s_frame[s_frame_pos - 1] << 8);
                uint16_t crc_calc = crc16_ccitt_false(&s_frame[2], s_frame_body_len + 2);
                if (crc_stored != crc_calc) {
                    SYS_LOG_WRN("CRC mismatch: stored=0x%04X calc=0x%04X", crc_stored, crc_calc);
                    responder_nack(0xFF, ACTIVATOR_NACK_BAD_CRC);
                    parser_reset();
                    break;
                }

                // CRC 校验通过，分发消息
                uint8_t opcode = s_frame[4];
                uint8_t seq    = s_frame[5];
                uint8_t *payload = (s_frame_body_len > 2) ? &s_frame[6] : NULL;
                size_t  payload_len = (s_frame_body_len > 2) ? (s_frame_body_len - 2) : 0;

                SYS_LOG_INF("Frame parsed: opcode=0x%02X seq=%u state=%d", opcode, seq, s_state);

                // 立即处理（不在解析线程做耗时操作，只发响应，复杂逻辑在下面 switch）
                switch (opcode) {
                    case ACTIVATOR_OP_HELLO:
                        
                        if (s_state == ACTIVATOR_STATE_IDLE || s_state == ACTIVATOR_STATE_READY) {
                            SYS_LOG_INF("Received HELLO (seq=%u)", seq);
                            responder_hello_ack(seq);
                        }
                        break;
                    case ACTIVATOR_OP_START:
                        if (s_state == ACTIVATOR_STATE_IDLE) {
                            if (payload_len >= 4) {
                                uint32_t quota = payload[0] | ((uint32_t)payload[1] << 8) |
                                                 ((uint32_t)payload[2] << 16) | ((uint32_t)payload[3] << 24);
                                if (quota > 0) {
                                    responder_start_ack(seq, ACTIVATOR_START_OK);
                                    enter_ready(quota);
                                } else {
                                    responder_start_ack(seq, ACTIVATOR_START_INVALID_QUOTA);
                                }
                            }
                        } else {
                            responder_start_ack(seq, ACTIVATOR_START_BUSY);
                        }
                        break;
                    case ACTIVATOR_OP_STOP:
                        if (s_state == ACTIVATOR_STATE_READY) {
                            responder_stop_ack(seq);
                            enter_idle();
                        } else {
                            // IDLE 状态也回 STOP_ACK，session_count=0
                            s_activated_count = 0;
                            responder_stop_ack(seq);
                        }
                        break;
                    case ACTIVATOR_OP_ACTIVATION_ACK:
                        if (s_state == ACTIVATOR_STATE_READY) {
                            SYS_LOG_INF("Received ACTIVATION_ACK (seq=%u)", seq);
                            handle_activation_ack(payload, payload_len);
                        } else {
                            responder_nack(seq, ACTIVATOR_NACK_NOT_READY);
                        }
                        break;
                    default:
                        responder_nack(seq, ACTIVATOR_NACK_UNKNOWN_OP);
                        break;
                }

                parser_reset();
                break;
            }
        }

        // payload 未就绪时跳出循环，等待下一批数据
        if (!consumed && s_parser_state == PARSER_PAYLOAD) {
            break;
        }
    }
}

//==============================================================================
// 协议线程
//==============================================================================
static void activator_proto_thread(void *arg)
{
    (void)arg;
    SYS_LOG_INF("ACTIVATOR proto thread started");

    // 等待 UART 端口真正启动并准备好接收数据
    // 避免在 UART DMA/中断完全就绪前就开始轮询导致首个命令丢失
    os_thread_sleep(50);

    while (s_proto_running) {
        parser_loop();
        heartbeat_check();
        os_thread_sleep(5);
    }

    SYS_LOG_INF("ACTIVATOR proto thread exited");
    vTaskDelete(NULL);
}

//==============================================================================
// 公开 API 实现
//==============================================================================
int activator_proto_init(void)
{
    if (s_proto_running) {
        SYS_LOG_WRN("Already initialized");
        return 0;
    }

    // 初始化环形缓冲区
    if (!s_ring_init) {
        int ret = ring_buff_init(&s_ring, s_rx_buf, sizeof(s_rx_buf), false);
        if (ret != 0) {
            SYS_LOG_ERR("Ring buffer init failed: %d", ret);
            return -1;
        }
        s_ring_init = true;
    } else {
        ring_buff_reset(&s_ring);
    }

    // 绑定 UART_QC 端口
    s_uart_num = g_cfg_board->uart_qc.id;
    s_proto_port = sb_uart_port_bind(
        g_cfg_board->uart_qc.id,
        g_cfg_board->uart_qc.br,
        g_cfg_board->uart_qc.pin_txd.pin,
        g_cfg_board->uart_qc.pin_rxd.pin,
        g_cfg_board->uart_qc.irq_prior,
        2048,
        0,
        NULL);
    if (s_proto_port == NULL) {
        SYS_LOG_ERR("UART_QC port bind failed");
        return -1;
    }

    int ret = sb_data_port_start(s_proto_port);
    if (ret != 0) {
        SYS_LOG_ERR("UART_QC port start failed: %d", ret);
        return -1;
    }

    // 重置状态
    s_state = ACTIVATOR_STATE_IDLE;
    s_quota = 0;
    s_activated_count = 0;
    s_tx_seq = 0;
    s_last_rx_seq = 0;
    parser_reset();

    // 启动协议线程
    s_proto_running = true;
    os_thread_create(&s_proto_thread,
                     "activator_proto",
                     activator_proto_thread,
                     NULL,
                     4096,
                     6);

    SYS_LOG_INF("ACTIVATOR protocol initialized (UART_NUM=%d, TX=%d, RX=%d, BR=%lu)",
                (int)g_cfg_board->uart_qc.id,
                (int)g_cfg_board->uart_qc.pin_txd.pin,
                (int)g_cfg_board->uart_qc.pin_rxd.pin,
                (unsigned long)g_cfg_board->uart_qc.br);
    return 0;
}

int activator_proto_deinit(void)
{
    if (!s_proto_running) return 0;

    s_proto_running = false;
    os_thread_sleep(100);

    if (s_proto_port != NULL) {
        sb_data_port_stop(s_proto_port);
        s_proto_port = NULL;
    }

    s_state = ACTIVATOR_STATE_IDLE;
    s_quota = 0;
    s_activated_count = 0;
    s_ring_init = false;
    pending_clear();
    s_activation_accepted_cb = NULL;

    SYS_LOG_INF("ACTIVATOR protocol deinitialized");
    return 0;
}

int activator_proto_send_activation(
    const char *device_id,
    const char *sn,
    const char *firmware_version,
    const char *activated_at,
    const char *region,
    const char *remark,
    const uint8_t mac[6],
    uint8_t product_id)
{
    if (device_id == NULL || device_id[0] == '\0') {
        SYS_LOG_ERR("deviceId is required and cannot be empty");
        return -1;
    }

    if (s_state != ACTIVATOR_STATE_READY) {
        SYS_LOG_WRN("Not in READY state, ACTIVATION ignored");
        return -1;
    }

    // 用 cJSON 构建 payload
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) return -1;

    cJSON_AddStringToObject(root, "deviceId", device_id);
    if (sn && sn[0]) cJSON_AddStringToObject(root, "sn", sn);
    if (firmware_version && firmware_version[0])
        cJSON_AddStringToObject(root, "firmwareVersion", firmware_version);
    if (activated_at && activated_at[0])
        cJSON_AddStringToObject(root, "activatedAt", activated_at);
    if (region && region[0]) cJSON_AddStringToObject(root, "region", region);
    if (remark && remark[0]) cJSON_AddStringToObject(root, "remark", remark);

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (json_str == NULL) {
        SYS_LOG_ERR("JSON serialization failed");
        return -1;
    }

    if (strlen(json_str) > 1024) {
        free(json_str);
        SYS_LOG_ERR("JSON payload exceeds 1024 bytes");
        return -1;
    }

    uint8_t seq = s_tx_seq++;
    int ret = activator_send_raw(ACTIVATOR_OP_ACTIVATION, seq, json_str, strlen(json_str));
    if (ret > 0) {
        // 记录到 pending 表（按 MAC 索引），以便 ACTIVATION_ACK 时回调通知应用层
        if (mac != NULL) {
            pending_add_by_mac(mac, product_id);
        }
    }
    SYS_LOG_INF("ACTIVATION sent: %s", json_str);
    free(json_str);
    return ret;
}
// ACTIVATION_SUCCESS 
int activator_proto_send_activation_success(
    const char *device_id,
    const char *sn,
    const char *firmware_version,
    const char *activated_at,
    const char *region,
    const char *remark)
{
    if (device_id == NULL || device_id[0] == '\0') {
        SYS_LOG_ERR("deviceId is required and cannot be empty");
        return -1;
    }

    if (s_state != ACTIVATOR_STATE_READY) {
        SYS_LOG_WRN("Not in READY state, ACTIVATION_SUCCESS ignored");
        return -1;
    }

    // 用 cJSON 构建 payload
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) return -1;

    cJSON_AddStringToObject(root, "deviceId", device_id);
    if (sn && sn[0]) cJSON_AddStringToObject(root, "sn", sn);
    if (firmware_version && firmware_version[0])
        cJSON_AddStringToObject(root, "firmwareVersion", firmware_version);
    if (activated_at && activated_at[0])
        cJSON_AddStringToObject(root, "activatedAt", activated_at);
    if (region && region[0]) cJSON_AddStringToObject(root, "region", region);
    if (remark && remark[0]) cJSON_AddStringToObject(root, "remark", remark);

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (json_str == NULL) {
        SYS_LOG_ERR("JSON serialization failed");
        return -1;
    }

    if (strlen(json_str) > 1024) {
        free(json_str);
        SYS_LOG_ERR("JSON payload exceeds 1024 bytes");
        return -1;
    }

    int ret = activator_send_raw(ACTIVATOR_OP_ACTIVATION_SUCCESS, s_tx_seq++, json_str, strlen(json_str));
    SYS_LOG_INF("ACTIVATION_SUCCESS sent: %s", json_str);
    free(json_str);
    return ret;
}

activator_state_t activator_proto_get_state(void)
{
    return s_state;
}

uint32_t activator_proto_get_activated_count(void)
{
    return s_activated_count;
}