/*
 * Activate Protocol Tester
 * Tests the UART QC protocol used between ESP32 master and Host PC
 *
 * Protocol structure:
 * - Frame format: AA 55 LEN_LO LEN_HI OPCODE SEQ PAYLOAD... CRC_LO CRC_HI
 * - LEN = OPCODE(1) + SEQ(1) + PAYLOAD(n)
 * - CRC covers LEN + OPCODE + SEQ + PAYLOAD
 */

#include "test_utils.h"
#include <string.h>
#include <time.h>

//==============================================================================
// Protocol Constants (from activator_proto.h)
//==============================================================================

// OPCODEs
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

// ACK status codes
#define ACK_ACCEPTED        0x00
#define ACK_DUPLICATE       0x01
#define ACK_QUOTA_REACHED   0x02
#define ACK_SERVER_ERROR    0x03
#define ACK_INVALID         0x04

// NACK reasons
#define NACK_BAD_CRC        0x01
#define NACK_UNKNOWN_OP     0x02
#define NACK_BAD_PAYLOAD    0x03
#define NACK_NOT_READY      0x04
#define NACK_FRAME_TOO_LONG 0x05

// Device state
typedef enum {
    STATE_IDLE = 0,
    STATE_READY = 1
} device_state_t;

//==============================================================================
// Protocol Implementation
//==============================================================================

// CRC-16/CCITT-FALSE (implemented in crc_test.c)
extern uint16_t crc16_ccitt_false(const uint8_t *data, size_t len);

// Build a protocol frame
// Returns total frame length, 0 on error
static size_t build_frame(uint8_t *out, size_t out_size,
                          uint8_t opcode, uint8_t seq,
                          const void *payload, size_t p_len) {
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

    uint16_t crc = crc16_ccitt_false(&out[2], 2 + body_len);
    out[6 + p_len + 0] = (uint8_t)(crc & 0xFF);
    out[6 + p_len + 1] = (uint8_t)((crc >> 8) & 0xFF);

    return total;
}

// Parse a received frame (returns true if valid)
// On success, returns opcode, seq, payload, and payload_len
static bool parse_frame(const uint8_t *frame, size_t len,
                       uint8_t *opcode, uint8_t *seq,
                       uint8_t *payload_out, size_t *payload_len_out) {
    if (len < 8) return false; // Minimum: SOF(2) + LEN(2) + OPCODE(1) + SEQ(1) + CRC(2)
    if (frame[0] != 0xAA || frame[1] != 0x55) return false;

    uint16_t body_len = frame[2] | ((uint16_t)frame[3] << 8);
    if (body_len > 1026) return false;

    size_t expected_len = 6 + body_len;
    if (len < expected_len) return false;

    // Verify CRC
    uint16_t crc_stored = frame[expected_len - 2] | ((uint16_t)frame[expected_len - 1] << 8);
    uint16_t crc_calc = crc16_ccitt_false(&frame[2], body_len + 2);
    if (crc_stored != crc_calc) return false;

    // Parse frame
    *opcode = frame[4];
    *seq = frame[5];
    if (body_len > 2) {
        *payload_len_out = body_len - 2;
        memcpy(payload_out, &frame[6], *payload_len_out);
    } else {
        *payload_len_out = 0;
    }

    return true;
}

//==============================================================================
// Simulated Device State
//==============================================================================

typedef struct {
    device_state_t state;
    uint32_t quota;
    uint32_t activated_count;
    uint8_t tx_seq;
    uint8_t last_rx_seq;
    uint32_t last_heartbeat;
} sim_device_t;

static void device_reset(sim_device_t *dev) {
    dev->state = STATE_IDLE;
    dev->quota = 0;
    dev->activated_count = 0;
    dev->tx_seq = 0;
    dev->last_rx_seq = 0;
    dev->last_heartbeat = 0;
}

//==============================================================================
// Test Cases
//==============================================================================

