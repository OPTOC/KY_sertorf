/*
 * SPDX-FileCopyrightText: 2015-2023 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdlib.h>
#include "esp_system.h"
#include "esp_log.h"
#include "esp_err.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "usb/usb_host.h"
#include "usb/cdc_acm_host.h"

#define EXAMPLE_USB_HOST_PRIORITY   (20)
#define EXAMPLE_USB_DEVICE_VID      (0x303A)
#define EXAMPLE_USB_DEVICE_PID      (0x4001) // 0x303A:0x4001 (TinyUSB CDC device)
#define EXAMPLE_USB_DEVICE_DUAL_PID (0x4002) // 0x303A:0x4002 (TinyUSB Dual CDC device)
#define EXAMPLE_TX_STRING           ("CDC test string!")
#define EXAMPLE_TX_TIMEOUT_MS       (1000)

static const char *TAG = "USB-CDC";
static SemaphoreHandle_t device_disconnected_sem;

// CDC设备句柄
cdc_acm_dev_hdl_t cdc_dev = NULL;
/**
 * @brief Data received callback
 *
 * @param[in] data     Pointer to received data
 * @param[in] data_len Length of received data in bytes
 * @param[in] arg      Argument we passed to the device open function
 * @return
 *   true:  We have processed the received data
 *   false: We expect more data
 */
static bool handle_rx(const uint8_t *data, size_t data_len, void *arg)
{
    ESP_LOGI(TAG, "Data received");
    // ESP_LOG_BUFFER_HEXDUMP(TAG, data, data_len, ESP_LOG_INFO);
    return true;
}

/**
 * @brief Device event callback
 *
 * Apart from handling device disconnection it doesn't do anything useful
 *
 * @param[in] event    Device event type and data
 * @param[in] user_ctx Argument we passed to the device open function
 */
static void handle_event(const cdc_acm_host_dev_event_data_t *event, void *user_ctx)
{
    switch (event->type) {
    case CDC_ACM_HOST_ERROR:
        ESP_LOGE(TAG, "CDC-ACM error has occurred, err_no = %i", event->data.error);
        break;
    // case CDC_ACM_HOST_DEVICE_DISCONNECTED:
    //     ESP_LOGI(TAG, "Device suddenly disconnected");
    //     ESP_ERROR_CHECK(cdc_acm_host_close(event->data.cdc_hdl));
    //     cdc_dev = NULL;
    //     xSemaphoreGive(device_disconnected_sem);
    //     break;
    case CDC_ACM_HOST_SERIAL_STATE:
        ESP_LOGI(TAG, "Serial state notif 0x%04X", event->data.serial_state.val);
        break;
    case CDC_ACM_HOST_NETWORK_CONNECTION:
    default:
        ESP_LOGW(TAG, "Unsupported CDC event: %i", event->type);
        break;
    }
}

static void drvice_handle_event(cdc_host_event_t cdc_eventv, void *arg)
{
    switch (cdc_eventv.event) {
    // 打开CDC设备
    case CDC_DEVICE_CONNECTED:
        ESP_LOGI(TAG, "Compatible USB device connected: Type=%d, VID=0x%04X, PID=0x%04X",
                 cdc_eventv.type, (int)cdc_eventv.vendor_id, (int)cdc_eventv.product_id);
        {
            // 打开cdc设备
            const cdc_acm_host_device_config_t dev_config = {
                .connection_timeout_ms = 1000,
                .out_buffer_size = 512,
                .in_buffer_size = 512,
                .user_arg = NULL,
                .event_cb = handle_event,
                .data_cb = handle_rx
            };
        
            esp_err_t err = cdc_acm_host_open(cdc_eventv.vendor_id, cdc_eventv.product_id, 0, &dev_config, &cdc_dev);
            if (ESP_OK != err) {
                    ESP_LOGI(TAG, "Failed to open device");
            }
        }
        break;
    // 注销CDC设备
    case CDC_DEVICE_DISCONNECTED:
        {
            cdc_acm_host_dev_event_data_t* cdc_acm_host_dev_event = (cdc_acm_host_dev_event_data_t *)arg;

            ESP_LOGI(TAG, "Compatible USB device disconnected: Type=%d, VID=0x%04X, PID=0x%04X",
                    cdc_eventv.type, (int)cdc_eventv.vendor_id, (int)cdc_eventv.product_id);
            ESP_ERROR_CHECK(cdc_acm_host_close(cdc_acm_host_dev_event->data.cdc_hdl));
            xSemaphoreGive(device_disconnected_sem);
        }
        break;

    case DFU_DEVICE_CONNECTED:
        ESP_LOGI(TAG, "Compatible DFU device connected: Type=%d, VID=0x%04X, PID=0x%04X",
                 cdc_eventv.type, (int)cdc_eventv.vendor_id, (int)cdc_eventv.product_id);
        
        {
            // 打开DFU设备
            const cdc_acm_host_device_config_t dev_config = {
                .connection_timeout_ms = 1000,
                .out_buffer_size = 512,
                .in_buffer_size = 512,
                .user_arg = NULL,
                .event_cb = handle_event,
                .data_cb = handle_rx
            };
        
            esp_err_t err = dfu_host_open(cdc_eventv.vendor_id, cdc_eventv.product_id, 0, &dev_config, &cdc_dev);
            if (ESP_OK != err) {
                    ESP_LOGI(TAG, "Failed to open device");
            }
            // dfu_host_desc_print(cdc_dev);
        }
        break;
        
    case DFU_DEVICE_DISCONNECTED:
    {
        cdc_acm_host_dev_event_data_t* cdc_acm_host_dev_event = (cdc_acm_host_dev_event_data_t *)arg;
        ESP_LOGI(TAG, "Compatible DFU device disconnected: Type=%d, VID=0x%04X, PID=0x%04X",
                 cdc_eventv.type, (int)cdc_eventv.vendor_id, (int)cdc_eventv.product_id);
        ESP_ERROR_CHECK(dfu_host_close(cdc_acm_host_dev_event->data.cdc_hdl));
        xSemaphoreGive(device_disconnected_sem);
    }
        break;
    default:
        ESP_LOGW(TAG, "Unknown event received: %d", cdc_eventv.event);
        break;
    }
}

