#pragma once

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include "os/os.h"
#include "sys_log.h"
#include "mbedtls/aes.h"
#include <esp_err.h>
#include "esp_system.h"
#include "esp_mac.h"
#include "../data_port/ble_spp/ble_spp_server.h"



/**
 * @brief AES加密
 */
// void sertrf_aes_ctr_encrypt(uint8_t *data, uint32_t len,uint8_t* output);
void ky_aes_ctr_encrypt(const uint8_t *data, uint32_t len,uint8_t* output, uint8_t *key_custom);
/**
 * @brief AES解密
 */
// void sertrf_aes_ctr_decrypt(uint8_t *data, uint32_t len,uint8_t* output);
void ky_aes_ctr_decrypt(const uint8_t *data, uint32_t len,uint8_t* output, uint8_t *key_custom);