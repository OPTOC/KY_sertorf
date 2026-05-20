/*
 * CRC Calculation Tests
 * Tests CRC-16/CCITT-FALSE used in UART QC protocol
 */

#include "test_utils.h"
#include <string.h>

// CRC-16/CCITT-FALSE implementation (copied from crc.c)
uint16_t crc16_ccitt_false(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= ((uint16_t)data[i]) << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static void test_crc_empty_string(test_suite_t *suite) {
    print_section("Empty String CRC");

    uint8_t data[] = {};
    uint16_t crc = crc16_ccitt_false(data, 0);
    printf("  CRC of empty string: 0x%04X\n", crc);

    // According to crc.h comment: "" -> 0xFFFF
    TEST_ASSERT_EQ(crc, 0xFFFF, suite, "CRC of empty string is 0xFFFF");
}

static void test_crc_known_pattern(test_suite_t *suite) {
    print_section("Known Pattern CRC");

    // According to crc.h comment: "123456789" -> 0x29B1
    uint8_t data[] = "123456789";
    uint16_t crc = crc16_ccitt_false(data, 9);
    printf("  CRC of '123456789': 0x%04X\n", crc);

    TEST_ASSERT_EQ(crc, 0x29B1, suite, "CRC-16/CCITT-FALSE test vector");
}

static void test_crc_frame_verification(test_suite_t *suite) {
    print_section("Frame CRC Verification");

    // Simulate a protocol frame:
    // AA 55 <LEN_LO> <LEN_HI> <OPCODE> <SEQ> <PAYLOAD...> <CRC_LO> <CRC_HI>
    // Build body for CRC: LEN + OPCODE + SEQ
    uint8_t body[] = {0x02, 0x00, 0x81, 0x05}; // LEN(2) + OPCODE + SEQ

    uint16_t crc = crc16_ccitt_false(body, sizeof(body));
    printf("  Frame body CRC: 0x%04X\n", crc);

    // Verify the CRC is non-zero for non-empty data
    TEST_ASSERT_NE(crc, 0, suite, "CRC of non-empty data is non-zero");
}

static void test_crc_activation_frame(test_suite_t *suite) {
    print_section("ACTIVATION Frame CRC Test");

    // ACTIVATION frame structure:
    // SOF(2) + LEN(2) + OPCODE(1) + SEQ(1) + PAYLOAD + CRC(2)
    // LEN = OPCODE(1) + SEQ(1) + PAYLOAD(n)
    // CRC covers LEN + OPCODE + SEQ + PAYLOAD

    uint8_t payload[] = "{\"deviceId\":\"AA-BB-CC-DD-EE-FF\",\"region\":\"SERTRF\"}";
    uint8_t opcode = 0x10;
    uint8_t seq = 0x01;

    // Build body for CRC: LEN + OPCODE + SEQ + PAYLOAD
    uint16_t body_len = 2 + (uint16_t)strlen((char*)payload);
    uint8_t body[256];
    body[0] = (uint8_t)(body_len & 0xFF);
    body[1] = (uint8_t)((body_len >> 8) & 0xFF);
    body[2] = opcode;
    body[3] = seq;
    memcpy(&body[4], payload, strlen((char*)payload));

    uint16_t crc = crc16_ccitt_false(body, body_len);
    printf("  ACTIVATION frame CRC: 0x%04X\n", crc);
    printf("  Payload length: %zu bytes\n", strlen((char*)payload));

    // Verify CRC changes with payload changes
    uint8_t body2[256];
    body2[0] = body[0]; body2[1] = body[1];
    body2[2] = body[2]; body2[3] = body[3];
    memcpy(&body2[4], "{\"deviceId\":\"11-22-33-44-55-66\"}", 33);

    uint16_t crc2 = crc16_ccitt_false(body2, body_len);
    printf("  Different payload CRC: 0x%04X\n", crc2);

    TEST_ASSERT_NE(crc, crc2, suite, "Different payloads produce different CRCs");
}

static void test_crc_single_byte(test_suite_t *suite) {
    print_section("Single Byte CRC");

    uint8_t data[] = {0xAA};
    uint16_t crc = crc16_ccitt_false(data, 1);
    printf("  CRC of 0xAA: 0x%04X\n", crc);

    // Should be deterministic
    uint16_t crc2 = crc16_ccitt_false(data, 1);
    TEST_ASSERT_EQ(crc, crc2, suite, "Single byte CRC is deterministic");
}

void run_crc_tests(void) {
    test_suite_t suite;
    test_init(&suite, "CRC Tests");

    print_header("CRC-16/CCITT-FALSE Tests");
    printf("Testing CRC implementation used in UART QC protocol\n");

    test_crc_empty_string(&suite);
    test_crc_known_pattern(&suite);
    test_crc_frame_verification(&suite);
    test_crc_activation_frame(&suite);
    test_crc_single_byte(&suite);

    test_print_results(&suite);

    free(suite.cases);
}