#pragma once

#include <stdint.h>

// AES-CTR encryption/decryption
void aes_ctr_encrypt(const uint8_t *data, size_t len, uint8_t *output, const uint8_t *key);
void aes_ctr_decrypt(const uint8_t *data, size_t len, uint8_t *output, const uint8_t *key);

// Run all AES tests
void run_aes_tests(void);