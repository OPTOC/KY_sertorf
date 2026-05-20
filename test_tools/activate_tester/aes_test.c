/*
 * AES Encryption/Decryption Tests
 * Tests the AES-CTR implementation used in activation system
 *
 * The activate system uses AES-CTR to encrypt/decrypt MAC addresses:
 * - Slave broadcasts: mac encrypted with internal_key
 * - Master sends back: mac double-encrypted (internal + external)
 * - Slave decrypts: mac double-decrypted (external + internal) and compares
 *
 * Uses OpenSSL's AES ECB with counter mode for CTR implementation.
 */

#include "test_utils.h"
#include <string.h>
#include <openssl/aes.h>

#define AES_BLOCK_SIZE 16

// Simulated keys (matching activate.c definitions)
static const uint8_t ACTIVATE_internal_KEY_def[16] = {
    0xF4, 0x24, 0x2A, 0xBD, 0x58, 0xB7, 0x17, 0x84,
    0x18, 0x74, 0x89, 0x43, 0x51, 0x34, 0x56, 0x98
};

static const uint8_t ACTIVATE_external_KEY_def[16] = {
    0x3B, 0x0B, 0x2A, 0xFE, 0x7A, 0xF5, 0xA1, 0x3C,
    0x21, 0x64, 0x89, 0x20, 0x04, 0x56, 0x49, 0x81
};

static const uint8_t ACTIVATE_internal_KEY_sertrf[16] = {
    0x7C, 0x9E, 0x34, 0xF2, 0x8A, 0x5D, 0xC1, 0xB6,
    0x4F, 0xE7, 0x92, 0x38, 0x5A, 0x1C, 0x9F, 0x6D
};

static const uint8_t ACTIVATE_external_KEY_sertrf[16] = {
    0x2B, 0x8F, 0x7D, 0x4E, 0xC9, 0xA3, 0x56, 0x1F,
    0x8E, 0x42, 0x7A, 0xC5, 0x9D, 0x3E, 0xF1, 0x6B
};

static const uint8_t ACTIVATE_internal_KEY_swc3v0[16] = {
    0x4A, 0x6F, 0x9D, 0x2E, 0x7B, 0xC1, 0x58, 0xF3,
    0x9E, 0x24, 0x6D, 0x7A, 0x1F, 0x8C, 0x5E, 0x3B
};

static const uint8_t ACTIVATE_external_KEY_swc3v0[16] = {
    0x9D, 0xE3, 0x1F, 0x7A, 0x5C, 0x82, 0x4B, 0x9F,
    0x3E, 0x16, 0x7C, 0xA5, 0x2D, 0x94, 0x8F, 0x6C
};

// AES-CTR encryption/decryption
// Uses counter mode: counter blocks are encrypted with AES ECB, then XORed with plaintext
// nonce_counter is a 16-byte counter block (initialized to 0, increments per block)
static void aes_ctr_crypt(const uint8_t *data, size_t len, uint8_t *output,
                          const uint8_t *key) {
    AES_KEY aes_key;
    unsigned char nonce_counter[16] = {0}; // 16-byte counter block
    unsigned char counter_block[16];
    unsigned char encrypted_block[16];

    AES_set_encrypt_key(key, 128, &aes_key);

    size_t i = 0;
    while (i < len) {
        // Copy nonce counter to counter block
        memcpy(counter_block, nonce_counter, 16);

        // Encrypt counter block
        AES_encrypt(counter_block, encrypted_block, &aes_key);

        // XOR with plaintext (handle remaining bytes)
        size_t block_len = (len - i >= 16) ? 16 : (len - i);
        for (size_t j = 0; j < block_len; j++) {
            output[i + j] = data[i + j] ^ encrypted_block[j];
        }

        i += 16;

        // Increment counter (big-endian, for each byte from right to left)
        for (int c = 15; c >= 0; c--) {
            if (++nonce_counter[c] != 0) break;
        }
    }
}

static void aes_ctr_encrypt(const uint8_t *data, size_t len, uint8_t *output,
                            const uint8_t *key) {
    aes_ctr_crypt(data, len, output, key);
}

static void aes_ctr_decrypt(const uint8_t *data, size_t len, uint8_t *output,
                             const uint8_t *key) {
    // CTR mode decryption is identical to encryption
    aes_ctr_crypt(data, len, output, key);
}

//==============================================================================
// Test Cases
//==============================================================================

static void test_aes_ctr_basic(test_suite_t *suite) {
    print_section("Basic AES-CTR Test");

    uint8_t plaintext[] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    uint8_t encrypted[6];
    uint8_t decrypted[6];

    aes_ctr_encrypt(plaintext, sizeof(plaintext), encrypted, ACTIVATE_internal_KEY_def);
    aes_ctr_decrypt(encrypted, sizeof(encrypted), decrypted, ACTIVATE_internal_KEY_def);

    TEST_ASSERT_MEMEQ(plaintext, decrypted, sizeof(plaintext), suite,
                      "Basic AES-CTR encrypt/decrypt round-trip");
}

