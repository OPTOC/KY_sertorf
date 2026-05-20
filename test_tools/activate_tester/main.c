/*
 * Activate Tester - Interactive Host PC Simulator
 * Acts as APP/Host PC to test ESP32 activation system via UART
 *
 * Protocol: UART QC (same as activator_proto)
 * Frame format: AA 55 LEN_LO LEN_HI OPCODE SEQ PAYLOAD... CRC_LO CRC_HI
 *
 * Commands:
 *   hello        - Send HELLO to discover device
 *   start <n>    - Start session with quota n
 *   stop         - Stop session
 *   ack <seq> <status> - Send ACTIVATION_ACK (ACCEPTED/DUPLICATE/QUOTA/SERVER/INVALID)
 *   send <id> [sn] - Send ACTIVATION frame for device
 *   status       - Show protocol state
 *   cache        - Show cached activations
 *   clear        - Clear cache
 *   auto <n>     - Auto-test: activate n devices
 *   batch <file> - Run commands from file
 *   help         - Show this help
 *   quit         - Exit
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <termios.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/select.h>
#include <signal.h>
#include <time.h>

#include "test_utils.h"

#define VERSION "v1.0"

//==============================================================================
// UART Handle
//==============================================================================

typedef struct {
    int fd;
    int baud;
    char port[64];
    int connected;
} uart_ctx_t;

static uart_ctx_t g_uart = {-1, 115200, "", 0};

//==============================================================================
// Protocol Constants (from activator_proto.h)
//==============================================================================

#define OP_HELLO           0x01
#define OP_HELLO_ACK       0x81
#define OP_START           0x02
#define OP_START_ACK       0x82
#define OP_STOP            0x03
#define OP_STOP_ACK        0x83
#define OP_HEARTBEAT       0x04
#define OP_ACTIVATION      0x10
#define OP_ACTIVATION_ACK  0x90
#define OP_ACTIVATION_SUCCESS  0x11
#define OP_NACK            0x7F

#define ACK_ACCEPTED       0x00
#define ACK_DUPLICATE      0x01
#define ACK_QUOTA_REACHED  0x02
#define ACK_SERVER_ERROR   0x03
#define ACK_INVALID        0x04

static const char *ack_status_str[] = {
    "ACCEPTED", "DUPLICATE", "QUOTA_REACHED", "SERVER_ERROR", "INVALID", "UNKNOWN"
};

// Device state
typedef enum {
    HOST_IDLE = 0,
    HOST_READY = 1
} host_state_t;

static host_state_t g_state = HOST_IDLE;
static uint32_t g_activated_count = 0;

//==============================================================================
// CRC-16/CCITT-FALSE
//==============================================================================

static uint16_t crc16_ccitt_false(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= ((uint16_t)data[i]) << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

//==============================================================================
// Frame Building
//==============================================================================

static int build_frame(uint8_t *out, size_t out_size,
                       uint8_t opcode, uint8_t seq,
                       const void *payload, size_t p_len) {
    size_t body_len = 2 + p_len;
    if (body_len > 1026) return -1;
    size_t total = 6 + body_len;
    if (out_size < total) return -1;

    out[0] = 0xAA;
    out[1] = 0x55;
    out[2] = (uint8_t)(body_len & 0xFF);
    out[3] = (uint8_t)((body_len >> 8) & 0xFF);
    out[4] = opcode;
    out[5] = seq;
    if (p_len > 0 && payload != NULL) {
        memcpy(&out[6], payload, p_len);
    }

    uint16_t crc = crc16_ccitt_false(&out[2], 2 + body_len);
    out[6 + p_len + 0] = (uint8_t)(crc & 0xFF);
    out[6 + p_len + 1] = (uint8_t)((crc >> 8) & 0xFF);

    return (int)total;
}

//==============================================================================
// Frame Parsing
//==============================================================================

static int parse_frame(const uint8_t *frame, size_t len,
                       uint8_t *opcode, uint8_t *seq,
                       uint8_t *payload, size_t *payload_len) {
    if (len < 8) return -1;
    if (frame[0] != 0xAA || frame[1] != 0x55) return -1;

    uint16_t body_len = frame[2] | ((uint16_t)frame[3] << 8);
    if (body_len > 1026) return -1;

    size_t expected_len = 6 + body_len;
    if (len < expected_len) return -1;

    uint16_t crc_stored = frame[expected_len - 2] | ((uint16_t)frame[expected_len - 1] << 8);
    uint16_t crc_calc = crc16_ccitt_false(&frame[2], body_len + 2);
    if (crc_stored != crc_calc) {
        printf("  [CRC MISMATCH] stored=0x%04X calc=0x%04X\n", crc_stored, crc_calc);
        return -1;
    }

    *opcode = frame[4];
    *seq = frame[5];
    if (body_len > 2) {
        *payload_len = body_len - 2;
        memcpy(payload, &frame[6], *payload_len);
    } else {
        *payload_len = 0;
    }

    return (int)expected_len;
}

//==============================================================================
// UART Operations
//==============================================================================

static int uart_open(const char *port, int baud) {
    struct termios tty;

    g_uart.fd = open(port, O_RDWR | O_NOCTTY);
    if (g_uart.fd < 0) {
        printf(COLOR_RED "[ERROR]" COLOR_RESET " Cannot open %s: %s\n", port, strerror(errno));
        return -1;
    }

    if (tcgetattr(g_uart.fd, &tty) != 0) {
        printf(COLOR_RED "[ERROR]" COLOR_RESET " tcgetattr failed: %s\n", strerror(errno));
        close(g_uart.fd);
        return -1;
    }

    speed_t speed;
    switch (baud) {
        case 9600:   speed = B9600;   break;
        case 19200:  speed = B19200;  break;
        case 38400:  speed = B38400;  break;
        case 57600:  speed = B57600;  break;
        case 115200: speed = B115200; break;
        case 230400: speed = B230400; break;
        case 460800: speed = B460800; break;
        case 921600: speed = B921600; break;
        default:    speed = B115200; break;
    }

    cfsetospeed(&tty, speed);
    cfsetispeed(&tty, speed);

    tty.c_cflag = (tty.c_cflag & ~CSIZE) | CS8;
    tty.c_iflag &= ~(IGNBRK | BRKINT | ICRNL | INLCR | IGNCR);
    tty.c_lflag = 0;
    tty.c_oflag = 0;
    tty.c_cc[VMIN] = 0;
    tty.c_cc[VTIME] = 10;  // 1 second timeout

    tty.c_iflag &= ~(IXON | IXOFF | IXANY);
    tty.c_cflag |= (CLOCAL | CREAD);
    tty.c_cflag &= ~(PARENB | PARODD | CSTOPB | CRTSCTS);

    if (tcsetattr(g_uart.fd, TCSANOW, &tty) != 0) {
        printf(COLOR_RED "[ERROR]" COLOR_RESET " tcsetattr failed: %s\n", strerror(errno));
        close(g_uart.fd);
        return -1;
    }

    strncpy(g_uart.port, port, sizeof(g_uart.port) - 1);
    g_uart.baud = baud;
    g_uart.connected = 1;

    // Flush buffers
    tcflush(g_uart.fd, TCIOFLUSH);

    printf(COLOR_GREEN "[OK]" COLOR_RESET " Opened %s @ %d baud\n", port, baud);
    return 0;
}

static void uart_close(void) {
    if (g_uart.fd >= 0) {
        close(g_uart.fd);
        g_uart.fd = -1;
        g_uart.connected = 0;
    }
}

static int uart_write(const uint8_t *data, size_t len) {
    if (g_uart.fd < 0) return -1;
    int n = write(g_uart.fd, data, len);
    if (n < 0) {
        printf(COLOR_RED "[ERROR]" COLOR_RESET " Write failed: %s\n", strerror(errno));
        return -1;
    }
    return n;
}

static int uart_read_timeout(uint8_t *buf, size_t max_len, int timeout_ms) {
    if (g_uart.fd < 0) return -1;

    fd_set rfds;
    struct timeval tv;

    FD_ZERO(&rfds);
    FD_SET(g_uart.fd, &rfds);

    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    int ret = select(g_uart.fd + 1, &rfds, NULL, NULL, &tv);
    if (ret <= 0) {
        if (ret < 0) printf("[DEBUG] select error: %s\n", strerror(errno));
        return 0;  // Timeout or error
    }

    ret = read(g_uart.fd, buf, max_len);
    if (ret < 0 && errno != EAGAIN) {
        printf("[DEBUG] read error: %s\n", strerror(errno));
        return -1;
    }
    printf("[DEBUG] read() returned %d bytes\n", ret);
    return ret;
}

static int uart_read_frame(uint8_t *buf, size_t max_len, int timeout_ms) {
    int total = 0;
    uint8_t tmp[256];
    int n;

    // Read until we get a complete frame or timeout
    time_t start = time(NULL);
    while (total < (int)max_len) {
        if (timeout_ms > 0 && (time(NULL) - start) * 1000 > timeout_ms) break;

        n = uart_read_timeout(tmp, sizeof(tmp), 100);
        if (n <= 0) {
            if (total > 0) break;  // Got some data, return it
            continue;
        }

        if (total + n > (int)max_len) n = max_len - total;
        memcpy(buf + total, tmp, n);
        total += n;

        // Check if we have at least 8 bytes and a valid SOF
        if (total >= 8 && buf[0] == 0xAA && buf[1] == 0x55) {
            uint16_t body_len = buf[2] | ((uint16_t)buf[3] << 8);
            size_t expected = 6 + body_len;
            if (total >= (int)expected) break;  // Got complete frame
        }
    }

    return total;
}

//==============================================================================
// Protocol Handlers
//==============================================================================

static void handle_hello_ack(uint8_t seq, const uint8_t *payload, size_t len) {
    if (len < 4) {
        printf("  HELLO_ACK: payload too short\n");
        return;
    }

    printf("  Protocol version: 0x%02X\n", payload[0]);
    printf("  HW version: %d.%d.%d\n", payload[1], payload[2], payload[3]);

    if (len > 10) {
        printf("  MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
               payload[4], payload[5], payload[6], payload[7], payload[8], payload[9]);
    }

    size_t fw_start = 10;
    if (len > fw_start && payload[fw_start] != 0) {
        printf("  Firmware: ");
        for (size_t i = fw_start; i < len && payload[i] != 0; i++) {
            putchar(payload[i]);
        }
        printf("\n");
    }
}

static void handle_start_ack(uint8_t seq, const uint8_t *payload, size_t len) {
    if (len < 2) return;

    uint8_t echo_seq = payload[0];
    uint8_t status = payload[1];

    printf("  Echo SEQ: %u\n", echo_seq);
    printf("  Status: ");

    if (status == 0x00) {
        printf(COLOR_GREEN "OK" COLOR_RESET "\n");
        g_state = HOST_READY;
    } else if (status == 0x01) {
        printf(COLOR_YELLOW "BUSY" COLOR_RESET "\n");
    } else if (status == 0x02) {
        printf(COLOR_RED "INVALID_QUOTA" COLOR_RESET "\n");
    } else {
        printf("UNKNOWN (0x%02X)\n", status);
    }
}

static void handle_stop_ack(uint8_t seq, const uint8_t *payload, size_t len) {
    if (len < 5) return;

    uint8_t echo_seq = payload[0];
    uint32_t count = payload[1] | ((uint32_t)payload[2] << 8) |
                     ((uint32_t)payload[3] << 16) | ((uint32_t)payload[4] << 24);

    printf("  Echo SEQ: %u\n", echo_seq);
    printf("  Session activated count: %lu\n", (unsigned long)count);

    g_state = HOST_IDLE;
}

static void handle_activation(uint8_t seq, const uint8_t *payload, size_t len) {
    printf("  ACTIVATION (seq=%u, %zu bytes)\n", seq, len);

    if (payload == NULL || len == 0) return;

    // Parse JSON payload
    // Look for deviceId field
    char *json = (char*)payload;
    json[len] = '\0';  // Null terminate for string functions

    char *dev_id = strstr(json, "\"deviceId\"");
    if (dev_id) {
        dev_id = strchr(dev_id, ':');
        if (dev_id) {
            dev_id++;
            while (*dev_id == ' ' || *dev_id == '"') dev_id++;
            char *end = strchr(dev_id, '"');
            if (end) *end = '\0';
            printf("  Device: %s\n", dev_id);
        }
    }

    // Look for region
    char *region = strstr(json, "\"region\"");
    if (region) {
        region = strchr(region, ':');
        if (region) {
            region++;
            while (*region == ' ' || *region == '"') region++;
            char *end = strchr(region, '"');
            if (end) *end = '\0';
            printf("  Region: %s\n", region);
        }
    }
}

static void handle_activation_ack(const uint8_t *payload, size_t len) {
    if (len < 7) return; // mac(6) + status(1)

    uint8_t mac[6];
    memcpy(mac, payload, 6);
    uint8_t status = payload[6];

    printf("  ACTIVATION_ACK (MAC=%02X:%02X:%02X:%02X:%02X:%02X status=%s)\n",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
           ack_status_str[status < 5 ? status : 5]);
}

static void handle_heartbeat(uint8_t seq, const uint8_t *payload, size_t len) {
    if (len < 8) return;

    uint32_t activated = payload[0] | ((uint32_t)payload[1] << 8) |
                         ((uint32_t)payload[2] << 16) | ((uint32_t)payload[3] << 24);
    uint32_t remaining = payload[4] | ((uint32_t)payload[5] << 8) |
                         ((uint32_t)payload[6] << 16) | ((uint32_t)payload[7] << 24);

    printf("  Activated: %lu, Remaining quota: %lu\n",
           (unsigned long)activated, (unsigned long)remaining);

    g_activated_count = activated;
}

static void handle_nack(uint8_t seq, const uint8_t *payload, size_t len) {
    if (len < 2) return;

    printf(COLOR_RED "  NACK received!" COLOR_RESET "\n");
    printf("  Bad SEQ: %u, Reason: 0x%02X\n", payload[0], payload[1]);

    switch (payload[1]) {
        case 0x01: printf("    -> BAD_CRC\n"); break;
        case 0x02: printf("    -> UNKNOWN_OPCODE\n"); break;
        case 0x03: printf("    -> BAD_PAYLOAD\n"); break;
        case 0x04: printf("    -> NOT_READY\n"); break;
        case 0x05: printf("    -> FRAME_TOO_LONG\n"); break;
        default:   printf("    -> Unknown reason\n"); break;
    }
}

//==============================================================================
// Command Handlers
//==============================================================================

static int cmd_hello(void) {
    printf("\n>> Sending HELLO...\n");

    uint8_t frame[32];
    int len = build_frame(frame, sizeof(frame), OP_HELLO, 0x00, NULL, 0);
    if (len < 0) return -1;

    printf("  TX: ");
    for (int i = 0; i < len; i++) printf("%02X ", frame[i]);
    printf("\n");

    uart_write(frame, len);

    // Wait for response
    uint8_t rx[256];
    int n = uart_read_frame(rx, sizeof(rx), 2000);
    if (n > 0) {
        printf("  RX (%d bytes): ", n);
        for (int i = 0; i < n && i < 32; i++) printf("%02X ", rx[i]);
        printf("\n");

        uint8_t opcode, seq;
        uint8_t payload[256];
        size_t p_len = 0;

        if (parse_frame(rx, n, &opcode, &seq, payload, &p_len) > 0) {
            printf("  OPCODE: 0x%02X, SEQ: %u\n", opcode, seq);
            if (opcode == OP_HELLO_ACK) {
                handle_hello_ack(seq, payload, p_len);
            } else {
                printf(COLOR_YELLOW "  [UNEXPECTED] Expected HELLO_ACK\n" COLOR_RESET);
            }
        }
    } else {
        printf(COLOR_YELLOW "  [TIMEOUT] No response\n" COLOR_RESET);
    }

    return 0;
}

static int cmd_start(int quota) {
    if (g_state != HOST_IDLE) {
        printf(COLOR_YELLOW "[WARN]" COLOR_RESET " Already in READY state. Send STOP first.\n");
        return -1;
    }

    printf("\n>> Sending START (quota=%d)...\n", quota);

    uint8_t payload[4] = {
        (uint8_t)(quota & 0xFF),
        (uint8_t)((quota >> 8) & 0xFF),
        (uint8_t)((quota >> 16) & 0xFF),
        (uint8_t)((quota >> 24) & 0xFF)
    };

    uint8_t frame[32];
    int len = build_frame(frame, sizeof(frame), OP_START, 0x00, payload, 4);
    if (len < 0) return -1;

    printf("  TX: ");
    for (int i = 0; i < len; i++) printf("%02X ", frame[i]);
    printf("\n");

    uart_write(frame, len);

    // Wait for response
    uint8_t rx[256];
    int n = uart_read_frame(rx, sizeof(rx), 2000);
    if (n > 0) {
        printf("  RX (%d bytes): ", n);
        for (int i = 0; i < n && i < 32; i++) printf("%02X ", rx[i]);
        printf("\n");

        uint8_t opcode, seq;
        uint8_t payload_r[64];
        size_t p_len = 0;

        if (parse_frame(rx, n, &opcode, &seq, payload_r, &p_len) > 0) {
            printf("  OPCODE: 0x%02X, SEQ: %u\n", opcode, seq);
            if (opcode == OP_START_ACK) {
                handle_start_ack(seq, payload_r, p_len);
            } else {
                printf(COLOR_YELLOW "  [UNEXPECTED] Expected START_ACK\n" COLOR_RESET);
            }
        }
    } else {
        printf(COLOR_YELLOW "  [TIMEOUT] No response\n" COLOR_RESET);
    }

    return 0;
}

static int cmd_stop(void) {
    printf("\n>> Sending STOP...\n");

    uint8_t frame[32];
    int len = build_frame(frame, sizeof(frame), OP_STOP, 0x00, NULL, 0);
    if (len < 0) return -1;

    printf("  TX: ");
    for (int i = 0; i < len; i++) printf("%02X ", frame[i]);
    printf("\n");

    uart_write(frame, len);

    // Wait for response
    uint8_t rx[256];
    int n = uart_read_frame(rx, sizeof(rx), 2000);
    if (n > 0) {
        printf("  RX (%d bytes): ", n);
        for (int i = 0; i < n && i < 32; i++) printf("%02X ", rx[i]);
        printf("\n");

        uint8_t opcode, seq;
        uint8_t payload[64];
        size_t p_len = 0;

        if (parse_frame(rx, n, &opcode, &seq, payload, &p_len) > 0) {
            printf("  OPCODE: 0x%02X, SEQ: %u\n", opcode, seq);
            if (opcode == OP_STOP_ACK) {
                handle_stop_ack(seq, payload, p_len);
            } else {
                printf(COLOR_YELLOW "  [UNEXPECTED] Expected STOP_ACK\n" COLOR_RESET);
            }
        }
    } else {
        printf(COLOR_YELLOW "  [TIMEOUT] No response\n" COLOR_RESET);
    }

    return 0;
}

//==============================================================================
// MAC Tracking (for ACTIVATION_ACK)
//==============================================================================
static uint8_t g_last_mac[6] = {0};
static int g_last_mac_set = 0;

// Parse MAC string "XX-XX-XX-XX-XX-XX" or "XX:XX:XX:XX:XX:XX" to bytes
static int parse_mac_str(const char *str, uint8_t mac[6]) {
    int m0, m1, m2, m3, m4, m5;
    if (sscanf(str, "%02X-%02X-%02X-%02X-%02X-%02X", &m0, &m1, &m2, &m3, &m4, &m5) == 6 ||
        sscanf(str, "%02X:%02X:%02X:%02X:%02X:%02X", &m0, &m1, &m2, &m3, &m4, &m5) == 6) {
        mac[0] = (uint8_t)m0; mac[1] = (uint8_t)m1; mac[2] = (uint8_t)m2;
        mac[3] = (uint8_t)m3; mac[4] = (uint8_t)m4; mac[5] = (uint8_t)m5;
        return 0;
    }
    return -1;
}

static int cmd_activation(const char *device_id, const char *sn) {
    printf("\n>> Sending ACTIVATION for %s...\n", device_id);

    // Parse and save MAC for later ACK
    g_last_mac_set = parse_mac_str(device_id, g_last_mac);

    // Build JSON payload
    char json[512];
    int pos = 0;
    pos += snprintf(json + pos, sizeof(json) - pos, "{\"deviceId\":\"%s\"", device_id);
    if (sn && sn[0]) {
        pos += snprintf(json + pos, sizeof(json) - pos, ",\"sn\":\"%s\"", sn);
    }
    pos += snprintf(json + pos, sizeof(json) - pos, ",\"firmwareVersion\":\"v1.0.0\"");
    pos += snprintf(json + pos, sizeof(json) - pos, ",\"region\":\"SERTRF\"}");
    printf("  Payload: %s\n", json);

    uint8_t frame[1024];
    static uint8_t tx_seq = 0;
    int len = build_frame(frame, sizeof(frame), OP_ACTIVATION, tx_seq++, json, strlen(json));
    if (len < 0) return -1;

    printf("  TX (%d bytes): ", len);
    for (int i = 0; i < len && i < 32; i++) printf("%02X ", frame[i]);
    if (len > 32) printf("...");
    printf("\n");

    uart_write(frame, len);

    return 0;
}

static int cmd_ack(const uint8_t mac[6], uint8_t status) {
    printf("\n>> Sending ACTIVATION_ACK for MAC %02X:%02X:%02X:%02X:%02X:%02X status=%s...\n",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
           ack_status_str[status < 5 ? status : 5]);

    uint8_t payload[8] = {0};  // mac(6) + status(1) + null reason(1)
    memcpy(payload, mac, 6);
    payload[6] = status;
    payload[7] = 0;

    uint8_t frame[32];
    int len = build_frame(frame, sizeof(frame), OP_ACTIVATION_ACK, 0x00, payload, 8);
    if (len < 0) return -1;

    printf("  TX: ");
    for (int i = 0; i < len; i++) printf("%02X ", frame[i]);
    printf("\n");

    uart_write(frame, len);

    if (status == ACK_ACCEPTED) {
        g_activated_count++;
        printf("  Activated count: %lu\n", (unsigned long)g_activated_count);
    }

    return 0;
}

static void cmd_status(void) {
    printf("\n=== Protocol Status ===\n");
    printf("  State: %s\n", g_state == HOST_READY ? "READY" : "IDLE");
    printf("  Activated count: %lu\n", (unsigned long)g_activated_count);
    printf("  Last MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
           g_last_mac[0], g_last_mac[1], g_last_mac[2],
           g_last_mac[3], g_last_mac[4], g_last_mac[5]);
    printf("  UART: %s @ %d\n", g_uart.connected ? g_uart.port : "NOT CONNECTED", g_uart.baud);
    printf("========================\n");
}

// Parse MAC string: supports "F412FA447CC8" (12 hex) or "F4-12-FA-44-7C-C8" (dash-separated)
static int parse_mac_hex(const char *hex_str, uint8_t mac[6]) {
    size_t len = strlen(hex_str);
    if (len == 12) {
        // Raw hex: F412FA447CC8
        for (int i = 0; i < 6; i++) {
            unsigned int byte;
            if (sscanf(hex_str + i * 2, "%02X", &byte) != 1) return -1;
            mac[i] = (uint8_t)byte;
        }
        return 0;
    } else if (len == 17) {
        // Dash-separated: F4-12-FA-44-7C-C8
        int m0, m1, m2, m3, m4, m5;
        if (sscanf(hex_str, "%02X-%02X-%02X-%02X-%02X-%02X", &m0, &m1, &m2, &m3, &m4, &m5) == 6) {
            mac[0] = (uint8_t)m0; mac[1] = (uint8_t)m1; mac[2] = (uint8_t)m2;
            mac[3] = (uint8_t)m3; mac[4] = (uint8_t)m4; mac[5] = (uint8_t)m5;
            return 0;
        }
    }
    return -1;
}

// Extract deviceId from ACTIVATION JSON payload (e.g. {"deviceId":"F4-12-FA-44-7C-C8",...})
static int extract_deviceid_from_json(const char *json, uint8_t mac[6]) {
    const char *p = strstr(json, "\"deviceId\"");
    if (!p) return -1;
    p = strchr(p, ':');
    if (!p) return -1;
    p++;
    while (*p == ' ' || *p == '"') p++;
    char *end = strchr(p, '"');
    if (!end) return -1;
    size_t len = end - p;
    if (len < 12) return -1;
    char tmp[32];
    if (len >= sizeof(tmp)) len = sizeof(tmp) - 1;
    memcpy(tmp, p, len);
    tmp[len] = '\0';
    return parse_mac_hex(tmp, mac);
}

static int cmd_recv(int timeout_ms) {
    if (!g_uart.connected) {
        printf(COLOR_RED "[ERROR]" COLOR_RESET " UART not connected\n");
        return -1;
    }

    if (g_state != HOST_READY) {
        printf(COLOR_YELLOW "[WARN]" COLOR_RESET " Device not in READY state. Send START first.\n");
        return -1;
    }

    printf("\n>> Waiting for ACTIVATION (timeout=%d ms)...\n", timeout_ms);

    time_t start = time(NULL);
    int remaining = timeout_ms;

    while (1) {
        uint8_t rx[1024];
        int n = uart_read_frame(rx, sizeof(rx), remaining);
        if (n <= 0) {
            printf(COLOR_YELLOW "  [TIMEOUT] No ACTIVATION received\n" COLOR_RESET);
            return -1;
        }

        printf("  RX (%d bytes): ", n);
        for (int i = 0; i < n && i < 32; i++) printf("%02X ", rx[i]);
        if (n > 32) printf("...");
        printf("\n");

        uint8_t opcode, seq;
        uint8_t payload[1024];
        size_t p_len = 0;

        if (parse_frame(rx, n, &opcode, &seq, payload, &p_len) <= 0) {
            printf(COLOR_YELLOW "  [SKIP] Frame parse failed, continue waiting...\n" COLOR_RESET);
        } else if (opcode != OP_ACTIVATION) {
            printf(COLOR_YELLOW "  [SKIP] Got opcode=0x%02X (not ACTIVATION), continue waiting...\n" COLOR_RESET,
                   opcode);
        } else {
            // Got ACTIVATION
            payload[p_len] = '\0';
            printf("  ACTIVATION received (seq=%u, %zu bytes)\n", seq, p_len);
            printf("  Payload: %s\n", (char *)payload);

            uint8_t mac[6];
            if (extract_deviceid_from_json((char *)payload, mac) < 0) {
                printf(COLOR_RED "  [ERROR] Cannot parse deviceId from payload\n" COLOR_RESET);
                return -1;
            }

            printf("  Device MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
                   mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

            memcpy(g_last_mac, mac, 6);
            g_last_mac_set = 1;

            uint8_t ack_payload[8] = {mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], ACK_ACCEPTED, 0};
            uint8_t frame[32];
            int len = build_frame(frame, sizeof(frame), OP_ACTIVATION_ACK, 0x00, ack_payload, 8);
            if (len < 0) return -1;

            printf("  TX ACTIVATION_ACK: ");
            for (int i = 0; i < len; i++) printf("%02X ", frame[i]);
            printf("\n");

            uart_write(frame, len);
            g_activated_count++;
            printf("  Activated count: %lu\n", (unsigned long)g_activated_count);
            return 0;
        }

        // Update remaining time
        remaining = timeout_ms - (int)((time(NULL) - start) * 1000);
        if (remaining <= 0) {
            printf(COLOR_YELLOW "  [TIMEOUT] No ACTIVATION received\n" COLOR_RESET);
            return -1;
        }
    }
}

static void cmd_auto_loop(void) {
    if (!g_uart.connected) {
        printf(COLOR_RED "[ERROR]" COLOR_RESET " UART not connected\n");
        return;
    }

    if (g_state != HOST_READY) {
        printf(COLOR_YELLOW "[WARN]" COLOR_RESET " Device not in READY state. Send START first.\n");
        return;
    }

    printf(COLOR_CYAN "\n=== Auto-Loop Mode ===\n" COLOR_RESET);
    printf("  Waiting for ESP32 ACTIVATION frames...\n");
    printf("  ACTIVATION -> ACK(ACCEPTED) -> SUCCESS -> count++\n");
    printf("  Press Ctrl+C to stop\n\n");

    uint32_t loop_count = 0;
    time_t last_print = time(NULL);

    while (1) {
        uint8_t rx[1024];
        int n = uart_read_frame(rx, sizeof(rx), 3000);
        if (n <= 0) {
            // Timeout - ESP32 might be in idle or disconnected
            continue;
        }

        uint8_t opcode, seq;
        uint8_t payload[1024];
        size_t p_len = 0;

        if (parse_frame(rx, n, &opcode, &seq, payload, &p_len) <= 0) {
            printf("[SKIP] Frame parse failed\n");
            continue;
        }

        if (opcode == OP_HEARTBEAT) {
            printf("[%u] HEARTBEAT\n", loop_count);
            continue;
        }

        if (opcode == OP_ACTIVATION) {
            payload[p_len] = '\0';
            loop_count++;

            uint8_t mac[6];
            if (extract_deviceid_from_json((char *)payload, mac) < 0) {
                printf(COLOR_RED "[ERROR] Cannot parse deviceId from ACTIVATION\n" COLOR_RESET);
                continue;
            }

            printf(COLOR_GREEN "[%u] ACTIVATION" COLOR_RESET " MAC=%02X:%02X:%02X:%02X:%02X:%02X  ",
                   loop_count, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

            // Send ACTIVATION_ACK ACCEPTED immediately
            uint8_t ack_payload[8] = {mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], ACK_ACCEPTED, 0};
            uint8_t frame[32];
            int len = build_frame(frame, sizeof(frame), OP_ACTIVATION_ACK, 0x00, ack_payload, 8);
            uart_write(frame, len);

            // Wait for ACTIVATION_SUCCESS
            printf("ACK sent, waiting for SUCCESS...\n");

            time_t start = time(NULL);
            while (time(NULL) - start < 5) {
                uint8_t rx2[1024];
                int m = uart_read_frame(rx2, sizeof(rx2), 2000);
                if (m <= 0) break;

                uint8_t op2, seq2;
                uint8_t pld2[1024];
                size_t pl2 = 0;
                if (parse_frame(rx2, m, &op2, &seq2, pld2, &pl2) > 0) {
                    if (op2 == OP_ACTIVATION_SUCCESS) {
                        pld2[pl2] = '\0';
                        printf(COLOR_GREEN "[%u] SUCCESS" COLOR_RESET " confirmed  ",
                               loop_count);
                        printf("MAC=%02X:%02X:%02X:%02X:%02X:%02X  ",
                               mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
                        g_activated_count++;
                        printf("total=%lu\n", (unsigned long)g_activated_count);
                        break;
                    } else if (op2 == OP_HEARTBEAT) {
                        continue;
                    }
                }
            }

            // Periodic stats
            if (time(NULL) - last_print >= 10) {
                printf(COLOR_CYAN "--- Stats: total=%lu ---\n" COLOR_RESET,
                       (unsigned long)g_activated_count);
                last_print = time(NULL);
            }
            continue;
        }

        printf("[SKIP] opcode=0x%02X\n", opcode);
    }
}

static int cmd_auto(int count) {
    if (!g_uart.connected) {
        printf(COLOR_RED "[ERROR]" COLOR_RESET " UART not connected\n");
        return -1;
    }

    if (g_state == HOST_IDLE) {
        printf(COLOR_YELLOW "[WARN]" COLOR_RESET " Device in IDLE. Run 'start %d' first.\n", count);
        return -1;
    }

    printf(COLOR_CYAN "\n=== Auto-test: %d activations ===\n" COLOR_RESET, count);

    // First send START
    cmd_start(count);

    for (int i = 0; i < count; i++) {
        char device_id[32];
        snprintf(device_id, sizeof(device_id), "AA-BB-CC-DD-EE-%02X", i);

        printf("\n--- Device %d/%d ---\n", i + 1, count);

        // Simulate receiving ACTIVATION from device
        // In real scenario, ESP32 would send ACTIVATION via UART
        // Here we send ACTIVATION to ESP32 (acting as device) for testing
        cmd_activation(device_id, NULL);

        // Wait a bit, then send ACK
        usleep(100000);  // 100ms

        // Send ACCEPTED (ACK uses MAC, not SEQ)
        cmd_ack(g_last_mac, ACK_ACCEPTED);
    }

    printf(COLOR_CYAN "\n=== Auto-test complete: %d devices activated ===\n" COLOR_RESET, count);
    cmd_status();

    return 0;
}

static int cmd_batch(const char *filename) {
    FILE *fp = fopen(filename, "r");
    if (!fp) {
        printf(COLOR_RED "[ERROR]" COLOR_RESET " Cannot open %s: %s\n", filename, strerror(errno));
        return -1;
    }

    printf("Executing commands from %s...\n", filename);

    char line[512];
    int line_num = 0;
    while (fgets(line, sizeof(line), fp)) {
        line_num++;

        // Skip comments and empty lines
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;

        // Remove trailing newline
        size_t len = strlen(line);
        while (len > 0 && (line[len-1] == '\n' || line[len-1] == '\r' || line[len-1] == ' ')) {
            line[--len] = '\0';
        }

        if (len == 0) continue;

        printf("\n--- Line %d: %s ---\n", line_num, line);

        // Parse command
        char cmd[64], arg[512];
        int n = sscanf(line, "%63s %511[^\n]", cmd, arg);
        if (n < 1) continue;

        if (strcmp(cmd, "hello") == 0) {
            cmd_hello();
        } else if (strcmp(cmd, "start") == 0 && n >= 2) {
            cmd_start(atoi(arg));
        } else if (strcmp(cmd, "stop") == 0) {
            cmd_stop();
        } else if (strcmp(cmd, "ack") == 0 && n >= 2) {
            // New format: ack <mac> <status>
            // Example: ack AA-BB-CC-DD-EE-FF ACCEPTED
            char status_str[32];
            uint8_t mac[6];
            if (parse_mac_str(arg, mac) == 0) {
                // Find status after MAC
                char *space = strchr(arg, ' ');
                if (space) {
                    space++;
                    while (*space == ' ') space++;
                    strncpy(status_str, space, sizeof(status_str) - 1);
                    status_str[sizeof(status_str) - 1] = '\0';

                    uint8_t status = ACK_ACCEPTED;
                    if (strcmp(status_str, "DUPLICATE") == 0) status = ACK_DUPLICATE;
                    else if (strcmp(status_str, "QUOTA") == 0) status = ACK_QUOTA_REACHED;
                    else if (strcmp(status_str, "SERVER") == 0) status = ACK_SERVER_ERROR;
                    else if (strcmp(status_str, "INVALID") == 0) status = ACK_INVALID;

                    cmd_ack(mac, status);
                }
            } else {
                printf(COLOR_RED "[ERROR]" COLOR_RESET " Invalid MAC format. Use: ack AA-BB-CC-DD-EE-FF ACCEPTED\n");
            }
        } else if (strcmp(cmd, "send") == 0 && n >= 2) {
            char sn[128] = "";
            if (n >= 3) {
                char *space = strchr(arg, ' ');
                if (space) {
                    *space = '\0';
                    strncpy(sn, space + 1, sizeof(sn) - 1);
                }
            }
            cmd_activation(arg, sn);
        } else if (strcmp(cmd, "status") == 0) {
            cmd_status();
        } else if (strcmp(cmd, "recv") == 0 && n >= 2) {
            cmd_recv(atoi(arg));
        } else if (strcmp(cmd, "sleep") == 0) {
            usleep(atoi(arg) * 1000);
        } else {
            printf(COLOR_YELLOW "[WARN]" COLOR_RESET " Unknown command: %s\n", cmd);
        }
    }

    fclose(fp);
    return 0;
}

//==============================================================================
// Interactive Shell
//==============================================================================

static void print_banner(void) {
    printf("\n");
    printf("============================================================\n");
    printf("  Activate Tester - Interactive Host PC Simulator\n");
    printf("============================================================\n");
    printf("  Version: %s\n", VERSION);
    printf("  Commands: help, connect, hello, start, stop, send, ack,\n");
    printf("            status, auto, batch, quit\n");
    printf("============================================================\n\n");
}

static void print_help(void) {
    printf("\n=== Commands ===\n");
    printf("  connect <port> [baud]  - Connect to ESP32 device (default: 115200)\n");
    printf("  disconnect              - Disconnect from device\n");
    printf("  hello                   - Send HELLO, wait for HELLO_ACK\n");
    printf("  start <n>               - Start session with quota n\n");
    printf("  stop                    - Stop session, show count\n");
    printf("  send <deviceId> [sn]    - Send ACTIVATION frame\n");
    printf("  recv [ms]               - Wait for ACTIVATION, auto-reply ACK (default: 5000ms)\n");
    printf("  autos                    - Auto-loop: ACTIVATION->ACK->SUCCESS, run forever (Ctrl+C to stop)\n");
    printf("  ack <mac> <status>     - Send ACTIVATION_ACK (uses MAC, not SEQ)\n");
    printf("       Example: ack AA-BB-CC-DD-EE-FF ACCEPTED\n");
    printf("       status: ACCEPTED, DUPLICATE, QUOTA, SERVER, INVALID\n");
    printf("  status                  - Show protocol state\n");
    printf("  auto <n>                - Auto-test: start + send n ACTIVATIONs\n");
    printf("  batch <file>            - Run commands from file\n");
    printf("  raw <hex>               - Send raw hex bytes (e.g., 'AA 55 02 00 81 05')\n");
    printf("  monitor                 - Monitor incoming frames\n");
    printf("  help                    - Show this help\n");
    printf("  quit                    - Exit\n");
    printf("===============\n\n");
}

static void print_prompt(void) {
    if (g_uart.connected) {
        printf(COLOR_GREEN "activate" COLOR_RESET "@%s> ", g_uart.port);
    } else {
        printf(COLOR_YELLOW "activate" COLOR_RESET "(disconnected)> ");
    }
}

static void sigint_handler(int sig) {
    (void)sig;
    printf("\n\nExiting...\n");
    uart_close();
    exit(0);
}

static void run_interactive(void) {
    char line[512];

    signal(SIGINT, sigint_handler);

    print_banner();

    while (1) {
        print_prompt();
        fflush(stdout);

        if (fgets(line, sizeof(line), stdin) == NULL) {
            break;
        }

        // Parse command
        char cmd[64], arg[512];
        int n = sscanf(line, "%63s %511[^\n]", cmd, arg);
        if (n < 1) continue;

        // Remove trailing whitespace from arg
        if (n >= 2) {
            size_t len = strlen(arg);
            while (len > 0 && (arg[len-1] == ' ' || arg[len-1] == '\n' || arg[len-1] == '\r')) {
                arg[--len] = '\0';
            }
        }

        if (strcmp(cmd, "quit") == 0 || strcmp(cmd, "exit") == 0) {
            break;

        } else if (strcmp(cmd, "help") == 0 || strcmp(cmd, "?") == 0) {
            print_help();

        } else if (strcmp(cmd, "connect") == 0) {
            if (n < 2) {
                printf("Usage: connect <port> [baud]\n");
                printf("Example: connect /dev/ttyUSB0 115200\n");
            } else {
                int baud = (n >= 3) ? atoi(arg) : 115200;
                char *port = strtok(arg, " \t");
                if (port) {
                    uart_close();
                    uart_open(port, baud);
                }
            }

        } else if (strcmp(cmd, "disconnect") == 0) {
            uart_close();
            printf("Disconnected.\n");

        } else if (strcmp(cmd, "hello") == 0) {
            if (!g_uart.connected) {
                printf(COLOR_RED "[ERROR]" COLOR_RESET " Not connected. Use 'connect' first.\n");
            } else {
                cmd_hello();
            }

        } else if (strcmp(cmd, "start") == 0) {
            if (!g_uart.connected) {
                printf(COLOR_RED "[ERROR]" COLOR_RESET " Not connected.\n");
            } else if (n < 2) {
                printf("Usage: start <quota>\n");
            } else {
                cmd_start(atoi(arg));
            }

        } else if (strcmp(cmd, "stop") == 0) {
            if (!g_uart.connected) {
                printf(COLOR_RED "[ERROR]" COLOR_RESET " Not connected.\n");
            } else {
                cmd_stop();
            }

        } else if (strcmp(cmd, "send") == 0) {
            if (!g_uart.connected) {
                printf(COLOR_RED "[ERROR]" COLOR_RESET " Not connected.\n");
            } else if (n < 2) {
                printf("Usage: send <deviceId> [sn]\n");
            } else {
                char sn[128] = "";
                if (n >= 3) {
                    char *space = strchr(arg, ' ');
                    if (space) {
                        *space = '\0';
                        strncpy(sn, space + 1, sizeof(sn) - 1);
                    }
                }
                cmd_activation(arg, sn);
            }

	        } else if (strcmp(cmd, "ack") == 0) {
	            if (!g_uart.connected) {
	                printf(COLOR_RED "[ERROR]" COLOR_RESET " Not connected.\n");
	            } else if (n < 2) {
	                printf("Usage: ack <mac> <status>\n");
	                printf("  Example: ack AA-BB-CC-DD-EE-FF ACCEPTED\n");
	            } else {
	                uint8_t mac[6];
	                if (parse_mac_str(arg, mac) != 0) {
	                    printf(COLOR_RED "[ERROR]" COLOR_RESET " Invalid MAC format.\n");
	                } else {
	                    char *status_str = strchr(arg, ' ');
	                    if (status_str) {
	                        status_str++;
	                        while (*status_str == ' ') status_str++;
	                        uint8_t status = ACK_ACCEPTED;
	                        if (strcmp(status_str, "DUPLICATE") == 0) status = ACK_DUPLICATE;
	                        else if (strcmp(status_str, "QUOTA") == 0) status = ACK_QUOTA_REACHED;
	                        else if (strcmp(status_str, "SERVER") == 0) status = ACK_SERVER_ERROR;
	                        else if (strcmp(status_str, "INVALID") == 0) status = ACK_INVALID;
	                        cmd_ack(mac, status);
	                    }
	                }
	            }

        } else if (strcmp(cmd, "status") == 0) {
            cmd_status();

        } else if (strcmp(cmd, "recv") == 0) {
            int timeout = (n >= 2) ? atoi(arg) : 5000;
            cmd_recv(timeout);

        } else if (strcmp(cmd, "autos") == 0) {
            cmd_auto_loop();

        } else if (strcmp(cmd, "batch") == 0) {
            if (n < 2) {
                printf("Usage: batch <file>\n");
            } else {
                cmd_batch(arg);
            }

        } else if (strcmp(cmd, "raw") == 0) {
            if (!g_uart.connected) {
                printf(COLOR_RED "[ERROR]" COLOR_RESET " Not connected.\n");
            } else if (n < 2) {
                printf("Usage: raw <hex> (e.g., 'AA 55 02 00 81 05')\n");
            } else {
                uint8_t frame[256];
                int len = 0;
                char hex[4];
                char *p = arg;
                while (sscanf(p, "%3s", hex) == 1 && len < (int)sizeof(frame)) {
                    frame[len++] = (uint8_t)strtol(hex, NULL, 16);
                    p = strchr(p, ' ');
                    if (!p) break;
                    while (*p == ' ') p++;
                }
                printf("Sending %d bytes: ", len);
                for (int i = 0; i < len; i++) printf("%02X ", frame[i]);
                printf("\n");
                uart_write(frame, len);
            }

        } else if (strcmp(cmd, "monitor") == 0) {
            if (!g_uart.connected) {
                printf(COLOR_RED "[ERROR]" COLOR_RESET " Not connected.\n");
            } else {
                printf("Monitoring... Press Ctrl+C to stop\n");
                while (1) {
                    uint8_t rx[1024];
                    int n = uart_read_timeout(rx, sizeof(rx), 1000);
                    if (n > 0) {
                        printf("\n[%ld] RX (%d bytes): ", (long)time(NULL), n);
                        for (int i = 0; i < n && i < 64; i++) printf("%02X ", rx[i]);
                        if (n > 64) printf("...");
                        printf("\n");

                        uint8_t opcode, seq;
                        uint8_t payload[256];
                        size_t p_len = 0;
                        if (parse_frame(rx, n, &opcode, &seq, payload, &p_len) > 0) {
                            printf("    OPCODE=0x%02X SEQ=%u payload_len=%zu\n", opcode, seq, p_len);
                            printf("    Raw payload: ");
                            for (size_t i = 0; i < p_len && i < 32; i++) {
                                if (payload[i] >= 0x20 && payload[i] < 0x7F) {
                                    putchar(payload[i]);
                                } else {
                                    printf("[%02X]", payload[i]);
                                }
                            }
                            printf("\n");
                        }
                    }
                }
            }

        } else {
            printf("Unknown command: %s. Type 'help' for available commands.\n", cmd);
        }
    }

    uart_close();
}

//==============================================================================
// Main
//==============================================================================

int main(int argc, char *argv[]) {
    printf("\n");
    printf("============================================================\n");
    printf("  Activate Tester - Interactive Host PC Simulator\n");
    printf("  Version: %s\n", VERSION);
    printf("============================================================\n");

    // Check for command-line arguments
    if (argc >= 2) {
        const char *port = NULL;
        int baud = 115200;

        // Parse arguments: supports both "port baud" and "--port=port --baud=baud"
        for (int i = 1; i < argc; i++) {
            if (strncmp(argv[i], "--port=", 7) == 0) {
                port = argv[i] + 7;
            } else if (strncmp(argv[i], "--baud=", 7) == 0) {
                baud = atoi(argv[i] + 7);
            } else if (argv[i][0] != '-') {
                // Plain positional argument
                if (port == NULL) port = argv[i];
                else if (baud == 115200) baud = atoi(argv[i]);
            }
        }

        if (port == NULL) {
            printf(COLOR_RED "[ERROR]" COLOR_RESET " No port specified.\n");
            printf("Usage: %s [port] [baud] or %s --port=/dev/ttyUSB0 --baud=115200\n", argv[0], argv[0]);
            return 1;
        }

        printf("  Connecting to %s @ %d baud...\n", port, baud);
        if (uart_open(port, baud) == 0) {
            printf("\n  Type 'help' for available commands.\n");
            printf("  Type 'quit' to exit.\n\n");
            run_interactive();
        } else {
            printf(COLOR_RED "[ERROR]" COLOR_RESET " Failed to connect.\n");
            return 1;
        }
    } else {
        printf("\n  Usage:\n");
        printf("    %s [port] [baud]     - Connect and enter interactive mode\n", argv[0]);
        printf("    make run PORT=/dev/ttyUSB0 BAUD=115200 - Build and run\n");
        printf("\n  Or run interactively without connection:\n");
        printf("    %s\n", argv[0]);
        printf("\n  Type 'help' for available commands.\n");
        printf("  Type 'connect <port> [baud]' to connect to device.\n\n");

        g_state = HOST_IDLE;  // Simulation mode
        run_interactive();
    }

    return 0;
}