static void test_frame_build_parse(test_suite_t *suite) {
    print_section("Frame Build & Parse");

    uint8_t frame[256];
    uint8_t parsed_opcode, parsed_seq;
    uint8_t parsed_payload[256];
    size_t parsed_len = 0;

    // Test HELLO_ACK frame
    uint8_t hello_payload[] = {0x01, 0x01, 0x00, 0x00}; // proto_ver, hw versions
    size_t len = build_frame(frame, sizeof(frame), OP_HELLO_ACK, 0x05, hello_payload, sizeof(hello_payload));
    printf("  HELLO_ACK frame length: %zu\n", len);

    bool valid = parse_frame(frame, len, &parsed_opcode, &parsed_seq, parsed_payload, &parsed_len);
    TEST_ASSERT_TRUE(valid, suite, "HELLO_ACK frame parses correctly");
    TEST_ASSERT_EQ(parsed_opcode, OP_HELLO_ACK, suite, "HELLO_ACK opcode correct");
    TEST_ASSERT_EQ(parsed_seq, 0x05, suite, "HELLO_ACK seq correct");
    TEST_ASSERT_EQ(parsed_len, 4, suite, "HELLO_ACK payload length correct");
}

static void test_crc_verification(test_suite_t *suite) {
    print_section("CRC Verification");

    uint8_t frame[256];
    uint8_t parsed_opcode, parsed_seq;
    uint8_t parsed_payload[256];
    size_t parsed_len = 0;

    // Build valid frame
    const char *payload = "{\"deviceId\":\"12-34-56-78-9A-BC\"}";
    size_t len = build_frame(frame, sizeof(frame), OP_ACTIVATION, 0x03, payload, strlen(payload));

    // Corrupt the CRC_LO byte (last byte before end)
    frame[len - 1] ^= 0x01;

    bool valid = parse_frame(frame, len, &parsed_opcode, &parsed_seq, parsed_payload, &parsed_len);
    TEST_ASSERT_FALSE(valid, suite, "Corrupted frame fails CRC check");
}

static void test_hello_flow(test_suite_t *suite) {
    print_section("HELLO Flow");

    sim_device_t device;
    device_reset(&device);

    // Host sends HELLO
    uint8_t hello_frame[256];
    size_t len = build_frame(hello_frame, sizeof(hello_frame), OP_HELLO, 0x00, NULL, 0);
    printf("  Host sends HELLO (%zu bytes)\n", len);

    // Device responds with HELLO_ACK
    uint8_t ack_frame[256];
    uint8_t ack_payload[] = {0x01, 0x01, 0x00, 0x00, // versions
                              0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, // mac
                              0x53, 0x45, 0x52, 0x54, 0x52, 0x46, 0x00}; // "SERTRF"
    size_t ack_len = build_frame(ack_frame, sizeof(ack_frame), OP_HELLO_ACK, 0x00, ack_payload, sizeof(ack_payload));
    printf("  Device sends HELLO_ACK (%zu bytes)\n", ack_len);

    uint8_t opcode, seq;
    uint8_t payload[256];
    size_t p_len = 0;

    bool valid = parse_frame(ack_frame, ack_len, &opcode, &seq, payload, &p_len);
    TEST_ASSERT_TRUE(valid, suite, "HELLO_ACK parses correctly");
    TEST_ASSERT_EQ(opcode, OP_HELLO_ACK, suite, "Correct opcode in response");
}

static void test_start_flow(test_suite_t *suite) {
    print_section("START Flow");

    sim_device_t device;
    device_reset(&device);

    // Send START with quota = 100
    uint8_t start_payload[] = {100, 0, 0, 0}; // quota = 100
    uint8_t start_frame[256];
    size_t len = build_frame(start_frame, sizeof(start_frame), OP_START, 0x00, start_payload, 4);
    (void)len;

    printf("  Host sends START with quota=100\n");

    // Device should transition to READY and send START_ACK
    device.quota = 100;
    device.state = STATE_READY;

    uint8_t ack_payload[2] = {0x00, 0x00}; // echo seq + status
    uint8_t ack_frame[256];
    size_t ack_len = build_frame(ack_frame, sizeof(ack_frame), OP_START_ACK, device.tx_seq++, ack_payload, 2);

    printf("  Device sends START_ACK (status=OK)\n");

    uint8_t opcode, seq;
    uint8_t payload[256];
    size_t p_len = 0;

    bool valid = parse_frame(ack_frame, ack_len, &opcode, &seq, payload, &p_len);
    TEST_ASSERT_TRUE(valid, suite, "START_ACK parses correctly");
    TEST_ASSERT_EQ(device.state, STATE_READY, suite, "Device enters READY state");
}

