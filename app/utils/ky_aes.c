#include "ky_aes.h"

#define KY_PRIVATE_KEY "1234567890abcdef"
/**
 * @brief AES加密
 */

void ky_aes_ctr_encrypt(const uint8_t *data, uint32_t len,uint8_t* output, uint8_t *key_custom)
{
    size_t nc_off = 0;
    unsigned char nonce_counter[16] = {0}; // 初始计数器块 (可用随机数 + 计数)
    unsigned char stream_block[16] = {0};  // 内部缓冲

    const unsigned char key[16] = KY_PRIVATE_KEY; // 128-bit key

    if(key_custom != NULL)
    {
        memcpy((void*)key, key_custom, 16);
    }
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    mbedtls_aes_setkey_enc(&aes, key, 128);

    // 加密
    mbedtls_aes_crypt_ctr(&aes, len, &nc_off,
                          nonce_counter, stream_block, data, output);
    mbedtls_aes_free(&aes);
}
/**
 * @brief AES解密
 */

void ky_aes_ctr_decrypt(const uint8_t *data, uint32_t len,uint8_t* output, uint8_t *key_custom)
{
    size_t nc_off = 0;
    unsigned char nonce_counter[16] = {0}; // 初始计数器块 (可用随机数 + 计数)
    unsigned char stream_block[16] = {0};  // 内部缓冲

    const unsigned char key[16] = KY_PRIVATE_KEY; // 128-bit key
    if(key_custom != NULL)
    {
        memcpy((void*)key, key_custom, 16);
    }
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    mbedtls_aes_setkey_enc(&aes, key, 128);

    mbedtls_aes_crypt_ctr(&aes, len, &nc_off,
                          nonce_counter, stream_block, data, output);
    mbedtls_aes_free(&aes);
}