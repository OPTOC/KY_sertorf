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
 * @breif 获取ESP MAC地址
 */
esp_err_t esp_efuse_mac_get_default_id(uint8_t *mac);

/**
 * @brief 获取BLE MAC地址
 */
esp_err_t esp_efuse_ble_mac_get_default(uint8_t *mac);