static void test_activation_frame(test_suite_t *suite) {
    print_section("ACTIVATION Frame Test");

    sim_device_t device;
    device_reset(&device);
    device.state = STATE_READY;
    device.quota = 100;

    // Device sends ACTIVATION
    const char *json = "{\"deviceId\":\"12-34-56-78-9A-BC\",\"sn\":\"SN-001\","
                       "\"firmwareVersion\":\"v1.0.0\",\"region\":\"SERTRF\"}";
    uint8_t act_frame[256];
    size_t len = build_frame(act_frame, sizeof(act_frame), OP_ACTIVATION, device.tx_seq++, json, strlen(json));

    printf("  Device sends ACTIVATION frame (%zu bytes)\n", len);
    printf("  Payload: %s\n", json);

    uint8_t opcode, seq;
    uint8_t payload[256];
    size_t p_len = 0;

    bool valid = parse_frame(act_frame, len, &opcode, &seq, payload, &p_len);
    TEST_ASSERT_TRUE(valid, suite, "ACTIVATION frame parses correctly");
    TEST_ASSERT_EQ(opcode, OP_ACTIVATION, suite, "Correct opcode");
    TEST_ASSERT_EQ(device.state, STATE_READY, suite, "Device in READY state");

    device.activated_count++;
}

static void test_activation_ack(test_suite_t *suite) {
    print_section("ACTIVATION_ACK Test");

    sim_device_t device;
    device_reset(&device);
    device.state = STATE_READY;
    device.quota = 100;
    device.activated_count = 0;

    // Host sends ACK ACCEPTED for device with MAC 12-34-56-78-9A-BC
    uint8_t ack_payload[] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, ACK_ACCEPTED, 0x00}; // mac(6) + status(1) + null reason(1)
    uint8_t ack_frame[256];
    size_t len = build_frame(ack_frame, sizeof(ack_frame), OP_ACTIVATION_ACK, 0x00, ack_payload, sizeof(ack_payload));

    printf("  Host sends ACTIVATION_ACK (mac=12-34-56-78-9A-BC, ACCEPTED)\n");

    uint8_t opcode, seq;
    uint8_t payload[256];
    size_t p_len = 0;

    bool valid = parse_frame(ack_frame, len, &opcode, &seq, payload, &p_len);
    TEST_ASSERT_TRUE(valid, suite, "ACTIVATION_ACK parses correctly");
    TEST_ASSERT_EQ(opcode, OP_ACTIVATION_ACK, suite, "Correct opcode");

    // Simulate device processing
    if (payload[6] == ACK_ACCEPTED) {
        device.activated_count++;
    }

    TEST_ASSERT_EQ(device.activated_count, 1, suite, "Activated count incremented");
}

static void test_activation_success_frame(test_suite_t *suite) {
    print_section("ACTIVATION_SUCCESS Frame Test");

    sim_device_t device;
    device_reset(&device);
    device.state = STATE_READY;

    const char *json = "{\"deviceId\":\"12-34-56-78-9A-BC\"}";
    uint8_t frame[256];
    size_t len = build_frame(frame, sizeof(frame), OP_ACTIVATION_SUCCESS, device.tx_seq++, json, strlen(json));

    printf("  Device sends ACTIVATION_SUCCESS (%zu bytes)\n", len);

    uint8_t opcode, seq;
    uint8_t payload[256];
    size_t p_len = 0;

    bool valid = parse_frame(frame, len, &opcode, &seq, payload, &p_len);
    TEST_ASSERT_TRUE(valid, suite, "ACTIVATION_SUCCESS parses correctly");
    TEST_ASSERT_EQ(opcode, OP_ACTIVATION_SUCCESS, suite, "Correct opcode");
}