static void test_aes_mac_encryption(test_suite_t *suite) {
    print_section("MAC Address Encryption Tests");

    // Simulated MAC address (like from ESP32 efuse)
    uint8_t mac[6] = {0xA4, 0xCF, 0x12, 0x3B, 0x8E, 0x01};

    printf("  Original MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    uint8_t enc_mac[6];
    aes_ctr_encrypt(mac, 6, enc_mac, ACTIVATE_internal_KEY_def);

    printf("  Encrypted MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
           enc_mac[0], enc_mac[1], enc_mac[2], enc_mac[3], enc_mac[4], enc_mac[5]);

    uint8_t dec_mac[6];
    aes_ctr_decrypt(enc_mac, 6, dec_mac, ACTIVATE_internal_KEY_def);

    printf("  Decrypted MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
           dec_mac[0], dec_mac[1], dec_mac[2], dec_mac[3], dec_mac[4], dec_mac[5]);

    TEST_ASSERT_MEMEQ(mac, dec_mac, 6, suite, "MAC address encrypt/decrypt round-trip");
    TEST_ASSERT_FALSE(memcmp(mac, enc_mac, 6) == 0, suite, "Encrypted MAC differs from original");
}

static void test_aes_double_encryption(test_suite_t *suite) {
    print_section("Double Encryption Tests (Master -> Slave path)");

    uint8_t mac[6] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC};
    printf("  Original MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    // Step 1: Encrypt with internal key (slave's original broadcast)
    uint8_t enc_int_mac[6];
    aes_ctr_encrypt(mac, 6, enc_int_mac, ACTIVATE_internal_KEY_sertrf);
    printf("  After internal_key: %02X:%02X:%02X:%02X:%02X:%02X\n",
           enc_int_mac[0], enc_int_mac[1], enc_int_mac[2],
           enc_int_mac[3], enc_int_mac[4], enc_int_mac[5]);

    // Step 2: Encrypt with external key (master adds second layer)
    uint8_t enc_ext_mac[6];
    aes_ctr_encrypt(enc_int_mac, 6, enc_ext_mac, ACTIVATE_external_KEY_sertrf);
    printf("  After external_key: %02X:%02X:%02X:%02X:%02X:%02X\n",
           enc_ext_mac[0], enc_ext_mac[1], enc_ext_mac[2],
           enc_ext_mac[3], enc_ext_mac[4], enc_ext_mac[5]);

    // Decrypt on slave side (reverse order)
    uint8_t dec_ext_mac[6];
    aes_ctr_decrypt(enc_ext_mac, 6, dec_ext_mac, ACTIVATE_external_KEY_sertrf);
    printf("  After ext decrypt: %02X:%02X:%02X:%02X:%02X:%02X\n",
           dec_ext_mac[0], dec_ext_mac[1], dec_ext_mac[2],
           dec_ext_mac[3], dec_ext_mac[4], dec_ext_mac[5]);

    uint8_t final_mac[6];
    aes_ctr_decrypt(dec_ext_mac, 6, final_mac, ACTIVATE_internal_KEY_sertrf);
    printf("  After int decrypt: %02X:%02X:%02X:%02X:%02X:%02X\n",
           final_mac[0], final_mac[1], final_mac[2],
           final_mac[3], final_mac[4], final_mac[5]);

    TEST_ASSERT_MEMEQ(mac, final_mac, 6, suite,
                      "Double encryption decrypt produces original MAC");

    // Verify intermediate comparison: dec_ext_mac should equal enc_int_mac
    TEST_ASSERT_MEMEQ(enc_int_mac, dec_ext_mac, 6, suite,
                      "External decryption produces internal-encrypted MAC");
}

static void test_aes_all_product_keys(test_suite_t *suite) {
    print_section("All Product Key Tests");

    uint8_t mac[6] = {0xDE, 0xAD, 0xBE, 0xEF, 0xCA, 0xFE};

    // Test SBDEMO (default keys)
    uint8_t enc[6], dec[6];
    aes_ctr_encrypt(mac, 6, enc, ACTIVATE_internal_KEY_def);
    aes_ctr_decrypt(enc, 6, dec, ACTIVATE_internal_KEY_def);
    TEST_ASSERT_MEMEQ(mac, dec, 6, suite, "SBDEMO key encryption");

    // Test SERTRF
    aes_ctr_encrypt(mac, 6, enc, ACTIVATE_internal_KEY_sertrf);
    aes_ctr_decrypt(enc, 6, dec, ACTIVATE_internal_KEY_sertrf);
    TEST_ASSERT_MEMEQ(mac, dec, 6, suite, "SERTRF key encryption");

    // Test SWC3V0
    aes_ctr_encrypt(mac, 6, enc, ACTIVATE_internal_KEY_swc3v0);
    aes_ctr_decrypt(enc, 6, dec, ACTIVATE_internal_KEY_swc3v0);
    TEST_ASSERT_MEMEQ(mac, dec, 6, suite, "SWC3V0 key encryption");
}

static void test_aes_ctr_deterministic(test_suite_t *suite) {
    print_section("AES CTR Mode Deterministic Property");

    // CTR mode with same nonce should produce same output
    uint8_t data[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    uint8_t out1[6], out2[6];

    aes_ctr_encrypt(data, 6, out1, ACTIVATE_internal_KEY_def);
    aes_ctr_encrypt(data, 6, out2, ACTIVATE_internal_KEY_def);

    // For same nonce (all zeros), outputs should be same
    TEST_ASSERT_MEMEQ(out1, out2, 6, suite, "CTR mode deterministic (same nonce)");

    // Verify output is not just copy of input
    TEST_ASSERT_FALSE(memcmp(data, out1, 6) == 0, suite, "CTR output differs from input");
}

//==============================================================================
// Test Suite Runner
//==============================================================================

void run_aes_tests(void) {
    test_suite_t suite;
    test_init(&suite, "AES-CTR Encryption Tests");

    print_header("AES-CTR Encryption Tests");
    printf("Testing AES-CTR mode used in activate system MAC encryption\n");

    test_aes_ctr_basic(&suite);
    test_aes_mac_encryption(&suite);
    test_aes_double_encryption(&suite);
    test_aes_all_product_keys(&suite);
    test_aes_ctr_deterministic(&suite);

    test_print_results(&suite);

    free(suite.cases);
}