/**
 * @brief USB Host library handling task
 *
 * @param arg Unused
 */
static void usb_lib_task(void *arg)
{
    while (1) {
        // Start handling system events
        uint32_t event_flags;
        usb_host_lib_handle_events(portMAX_DELAY, &event_flags);
        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            ESP_ERROR_CHECK(usb_host_device_free_all());
        }
        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_ALL_FREE) {
            ESP_LOGI(TAG, "USB: All devices freed");
            // Continue handling USB events to allow device reconnection
        }
    }
}

/**
 * @brief Main application
 *
 * Here we open a USB CDC device and send some data to it
 */
void app_main(void)
{
    device_disconnected_sem = xSemaphoreCreateBinary();
    assert(device_disconnected_sem);

    // Install USB Host driver. Should only be called once in entire application
    ESP_LOGI(TAG, "Installing USB Host");
    const usb_host_config_t host_config = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LEVEL1,
    };
    ESP_ERROR_CHECK(usb_host_install(&host_config));

    // Create a task that will handle USB library events
    // 需要创建一个用于usb库的任务
    BaseType_t task_created = xTaskCreate(usb_lib_task, "usb_lib", 4096, xTaskGetCurrentTaskHandle(), EXAMPLE_USB_HOST_PRIORITY, NULL);
    assert(task_created == pdTRUE);

    ESP_LOGI(TAG, "Installing CDC-ACM driver");
    const cdc_acm_host_driver_config_t cdc_acm_driver_config_default = {
        .driver_task_stack_size = 4096,
        .driver_task_priority = 10,
        .xCoreID = 0,
        .new_dev_cb = drvice_handle_event,
    };
    ESP_ERROR_CHECK(cdc_acm_host_install(&cdc_acm_driver_config_default));

    while(1)
    {
        if (cdc_dev != NULL) {
            static bool dfu_once = false;
                if (!dfu_once) {

                // 重置状态
                dfu_status_reset(cdc_dev);
                // GET 命令列表缓冲，STM32 DFU 按 AN3156 4.2 返回 4 字节命令码
                uint8_t cmd_buf[8] = {0};
                // uint8_t data_buf[2048] = {0};
                uint8_t* data_buf = (uint8_t*)malloc(1024 * sizeof(uint8_t));
                memset(data_buf, 11, 1024 * sizeof(uint8_t));
                // 4.2 GET 命令：DFU_UPLOAD block 0，读取设备支持的命令集（预期 0x00 0x21 0x41 0x92）
                esp_err_t ret = dfu_host_send_custom_request(
                    cdc_dev,
                    USB_BM_REQUEST_TYPE_DIR_IN | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
                    DFU_UPLOAD, 0, EXAMPLE_DFU_INTERFACE, 4, cmd_buf);
                if (ret == ESP_OK) {
                    ESP_LOGI(TAG, "DFU_GET commands: %02X %02X %02X %02X",
                             cmd_buf[0], cmd_buf[1], cmd_buf[2], cmd_buf[3]);
                } else {
                    ESP_LOGW(TAG, "DFU_GET commands failed: %s", esp_err_to_name(ret));
                }
                
                // ret = dfu_read_buf(cdc_dev , data_buf, 1024);
                // if( ret == ESP_OK) {
                //     ESP_LOGI(TAG, "Read IDCODE: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
                //              data_buf[0], data_buf[1], data_buf[2], data_buf[3], data_buf[4], data_buf[5], data_buf[6], data_buf[7], 
                //              data_buf[8], data_buf[9], data_buf[10], data_buf[11], data_buf[12], data_buf[13], data_buf[14], data_buf[15]);
                // } else {
                //     ESP_LOGW(TAG, "Read IDCODE failed: %s", esp_err_to_name(ret));
                // }
                // uint8_t buf[4];

                // // 1) block 0，payload 0x21 + addr
                // ESP_ERROR_CHECK(dfu_set_address_pointer(cdc_dev, 0xE0042000));

                // // 2) 轮询直到 bState == dfuDNLOAD_IDLE(0x05)。若 bState==dfuERROR，先发 DFU_CLRSTATUS 再重试。
                // uint8_t st[6];
                // ESP_ERROR_CHECK(dfu_host_send_custom_request(
                //     cdc_dev, USB_BM_REQUEST_TYPE_DIR_IN | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
                //     DFU_GETSTATUS, 0, EXAMPLE_DFU_INTERFACE, sizeof(st), st));
                // if (st[4] == STM32_DFU_STATE_ERROR) {
                //     uint8_t dummy;
                //     dfu_host_send_custom_request(cdc_dev,
                //         USB_BM_REQUEST_TYPE_DIR_OUT | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
                //         DFU_CLRSTATUS, 0, EXAMPLE_DFU_INTERFACE, 0, &dummy);
                //     // 返回/重试
                // }

                // // 3) 读：UPLOAD，wValue = 2（系统 DFU 第一个数据块）
                // ESP_ERROR_CHECK(dfu_host_send_custom_request(
                //     cdc_dev,
                //     USB_BM_REQUEST_TYPE_DIR_IN | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
                //     DFU_UPLOAD, 2, EXAMPLE_DFU_INTERFACE, sizeof(buf), buf));
                // ESP_LOGI(TAG, "IDCODE = %02X %02X %02X %02X", buf[0], buf[1], buf[2], buf[3]);

                // // 取消读保护
                // ret = dfu_unprotect(cdc_dev);
                // if (ret == ESP_OK)
                // {
                //     ESP_LOGI(TAG, "DFU unprotect successful");
                // } else {
                //     ESP_LOGW(TAG, "DFU unprotect failed: %s", esp_err_to_name(ret));
                // }
                // 选择地址
                // ret = dfu_set_address_pointer(cdc_dev, 0x08000000);
                // if (ret == ESP_OK)
                // {
                //     ESP_LOGI(TAG, "DFU set address pointer successful");
                // } else {
                //     ESP_LOGW(TAG, "DFU set address pointer failed: %s", esp_err_to_name(ret));
                // }
                // 清除内存
                ret = dfu_total_erasure(cdc_dev);
                if (ret == ESP_OK)
                {
                    ESP_LOGI(TAG, "DFU total erase successful");
                } else {
                    ESP_LOGW(TAG, "DFU total erase failed: %s", esp_err_to_name(ret));
                }

                // 写入数据
                ret = dfu_wirte_buf(cdc_dev, data_buf, 1024, 0);
                if (ret == ESP_OK)
                {
                    ESP_LOGI(TAG, "DFU write buffer successful");
                } else {
                    ESP_LOGW(TAG, "DFU write buffer failed: %s", esp_err_to_name(ret));
                }
                // // 触发跳转到应用：在 DFU 模式下发送 0 长度 DNLOAD 进入 Manifest，设备将复位重枚举
                // ret = dfu_host_send_custom_request(
                //     cdc_dev,
                //     USB_BM_REQUEST_TYPE_DIR_OUT | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
                //     DFU_DNLOAD, 0, EXAMPLE_DFU_INTERFACE, 0, NULL);
                // if (ret == ESP_OK) {
                //     ESP_LOGI(TAG, "DFU leave request sent (0-length DNLOAD), device should reset/re-enum");
                // } else {
                //     ESP_LOGW(TAG, "DFU leave failed: %s", esp_err_to_name(ret));
                    // }
                free(data_buf);
                dfu_once = true; // 演示一次即可
            }
        } else {
            ESP_LOGI(TAG, "No CDC device connected");
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