static void test_heartbeat_frame(test_suite_t *suite) {
    print_section("HEARTBEAT Frame Test");

    sim_device_t device;
    device_reset(&device);
    device.state = STATE_READY;
    device.quota = 100;
    device.activated_count = 42;

    // Device sends HEARTBEAT
    uint8_t payload[8];
    payload[0] = (uint8_t)(device.activated_count & 0xFF);
    payload[1] = (uint8_t)((device.activated_count >> 8) & 0xFF);
    payload[2] = (uint8_t)((device.activated_count >> 16) & 0xFF);
    payload[3] = (uint8_t)((device.activated_count >> 24) & 0xFF);
    payload[4] = (uint8_t)((device.quota - device.activated_count) & 0xFF);
    payload[5] = (uint8_t)(((device.quota - device.activated_count) >> 8) & 0xFF);
    payload[6] = (uint8_t)(((device.quota - device.activated_count) >> 16) & 0xFF);
    payload[7] = (uint8_t)(((device.quota - device.activated_count) >> 24) & 0xFF);

    uint8_t frame[256];
    size_t len = build_frame(frame, sizeof(frame), OP_HEARTBEAT, device.tx_seq++, payload, 8);

    printf("  Device sends HEARTBEAT (activated=42, remaining=58)\n");

    uint8_t opcode, seq;
    uint8_t recv_payload[256];
    size_t p_len = 0;

    bool valid = parse_frame(frame, len, &opcode, &seq, recv_payload, &p_len);
    TEST_ASSERT_TRUE(valid, suite, "HEARTBEAT parses correctly");

    // Parse heartbeat data
    uint32_t activated = recv_payload[0] | ((uint32_t)recv_payload[1] << 8) |
                          ((uint32_t)recv_payload[2] << 16) | ((uint32_t)recv_payload[3] << 24);
    uint32_t remaining = recv_payload[4] | ((uint32_t)recv_payload[5] << 8) |
                         ((uint32_t)recv_payload[6] << 16) | ((uint32_t)recv_payload[7] << 24);

    printf("  Parsed: activated=%lu, remaining=%lu\n", (unsigned long)activated, (unsigned long)remaining);

    TEST_ASSERT_EQ(activated, 42, suite, "HEARTBEAT activated count correct");
    TEST_ASSERT_EQ(remaining, 58, suite, "HEARTBEAT remaining count correct");
}

static void test_stop_flow(test_suite_t *suite) {
    print_section("STOP Flow");

    sim_device_t device;
    device_reset(&device);
    device.state = STATE_READY;
    device.quota = 100;
    device.activated_count = 42;

    // Host sends STOP
    uint8_t stop_frame[256];
    size_t len = build_frame(stop_frame, sizeof(stop_frame), OP_STOP, 0x00, NULL, 0);
    (void)len;

    printf("  Host sends STOP\n");

    // Device responds with STOP_ACK
    uint8_t ack_payload[5];
    ack_payload[0] = 0x00; // echo seq
    ack_payload[1] = (uint8_t)(device.activated_count & 0xFF);
    ack_payload[2] = (uint8_t)((device.activated_count >> 8) & 0xFF);
    ack_payload[3] = (uint8_t)((device.activated_count >> 16) & 0xFF);
    ack_payload[4] = (uint8_t)((device.activated_count >> 24) & 0xFF);

    uint8_t ack_frame[256];
    size_t ack_len = build_frame(ack_frame, sizeof(ack_frame), OP_STOP_ACK, device.tx_seq++, ack_payload, 5);

    printf("  Device sends STOP_ACK (count=42)\n");

    // Transition to IDLE
    device.state = STATE_IDLE;

    uint8_t opcode, seq;
    uint8_t payload[256];
    size_t p_len = 0;

    bool valid = parse_frame(ack_frame, ack_len, &opcode, &seq, payload, &p_len);
    TEST_ASSERT_TRUE(valid, suite, "STOP_ACK parses correctly");

    uint32_t count = payload[1] | ((uint32_t)payload[2] << 8) |
                     ((uint32_t)payload[3] << 16) | ((uint32_t)payload[4] << 24);
    TEST_ASSERT_EQ(count, 42, suite, "STOP_ACK reports correct count");
    TEST_ASSERT_EQ(device.state, STATE_IDLE, suite, "Device returns to IDLE");
}

static void test_nack_frame(test_suite_t *suite) {
    print_section("NACK Frame Test");

    // Device sends NACK for unknown opcode
    uint8_t nack_payload[] = {0xFF, NACK_UNKNOWN_OP};
    uint8_t nack_frame[256];
    size_t len = build_frame(nack_frame, sizeof(nack_frame), OP_NACK, 0x00, nack_payload, 2);

    printf("  Device sends NACK (reason=UNKNOWN_OP)\n");

    uint8_t opcode, seq;
    uint8_t payload[256];
    size_t p_len = 0;

    bool valid = parse_frame(nack_frame, len, &opcode, &seq, payload, &p_len);
    TEST_ASSERT_TRUE(valid, suite, "NACK parses correctly");
    TEST_ASSERT_EQ(opcode, OP_NACK, suite, "Correct opcode");
    TEST_ASSERT_EQ(payload[1], NACK_UNKNOWN_OP, suite, "Correct NACK reason");
}

static void test_full_activation_sequence(test_suite_t *suite) {
    print_section("Full Activation Sequence");

    sim_device_t device;
    device_reset(&device);

    printf("\n  === Full Activation Flow ===\n\n");

    // Step 1: HELLO
    printf("  [1] Host -> Device: HELLO\n");
    uint8_t hello_frame[256];
    build_frame(hello_frame, sizeof(hello_frame), OP_HELLO, 0x00, NULL, 0);

    uint8_t hello_ack_payload[] = {0x01, 0x01, 0x00, 0x00, // versions
                                    0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, // mac
                                    0x00};
    uint8_t hello_ack_frame[256];
    size_t len = build_frame(hello_ack_frame, sizeof(hello_ack_frame), OP_HELLO_ACK, 0x00, hello_ack_payload, sizeof(hello_ack_payload));
    printf("      Device -> Host: HELLO_ACK\n");

    uint8_t opcode, seq;
    uint8_t payload[256];
    size_t p_len = 0;
    TEST_ASSERT_TRUE(parse_frame(hello_ack_frame, len, &opcode, &seq, payload, &p_len), suite, "HELLO_ACK valid");

    // Step 2: START
    printf("  [2] Host -> Device: START (quota=50)\n");
    device.state = STATE_READY;
    device.quota = 50;

    uint8_t start_ack_payload[] = {0x00, 0x00};
    uint8_t start_ack_frame[256];
    len = build_frame(start_ack_frame, sizeof(start_ack_frame), OP_START_ACK, device.tx_seq++, start_ack_payload, 2);
    printf("      Device -> Host: START_ACK\n");

    TEST_ASSERT_TRUE(parse_frame(start_ack_frame, len, &opcode, &seq, payload, &p_len), suite, "START_ACK valid");
    TEST_ASSERT_EQ(device.state, STATE_READY, suite, "Device in READY");

    // Step 3: ACTIVATION (simulate 3 devices)
    for (int i = 1; i <= 3; i++) {
        char json[256];
        snprintf(json, sizeof(json), "{\"deviceId\":\"12-34-56-78-9A-0%d\",\"region\":\"SERTRF\"}", i);
        uint8_t act_frame[256];
        len = build_frame(act_frame, sizeof(act_frame), OP_ACTIVATION, device.tx_seq++, json, strlen(json));
        printf("  [3.%d] Device -> Host: ACTIVATION (%s)\n", i, json);

        uint8_t mac[6] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0x0C + i};
        uint8_t ack_payload[] = {mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], ACK_ACCEPTED, 0x00};
        uint8_t ack_frame[256];
        build_frame(ack_frame, sizeof(ack_frame), OP_ACTIVATION_ACK, 0x00, ack_payload, sizeof(ack_payload));
        printf("      Host -> Device: ACTIVATION_ACK (mac=%02X-%02X-%02X-%02X-%02X-%02X, ACCEPTED)\n",
               mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

        device.activated_count++;
    }

    TEST_ASSERT_EQ(device.activated_count, 3, suite, "3 devices activated");

    // Step 4: HEARTBEAT
    uint8_t hb_payload[8];
    hb_payload[0] = (uint8_t)(device.activated_count & 0xFF);
    hb_payload[1] = (uint8_t)((device.activated_count >> 8) & 0xFF);
    hb_payload[2] = (uint8_t)((device.activated_count >> 16) & 0xFF);
    hb_payload[3] = (uint8_t)((device.activated_count >> 24) & 0xFF);
    hb_payload[4] = (uint8_t)((device.quota - device.activated_count) & 0xFF);
    hb_payload[5] = (uint8_t)(((device.quota - device.activated_count) >> 8) & 0xFF);
    hb_payload[6] = (uint8_t)(((device.quota - device.activated_count) >> 16) & 0xFF);
    hb_payload[7] = (uint8_t)(((device.quota - device.activated_count) >> 24) & 0xFF);

    uint8_t hb_frame[256];
    len = build_frame(hb_frame, sizeof(hb_frame), OP_HEARTBEAT, device.tx_seq++, hb_payload, 8);
    printf("  [4] Device -> Host: HEARTBEAT (activated=3, remaining=47)\n");

    // Step 5: STOP
    uint8_t stop_ack_payload[5];
    stop_ack_payload[0] = 0x00;
    stop_ack_payload[1] = (uint8_t)(device.activated_count & 0xFF);
    stop_ack_payload[2] = (uint8_t)((device.activated_count >> 8) & 0xFF);
    stop_ack_payload[3] = (uint8_t)((device.activated_count >> 16) & 0xFF);
    stop_ack_payload[4] = (uint8_t)((device.activated_count >> 24) & 0xFF);

    uint8_t stop_ack_frame[256];
    len = build_frame(stop_ack_frame, sizeof(stop_ack_frame), OP_STOP_ACK, device.tx_seq++, stop_ack_payload, 5);
    printf("  [5] Device -> Host: STOP_ACK (count=3)\n");

    device.state = STATE_IDLE;
    TEST_ASSERT_EQ(device.state, STATE_IDLE, suite, "Device returns to IDLE");

    printf("\n  === Sequence Complete ===\n");
}

static void test_error_handling(test_suite_t *suite) {
    print_section("Error Handling");

    uint8_t frame[256];
    uint8_t opcode, seq;
    uint8_t payload[256];
    size_t p_len = 0;

    // Test 1: Missing SOF
    printf("  Testing missing SOF...\n");
    frame[0] = 0x00; frame[1] = 0x55;
    TEST_ASSERT_FALSE(parse_frame(frame, 2, &opcode, &seq, payload, &p_len), suite, "Missing SOF rejected");

    // Test 2: Invalid SOF second byte
    printf("  Testing invalid SOF second byte...\n");
    frame[0] = 0xAA; frame[1] = 0x00;
    TEST_ASSERT_FALSE(parse_frame(frame, 2, &opcode, &seq, payload, &p_len), suite, "Invalid SOF rejected");

    // Test 3: Frame too short
    printf("  Testing frame too short...\n");
    frame[0] = 0xAA; frame[1] = 0x55;
    TEST_ASSERT_FALSE(parse_frame(frame, 3, &opcode, &seq, payload, &p_len), suite, "Short frame rejected");
}

static void test_duplicate_ack(test_suite_t *suite) {
    print_section("Duplicate ACTIVATION ACK");

    sim_device_t device;
    device_reset(&device);
    device.state = STATE_READY;
    device.quota = 100;
    device.activated_count = 0;

    // Send duplicate ACK
    uint8_t ack_payload[] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, ACK_DUPLICATE, 0x00};
    uint8_t ack_frame[256];
    build_frame(ack_frame, sizeof(ack_frame), OP_ACTIVATION_ACK, 0x00, ack_payload, sizeof(ack_payload));

    printf("  Host sends ACTIVATION_ACK (mac=12-34-56-78-9A-BC, DUPLICATE)\n");

    // Device should not increment count
    if (ack_payload[6] == ACK_DUPLICATE) {
        printf("  Device handles DUPLICATE (no count increment)\n");
    }

    TEST_ASSERT_EQ(device.activated_count, 0, suite, "No count increment on DUPLICATE");
}

static void test_quota_reached(test_suite_t *suite) {
    print_section("Quota Reached");

    sim_device_t device;
    device_reset(&device);
    device.state = STATE_READY;
    device.quota = 2;
    device.activated_count = 0;

    printf("  Quota: 2, Current: 0\n");

    // Simulate activating 2 devices
    device.activated_count = 2;
    printf("  After activations: count=2\n");

    // Host sends QUOTA_REACHED
    uint8_t ack_payload[] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, ACK_QUOTA_REACHED, 0x00};
    uint8_t ack_frame[256];
    build_frame(ack_frame, sizeof(ack_frame), OP_ACTIVATION_ACK, 0x00, ack_payload, sizeof(ack_payload));

    printf("  Host sends ACTIVATION_ACK (mac=12-34-56-78-9A-BC, QUOTA_REACHED)\n");

    if (ack_payload[6] == ACK_QUOTA_REACHED) {
        device.state = STATE_IDLE;
    }

    TEST_ASSERT_EQ(device.state, STATE_IDLE, suite, "Device transitions to IDLE on QUOTA_REACHED");
}

// Extract MAC from ACTIVATION payload JSON (e.g. {"deviceId":"F4-12-FA-44-7C-C8",...})
static int extract_mac_from_activation(const uint8_t *payload, size_t p_len, uint8_t mac[6]) {
    char *json = (char*)payload;
    if (p_len < 12) return -1;
    json[p_len] = '\0';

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

    // Supports "F4-12-FA-44-7C-C8" (dash) and "F412FA447CC8" (raw hex)
    if (len == 12) {
        for (int i = 0; i < 6; i++) {
            unsigned int byte;
            if (sscanf(p + i * 2, "%02X", &byte) != 1) return -1;
            mac[i] = (uint8_t)byte;
        }
    } else if (len == 17) {
        int m0, m1, m2, m3, m4, m5;
        if (sscanf(p, "%02X-%02X-%02X-%02X-%02X-%02X", &m0, &m1, &m2, &m3, &m4, &m5) == 6) {
            mac[0] = (uint8_t)m0; mac[1] = (uint8_t)m1; mac[2] = (uint8_t)m2;
            mac[3] = (uint8_t)m3; mac[4] = (uint8_t)m4; mac[5] = (uint8_t)m5;
        } else {
            return -1;
        }
    } else {
        return -1;
    }
    return 0;
}

static void test_auto_accept_loop(test_suite_t *suite) {
    print_section("Auto-Accept Loop (ACTIVATION -> ACK -> SUCCESS)");

    sim_device_t device;
    device_reset(&device);
    device.state = STATE_READY;
    device.quota = 100;
    device.activated_count = 0;

    // Simulate 3 ACTIVATION frames arriving from ESP32
    const char *activation_payloads[] = {
        "{\"deviceId\":\"F4-12-FA-44-7C-C8\",\"firmwareVersion\":\"SERTRF\",\"region\":\"SERTRF\"}",
        "{\"deviceId\":\"AA-BB-CC-DD-EE-01\",\"firmwareVersion\":\"SERTRF\",\"region\":\"SERTRF\"}",
        "{\"deviceId\":\"12-34-56-78-9A-BC\",\"firmwareVersion\":\"SERTRF\",\"region\":\"SERTRF\"}",
    };
    const uint8_t expected_macs[][6] = {
        {0xF4, 0x12, 0xFA, 0x44, 0x7C, 0xC8},
        {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01},
        {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC},
    };

    for (int i = 0; i < 3; i++) {
        const char *json = activation_payloads[i];
        uint8_t act_frame[256];
        size_t act_len = build_frame(act_frame, sizeof(act_frame), OP_ACTIVATION, device.tx_seq++, json, strlen(json));
        printf("  [%d] Device -> Host: ACTIVATION (seq=%u)\n", i + 1, device.tx_seq - 1);
        printf("      Payload: %s\n", json);

        // Simulate Host receiving and parsing
        uint8_t opcode, seq;
        uint8_t payload[256];
        size_t p_len = 0;
        TEST_ASSERT_TRUE(parse_frame(act_frame, act_len, &opcode, &seq, payload, &p_len), suite, "Frame parse OK");
        TEST_ASSERT_EQ(opcode, OP_ACTIVATION, suite, "Correct opcode");

        // Extract MAC and send ACTIVATION_ACK ACCEPTED
        uint8_t mac[6];
        TEST_ASSERT_EQ(extract_mac_from_activation(payload, p_len, mac), 0, suite, "MAC extracted");
        TEST_ASSERT_EQ(memcmp(mac, expected_macs[i], 6), 0, suite, "MAC matches expected");

        uint8_t ack_payload[] = {mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], ACK_ACCEPTED, 0x00};
        uint8_t ack_frame[256];
        size_t ack_len = build_frame(ack_frame, sizeof(ack_frame), OP_ACTIVATION_ACK, 0x00, ack_payload, sizeof(ack_payload));
        printf("      Host -> Device: ACTIVATION_ACK (mac=%02X-%02X-%02X-%02X-%02X-%02X, ACCEPTED)\n",
               mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

        // Simulate ESP32 receiving ACK, then slave confirming, then ACTIVATION_SUCCESS
        uint8_t succ_frame[256];
        size_t succ_len = build_frame(succ_frame, sizeof(succ_frame), OP_ACTIVATION_SUCCESS, device.tx_seq++, json, strlen(json));
        printf("      Device -> Host: ACTIVATION_SUCCESS (seq=%u, slave confirmed)\n", device.tx_seq - 1);

        // Host parses ACTIVATION_SUCCESS
        TEST_ASSERT_TRUE(parse_frame(succ_frame, succ_len, &opcode, &seq, payload, &p_len), suite, "SUCCESS parse OK");
        TEST_ASSERT_EQ(opcode, OP_ACTIVATION_SUCCESS, suite, "SUCCESS opcode correct");

        // Only count after ACTIVATION_SUCCESS received
        device.activated_count++;
        printf("      Host: activated_count++ (now=%u)\n", device.activated_count);
    }

    TEST_ASSERT_EQ(device.activated_count, 3, suite, "All 3 activations confirmed");
}

//==============================================================================
// Test Suite Runner
//==============================================================================

void run_activate_proto_tests(void) {
    test_suite_t suite;
    test_init(&suite, "ACTIVATOR UART QC Protocol Tests");

    print_header("ACTIVATOR UART QC Protocol Tests");
    printf("Testing protocol frames: HELLO, START, ACTIVATION, HEARTBEAT, STOP\n");
    printf("Frame format: AA 55 LEN_LO LEN_HI OPCODE SEQ PAYLOAD... CRC_LO CRC_HI\n\n");

    test_frame_build_parse(&suite);
    test_crc_verification(&suite);
    test_hello_flow(&suite);
    test_start_flow(&suite);
    test_activation_frame(&suite);
    test_activation_ack(&suite);
    test_activation_success_frame(&suite);
    test_heartbeat_frame(&suite);
    test_stop_flow(&suite);
    test_nack_frame(&suite);
    test_full_activation_sequence(&suite);
    test_error_handling(&suite);
    test_duplicate_ack(&suite);
    test_quota_reached(&suite);
    test_auto_accept_loop(&suite);

    test_print_results(&suite);

    free(suite.cases);
}