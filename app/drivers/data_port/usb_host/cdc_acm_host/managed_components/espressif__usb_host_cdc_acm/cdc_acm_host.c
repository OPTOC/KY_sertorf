/*
 * SPDX-FileCopyrightText: 2015-2025 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sys/queue.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/event_groups.h"
#include "soc/soc_caps.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_system.h"

#include "usb/usb_host.h"
#include "usb/cdc_acm_host.h"
#include "cdc_host_descriptor_parsing.h"
#include "cdc_host_common.h"
#include "cdc_host_acm_compliant.h"

static const char *TAG = "cdc_acm";

// Control transfer constants
#define CDC_ACM_CTRL_TRANSFER_SIZE (64)   // All standard CTRL requests and responses fit in this size
#define CDC_ACM_CTRL_TIMEOUT_MS    (5000) // Every CDC device should be able to respond to CTRL transfer in 5 seconds

// CDC-ACM spinlock
static portMUX_TYPE cdc_acm_lock = portMUX_INITIALIZER_UNLOCKED;
#define CDC_ACM_ENTER_CRITICAL()   portENTER_CRITICAL(&cdc_acm_lock)
#define CDC_ACM_EXIT_CRITICAL()    portEXIT_CRITICAL(&cdc_acm_lock)

// CDC-ACM events
#define CDC_ACM_TEARDOWN          BIT0
#define CDC_ACM_TEARDOWN_COMPLETE BIT1

// CDC-ACM driver object
typedef struct {
    usb_host_client_handle_t cdc_acm_client_hdl;        /*!< USB Host handle reused for all CDC-ACM devices in the system */
    SemaphoreHandle_t open_close_mutex;
    EventGroupHandle_t event_group;
    cdc_acm_new_dev_callback_t new_dev_cb;
    SLIST_HEAD(list_dev, cdc_dev_s) cdc_devices_list;   /*!< List of open pseudo devices */
} cdc_acm_obj_t;

static cdc_acm_obj_t *p_cdc_acm_obj = NULL;

/**
 * @brief Default CDC-ACM driver configuration
 *
 * This configuration is used when user passes NULL to config pointer during device open.
 */
static const cdc_acm_host_driver_config_t cdc_acm_driver_config_default = {
    .driver_task_stack_size = 4096,
    .driver_task_priority = 10,
    .xCoreID = 0,
    .new_dev_cb = NULL,
};


// 用于适配其他USB设备
static const usb_device_id_t g_compatiable_usb_device_list[] = {
    {.type = USB_DEVICE_TYPE_CDC, .vendor_id = 0x1209, .product_id = 0x5741},
    {.type = USB_DEVICE_TYPE_CDC, .vendor_id = 0x483, .product_id = 0x5740},
    {.type = USB_DEVICE_TYPE_CDC, .vendor_id = 0x0303a, .product_id = 0x4001},
    {.type = USB_DEVICE_TYPE_DFU, .vendor_id = 0x483, .product_id = 0xDF11}};

compatible_usb_device_t compatible_usb_device; /**< 兼容USB设备 */
/**
 * @brief Notification received callback
 *
 * Notification (interrupt) IN transfer is submitted at the end of this function to ensure periodic poll of IN endpoint.
 *
 * @param[in] transfer Transfer that triggered the callback
 */
static void notif_xfer_cb(usb_transfer_t *transfer);

/**
 * @brief Data received callback
 *
 * Data (bulk) IN transfer is submitted at the end of this function to ensure continuous poll of IN endpoint.
 *
 * @param[in] transfer Transfer that triggered the callback
 */
static void in_xfer_cb(usb_transfer_t *transfer);

/**
 * @brief Data send callback
 *
 * Reused for bulk OUT and CTRL transfers
 *
 * @param[in] transfer Transfer that triggered the callback
 */
static void out_xfer_cb(usb_transfer_t *transfer);

/**
 * @brief USB Host Client event callback
 *
 * Handling of USB device connection/disconnection to/from root HUB.
 *
 * @param[in] event_msg Event message type
 * @param[in] arg Caller's argument (not used in this driver)
 */
// 描述设备连接与断开的操作
static void usb_event_cb(const usb_host_client_event_msg_t *event_msg, void *arg);

/**
 * @brief Reset IN transfer
 *
 * In in_xfer_cb() we can modify IN transfer parameters, this function resets the transfer to its defaults
 *
 * @param[in] cdc_dev Pointer to CDC device
 */
// 重置IN传输
static void cdc_acm_reset_in_transfer(cdc_dev_t *cdc_dev)
{
    assert(cdc_dev->data.in_xfer);
    usb_transfer_t *transfer = cdc_dev->data.in_xfer;
    uint8_t **ptr = (uint8_t **)(&(transfer->data_buffer));
    *ptr = cdc_dev->data.in_data_buffer_base;
    transfer->num_bytes = transfer->data_buffer_size;
    // This is a hotfix for IDF changes, where 'transfer->data_buffer_size' does not contain actual buffer length,
    // but *allocated* buffer length, which can be larger if CONFIG_HEAP_POISONING_COMPREHENSIVE is enabled
    transfer->num_bytes -= transfer->data_buffer_size % cdc_dev->data.in_mps;
}

/**
 * @brief CDC-ACM driver handling task
 *
 * USB host client registration and deregistration is handled here.
 *
 * @param[in] arg User's argument. Handle of a task that started this task.
 */
static void cdc_acm_client_task(void *arg)
{
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    cdc_acm_obj_t *cdc_acm_obj = p_cdc_acm_obj; // Make local copy of the driver's handle
    assert(cdc_acm_obj->cdc_acm_client_hdl);

    // Start handling client's events
    while (1) {
        usb_host_client_handle_events(cdc_acm_obj->cdc_acm_client_hdl, portMAX_DELAY);
        EventBits_t events = xEventGroupGetBits(cdc_acm_obj->event_group);
        if (events & CDC_ACM_TEARDOWN) {
            break;
        }
    }

    ESP_LOGD(TAG, "Deregistering client");
    ESP_ERROR_CHECK(usb_host_client_deregister(cdc_acm_obj->cdc_acm_client_hdl));
    xEventGroupSetBits(cdc_acm_obj->event_group, CDC_ACM_TEARDOWN_COMPLETE);
    vTaskDelete(NULL);
}

/**
 * @brief Cancel transfer and reset endpoint
 *
 * This function will cancel ongoing transfer a reset its endpoint to ready state.
 *
 * @param[in] dev_hdl USB device handle
 * @param[in] transfer Transfer to be cancelled
 * @return esp_err_t
 */
// 取消传输，并重置端点
static esp_err_t cdc_acm_reset_transfer_endpoint(usb_device_handle_t dev_hdl, usb_transfer_t *transfer)
{
    assert(dev_hdl);
    assert(transfer);

    ESP_RETURN_ON_ERROR(usb_host_endpoint_halt(dev_hdl, transfer->bEndpointAddress), TAG,);
    ESP_RETURN_ON_ERROR(usb_host_endpoint_flush(dev_hdl, transfer->bEndpointAddress), TAG,);
    usb_host_endpoint_clear(dev_hdl, transfer->bEndpointAddress);
    return ESP_OK;
}

/**
 * @brief Start CDC device
 *
 * After this call, USB host peripheral will continuously poll IN endpoints.
 *
 * @param cdc_dev
 * @param[in] event_cb  Device event callback
 * @param[in] in_cb     Data received callback
 * @param[in] user_arg  Optional user's argument, that will be passed to the callbacks
 * @return esp_err_t
 */
static esp_err_t cdc_acm_start(cdc_dev_t *cdc_dev, cdc_acm_host_dev_callback_t event_cb, cdc_acm_data_callback_t in_cb, void *user_arg)
{
    esp_err_t ret = ESP_OK;
    assert(cdc_dev);

    CDC_ACM_ENTER_CRITICAL();
    cdc_dev->notif.cb = event_cb;
    cdc_dev->data.in_cb = in_cb;
    cdc_dev->cb_arg = user_arg;
    CDC_ACM_EXIT_CRITICAL();

    // Claim data interface and start polling its IN endpoint
    // 获取数据接口并开始轮询其IN端点
    ESP_GOTO_ON_ERROR(
        usb_host_interface_claim(
            p_cdc_acm_obj->cdc_acm_client_hdl,
            cdc_dev->dev_hdl,
            cdc_dev->data.intf_desc->bInterfaceNumber,
            cdc_dev->data.intf_desc->bAlternateSetting),
        err, TAG, "Could not claim interface");
    if (cdc_dev->data.in_xfer) {
        ESP_LOGD(TAG, "Submitting poll for BULK IN transfer");
        ESP_ERROR_CHECK(usb_host_transfer_submit(cdc_dev->data.in_xfer));
    }

    // If notification are supported, claim its interface and start polling its IN endpoint
    // 如果支持通知接口，则声明该接口并开始轮询其IN端点
    if (cdc_dev->notif.xfer) {
        if (cdc_dev->notif.intf_desc != cdc_dev->data.intf_desc) {
            ESP_GOTO_ON_ERROR(
                usb_host_interface_claim(
                    p_cdc_acm_obj->cdc_acm_client_hdl,
                    cdc_dev->dev_hdl,
                    cdc_dev->notif.intf_desc->bInterfaceNumber,
                    cdc_dev->notif.intf_desc->bAlternateSetting),
                err, TAG, "Could not claim interface");
        }
        ESP_LOGD(TAG, "Submitting poll for INTR IN transfer");
        ESP_ERROR_CHECK(usb_host_transfer_submit(cdc_dev->notif.xfer));
    }

    // Everything OK, add the device into list and return
    CDC_ACM_ENTER_CRITICAL();
    SLIST_INSERT_HEAD(&p_cdc_acm_obj->cdc_devices_list, cdc_dev, list_entry);
    CDC_ACM_EXIT_CRITICAL();
    return ret;

err:
    usb_host_interface_release(p_cdc_acm_obj->cdc_acm_client_hdl, cdc_dev->dev_hdl, cdc_dev->data.intf_desc->bInterfaceNumber);
    if (cdc_dev->notif.xfer && (cdc_dev->notif.intf_desc != cdc_dev->data.intf_desc)) {
        usb_host_interface_release(p_cdc_acm_obj->cdc_acm_client_hdl, cdc_dev->dev_hdl, cdc_dev->notif.intf_desc->bInterfaceNumber);
    }
    return ret;
}

static void cdc_acm_transfers_free(cdc_dev_t *cdc_dev);
/**
 * @brief Helper function that releases resources claimed by CDC device
 *
 * Close underlying USB device, free device driver memory
 *
 * @note All interfaces claimed by this device must be release before calling this function
 * @param cdc_dev CDC device handle to be removed
 */
static void cdc_acm_device_remove(cdc_dev_t *cdc_dev)
{
    assert(cdc_dev);
    cdc_acm_transfers_free(cdc_dev);
    free(cdc_dev->cdc_func_desc);
    // We don't check the error code of usb_host_device_close, as the close might fail, if someone else is still using the device (not all interfaces are released)
    usb_host_device_close(p_cdc_acm_obj->cdc_acm_client_hdl, cdc_dev->dev_hdl); // Gracefully continue on error
    free(cdc_dev);
}

void usb_config_descriptor(cdc_dev_t *cdc_dev, const usb_config_desc_t *cfg_desc)
{
    if (cfg_desc == NULL) {
        return;
    }

    int offset = 0;
    uint16_t wTotalLength = cfg_desc->wTotalLength;
    const usb_standard_desc_t *next_desc = (const usb_standard_desc_t *)cfg_desc;

    do {
        switch (next_desc->bDescriptorType) {
        case USB_B_DESCRIPTOR_TYPE_CONFIGURATION:
            break;
        case USB_B_DESCRIPTOR_TYPE_INTERFACE:
            break;
        case USB_B_DESCRIPTOR_TYPE_ENDPOINT:
            break;
        case USB_B_DESCRIPTOR_TYPE_INTERFACE_ASSOCIATION:
            break;
        case DFU_FUNCTION_DESC:
            memcpy(&cdc_dev->data.dfu_msg, next_desc, sizeof(dfu_function_des_t));
            // printf("DFU Function Desc: bmAttributes:0x%02x wDetachTimeOut:%d wTransferSize:%d bcdDFUVersion:0x%04x\n",
            //        cdc_dev->data.dfu_msg.fun_des.bmAttributes,
            //        cdc_dev->data.dfu_msg.fun_des.wDetachTimeout,
            //        cdc_dev->data.dfu_msg.fun_des.wTransferSize,
            //        cdc_dev->data.dfu_msg.fun_des.bcdDFUVersion);
            break;
        default:
            break;
        }

        next_desc = usb_parse_next_descriptor(next_desc, wTotalLength, &offset);

    } while (next_desc != NULL);
}
/**
 * @brief Open USB device with requested VID/PID
 *
 * This function has two regular return paths:
 * 1. USB device with matching VID/PID is already opened by this driver: allocate new CDC device on top of the already opened USB device.
 * 2. USB device with matching VID/PID is NOT opened by this driver yet: poll USB connected devices until it is found.
 *
 * @note This function will block for timeout_ms, if the device is not enumerated at the moment of calling this function.
 * @param[in] vid Vendor ID
 * @param[in] pid Product ID
 * @param[in] timeout_ms Connection timeout [ms]
 * @param[out] dev CDC-ACM device
 * @return esp_err_t
 */
static esp_err_t cdc_acm_find_and_open_usb_device(uint16_t vid, uint16_t pid, int timeout_ms, cdc_dev_t **dev)
{
    assert(p_cdc_acm_obj);
    assert(dev);

    *dev = calloc(1, sizeof(cdc_dev_t));
    if (*dev == NULL) {
        return ESP_ERR_NO_MEM;
    }

    // First, check list of already opened CDC devices
    // 检查以及打开的设备列表里是否存在该设备，如果是，则直接返回并赋值设备句柄
    ESP_LOGD(TAG, "Checking list of opened USB devices");
    cdc_dev_t *cdc_dev;
    SLIST_FOREACH(cdc_dev, &p_cdc_acm_obj->cdc_devices_list, list_entry) {
        const usb_device_desc_t *device_desc;
        ESP_ERROR_CHECK(usb_host_get_device_descriptor(cdc_dev->dev_hdl, &device_desc));
        if ((vid == device_desc->idVendor || vid == CDC_HOST_ANY_VID) &&
                (pid == device_desc->idProduct || pid == CDC_HOST_ANY_PID)) {
            // Return path 1:
            (*dev)->dev_hdl = cdc_dev->dev_hdl;
            return ESP_OK;
        }
    }

    // Second, poll connected devices until new device is connected or timeout
    // 添加超时时间
    TickType_t timeout_ticks = (timeout_ms == 0) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    TimeOut_t connection_timeout;
    vTaskSetTimeOutState(&connection_timeout);
    // 寻找连接设备
    do {
        ESP_LOGD(TAG, "Checking list of connected USB devices");
        uint8_t dev_addr_list[10];
        int num_of_devices;
        ESP_ERROR_CHECK(usb_host_device_addr_list_fill(sizeof(dev_addr_list), dev_addr_list, &num_of_devices));

        // Go through device address list and find the one we are looking for
        for (int i = 0; i < num_of_devices; i++) {
            usb_device_handle_t current_device;
            // Open USB device
            if (usb_host_device_open(p_cdc_acm_obj->cdc_acm_client_hdl, dev_addr_list[i], &current_device) != ESP_OK) {
                continue; // In case we failed to open this device, continue with next one in the list
            }
            assert(current_device);
            const usb_device_desc_t *device_desc;
            // 获取设备描述符
            ESP_ERROR_CHECK(usb_host_get_device_descriptor(current_device, &device_desc));
            if ((vid == device_desc->idVendor || vid == CDC_HOST_ANY_VID) &&
                    (pid == device_desc->idProduct || pid == CDC_HOST_ANY_PID)) {
                // Return path 2:
                (*dev)->dev_hdl = current_device;
                return ESP_OK;
            }
            usb_host_device_close(p_cdc_acm_obj->cdc_acm_client_hdl, current_device);
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    } while (xTaskCheckForTimeOut(&connection_timeout, &timeout_ticks) == pdFALSE);

    // Timeout was reached, clean-up
    free(*dev);
    *dev = NULL;
    return ESP_ERR_NOT_FOUND;
}

esp_err_t cdc_acm_host_install(const cdc_acm_host_driver_config_t *driver_config)
{
    CDC_ACM_CHECK(!p_cdc_acm_obj, ESP_ERR_INVALID_STATE);

    // Check driver configuration, use default if NULL is passed
    if (driver_config == NULL) {
        driver_config = &cdc_acm_driver_config_default;
    }

    // Allocate all we need for this driver
    esp_err_t ret;
    cdc_acm_obj_t *cdc_acm_obj = heap_caps_calloc(1, sizeof(cdc_acm_obj_t), MALLOC_CAP_DEFAULT);
    EventGroupHandle_t event_group = xEventGroupCreate();
    SemaphoreHandle_t mutex = xSemaphoreCreateMutex();
    TaskHandle_t driver_task_h = NULL;
    xTaskCreatePinnedToCore(
        cdc_acm_client_task, "USB-CDC", driver_config->driver_task_stack_size, NULL,
        driver_config->driver_task_priority, &driver_task_h, driver_config->xCoreID);

    if (cdc_acm_obj == NULL || driver_task_h == NULL || event_group == NULL || mutex == NULL) {
        ret = ESP_ERR_NO_MEM;
        goto err;
    }

    // Register USB Host client
    usb_host_client_handle_t usb_client = NULL;
    const usb_host_client_config_t client_config = {
        .is_synchronous = false,
        .max_num_event_msg = 3,
        .async.client_event_callback = usb_event_cb,
        .async.callback_arg = NULL
    };
    ESP_GOTO_ON_ERROR(usb_host_client_register(&client_config, &usb_client), err, TAG, "Failed to register USB host client");

    // Initialize CDC-ACM driver structure
    SLIST_INIT(&(cdc_acm_obj->cdc_devices_list));
    cdc_acm_obj->event_group = event_group;
    cdc_acm_obj->open_close_mutex = mutex;
    cdc_acm_obj->cdc_acm_client_hdl = usb_client;
    cdc_acm_obj->new_dev_cb = driver_config->new_dev_cb;

    // Between 1st call of this function and following section, another task might try to install this driver:
    // Make sure that there is only one instance of this driver in the system
    CDC_ACM_ENTER_CRITICAL();
    if (p_cdc_acm_obj) {
        // Already created
        ret = ESP_ERR_INVALID_STATE;
        CDC_ACM_EXIT_CRITICAL();
        goto client_err;
    } else {
        p_cdc_acm_obj = cdc_acm_obj;
    }
    CDC_ACM_EXIT_CRITICAL();

    // Everything OK: Start CDC-Driver task and return
    xTaskNotifyGive(driver_task_h);
    return ESP_OK;

client_err:
    usb_host_client_deregister(usb_client);
err: // Clean-up
    free(cdc_acm_obj);
    if (event_group) {
        vEventGroupDelete(event_group);
    }
    if (driver_task_h) {
        vTaskDelete(driver_task_h);
    }
    if (mutex) {
        vSemaphoreDelete(mutex);
    }
    return ret;
}

esp_err_t cdc_acm_host_uninstall()
{
    esp_err_t ret;

    CDC_ACM_ENTER_CRITICAL();
    CDC_ACM_CHECK_FROM_CRIT(p_cdc_acm_obj, ESP_ERR_INVALID_STATE);
    cdc_acm_obj_t *cdc_acm_obj = p_cdc_acm_obj; // Save Driver's handle to temporary handle
    CDC_ACM_EXIT_CRITICAL();

    xSemaphoreTake(p_cdc_acm_obj->open_close_mutex, portMAX_DELAY); // Wait for all open/close calls to finish

    CDC_ACM_ENTER_CRITICAL();
    if (SLIST_EMPTY(&p_cdc_acm_obj->cdc_devices_list)) { // Check that device list is empty (all devices closed)
        p_cdc_acm_obj = NULL; // NULL static driver pointer: No open/close calls form this point
    } else {
        ret = ESP_ERR_INVALID_STATE;
        CDC_ACM_EXIT_CRITICAL();
        goto unblock;
    }
    CDC_ACM_EXIT_CRITICAL();

    // Signal to CDC task to stop, unblock it and wait for its deletion
    xEventGroupSetBits(cdc_acm_obj->event_group, CDC_ACM_TEARDOWN);
    usb_host_client_unblock(cdc_acm_obj->cdc_acm_client_hdl);
    ESP_GOTO_ON_FALSE(
        xEventGroupWaitBits(cdc_acm_obj->event_group, CDC_ACM_TEARDOWN_COMPLETE, pdFALSE, pdFALSE, pdMS_TO_TICKS(100)),
        ESP_ERR_NOT_FINISHED, unblock, TAG,);

    // Free remaining resources and return
    vEventGroupDelete(cdc_acm_obj->event_group);
    xSemaphoreGive(cdc_acm_obj->open_close_mutex);
    vSemaphoreDelete(cdc_acm_obj->open_close_mutex);
    free(cdc_acm_obj);
    return ESP_OK;

unblock:
    xSemaphoreGive(cdc_acm_obj->open_close_mutex);
    return ret;
}
// 注册新的设备回调函数
esp_err_t cdc_acm_host_register_new_dev_callback(cdc_acm_new_dev_callback_t new_dev_cb)
{
    CDC_ACM_ENTER_CRITICAL();
    p_cdc_acm_obj->new_dev_cb = new_dev_cb;
    CDC_ACM_EXIT_CRITICAL();
    return ESP_OK;
}

/**
 * @brief Free USB transfers used by this device
 *
 * @note There can be no transfers in flight, at the moment of calling this function.
 * @param[in] cdc_dev Pointer to CDC device
 */
static void cdc_acm_transfers_free(cdc_dev_t *cdc_dev)
{
    assert(cdc_dev);
    if (cdc_dev->notif.xfer != NULL) {
        usb_host_transfer_free(cdc_dev->notif.xfer);
    }
    if (cdc_dev->data.in_xfer != NULL) {
        cdc_acm_reset_in_transfer(cdc_dev);
        usb_host_transfer_free(cdc_dev->data.in_xfer);
    }
    if (cdc_dev->data.out_xfer != NULL) {
        if (cdc_dev->data.out_xfer->context != NULL) {
            vSemaphoreDelete((SemaphoreHandle_t)cdc_dev->data.out_xfer->context);
        }
        if (cdc_dev->data.out_mux != NULL) {
            vSemaphoreDelete(cdc_dev->data.out_mux);
        }
        usb_host_transfer_free(cdc_dev->data.out_xfer);
    }
    if (cdc_dev->ctrl_transfer != NULL) {
        if (cdc_dev->ctrl_transfer->context != NULL) {
            vSemaphoreDelete((SemaphoreHandle_t)cdc_dev->ctrl_transfer->context);
        }
        if (cdc_dev->ctrl_mux != NULL) {
            vSemaphoreDelete(cdc_dev->ctrl_mux);
        }
        usb_host_transfer_free(cdc_dev->ctrl_transfer);
    }
}

/**
 * @brief Allocate CDC transfers
 *
 * @param[in] cdc_dev       Pointer to CDC device
 * @param[in] notif_ep_desc Pointer to notification EP descriptor
 * @param[in] in_ep_desc-   Pointer to data IN EP descriptor
 * @param[in] in_buf_len    Length of data IN buffer
 * @param[in] out_ep_desc   Pointer to data OUT EP descriptor
 * @param[in] out_buf_len   Length of data OUT buffer
 * @return
 *     - ESP_OK:            Success
 *     - ESP_ERR_NO_MEM:    Not enough memory for transfers and semaphores allocation
 *     - ESP_ERR_NOT_FOUND: IN or OUT endpoints were not found in the selected interface
 */
static esp_err_t cdc_acm_transfers_allocate(cdc_dev_t *cdc_dev, const usb_ep_desc_t *notif_ep_desc, const usb_ep_desc_t *in_ep_desc, size_t in_buf_len, const usb_ep_desc_t *out_ep_desc, size_t out_buf_len)
{
    assert(in_ep_desc);
    assert(out_ep_desc);
    esp_err_t ret;

    // 1. Setup notification transfer if it is supported
    if (notif_ep_desc) {
        ESP_GOTO_ON_ERROR(
            usb_host_transfer_alloc(USB_EP_DESC_GET_MPS(notif_ep_desc), 0, &cdc_dev->notif.xfer),
            err, TAG,);
        cdc_dev->notif.xfer->device_handle = cdc_dev->dev_hdl;
        cdc_dev->notif.xfer->bEndpointAddress = notif_ep_desc->bEndpointAddress;
        cdc_dev->notif.xfer->callback = notif_xfer_cb;
        cdc_dev->notif.xfer->context = cdc_dev;
        cdc_dev->notif.xfer->num_bytes = USB_EP_DESC_GET_MPS(notif_ep_desc);
    }

    // 2. Setup control transfer
    ESP_GOTO_ON_ERROR(
        usb_host_transfer_alloc(CDC_ACM_CTRL_TRANSFER_SIZE, 0, &cdc_dev->ctrl_transfer),
        err, TAG,);
    cdc_dev->ctrl_transfer->timeout_ms = 1000;
    cdc_dev->ctrl_transfer->bEndpointAddress = 0;
    cdc_dev->ctrl_transfer->device_handle = cdc_dev->dev_hdl;
    cdc_dev->ctrl_transfer->callback = out_xfer_cb;
    cdc_dev->ctrl_transfer->context = xSemaphoreCreateBinary();
    ESP_GOTO_ON_FALSE(cdc_dev->ctrl_transfer->context, ESP_ERR_NO_MEM, err, TAG,);
    cdc_dev->ctrl_mux = xSemaphoreCreateMutex();
    ESP_GOTO_ON_FALSE(cdc_dev->ctrl_mux, ESP_ERR_NO_MEM, err, TAG,);

    // 3. Setup IN data transfer (if it is required (in_buf_len > 0))
    if (in_buf_len != 0) {
        ESP_GOTO_ON_ERROR(
            usb_host_transfer_alloc(in_buf_len, 0, &cdc_dev->data.in_xfer),
            err, TAG,
        );
        assert(cdc_dev->data.in_xfer);
        cdc_dev->data.in_xfer->callback = in_xfer_cb;
        cdc_dev->data.in_xfer->num_bytes = in_buf_len;
        cdc_dev->data.in_xfer->bEndpointAddress = in_ep_desc->bEndpointAddress;
        cdc_dev->data.in_xfer->device_handle = cdc_dev->dev_hdl;
        cdc_dev->data.in_xfer->context = cdc_dev;
        cdc_dev->data.in_mps = USB_EP_DESC_GET_MPS(in_ep_desc);
        cdc_dev->data.in_data_buffer_base = cdc_dev->data.in_xfer->data_buffer;
    }

    // 4. Setup OUT bulk transfer (if it is required (out_buf_len > 0))
    if (out_buf_len != 0) {
        ESP_GOTO_ON_ERROR(
            usb_host_transfer_alloc(out_buf_len, 0, &cdc_dev->data.out_xfer),
            err, TAG,
        );
        assert(cdc_dev->data.out_xfer);
        cdc_dev->data.out_xfer->device_handle = cdc_dev->dev_hdl;
        cdc_dev->data.out_xfer->context = xSemaphoreCreateBinary();
        ESP_GOTO_ON_FALSE(cdc_dev->data.out_xfer->context, ESP_ERR_NO_MEM, err, TAG,);
        cdc_dev->data.out_mux = xSemaphoreCreateMutex();
        ESP_GOTO_ON_FALSE(cdc_dev->data.out_mux, ESP_ERR_NO_MEM, err, TAG,);
        cdc_dev->data.out_xfer->bEndpointAddress = out_ep_desc->bEndpointAddress;
        cdc_dev->data.out_xfer->callback = out_xfer_cb;
    }
    return ESP_OK;

err:
    cdc_acm_transfers_free(cdc_dev);
    return ret;
}

esp_err_t cdc_acm_host_open(uint16_t vid, uint16_t pid, uint8_t interface_idx, const cdc_acm_host_device_config_t *dev_config, cdc_acm_dev_hdl_t *cdc_hdl_ret)
{
    esp_err_t ret;
    CDC_ACM_CHECK(p_cdc_acm_obj, ESP_ERR_INVALID_STATE);
    CDC_ACM_CHECK(dev_config, ESP_ERR_INVALID_ARG);
    CDC_ACM_CHECK(cdc_hdl_ret, ESP_ERR_INVALID_ARG);

    xSemaphoreTake(p_cdc_acm_obj->open_close_mutex, portMAX_DELAY);
    // Find underlying USB device
    cdc_dev_t *cdc_dev;
    ret =  cdc_acm_find_and_open_usb_device(vid, pid, dev_config->connection_timeout_ms, &cdc_dev);
    if (ESP_OK != ret) {
        goto exit;
    }

    // Get Device and Configuration descriptors
    const usb_config_desc_t *config_desc;
    const usb_device_desc_t *device_desc;
    ESP_ERROR_CHECK(usb_host_get_device_descriptor(cdc_dev->dev_hdl, &device_desc));
    ESP_ERROR_CHECK(usb_host_get_active_config_descriptor(cdc_dev->dev_hdl, &config_desc));

    // Parse the required interface descriptor
    // 解析接口描述符 判断是否是CDC设备，并获取端点信息
    cdc_parsed_info_t cdc_info;
    ESP_GOTO_ON_ERROR(
        cdc_parse_interface_descriptor(device_desc, config_desc, interface_idx, &cdc_info),
        err, TAG, "Could not open required interface as CDC");

    // Save all members of cdc_dev
    // 将cdc_parse_interface_descriptor得到的成员信息保存到cdc_dev中
    cdc_dev->data.intf_desc = cdc_info.data_intf;
    cdc_dev->data_protocol = (cdc_data_protocol_t)cdc_dev->data.intf_desc->bInterfaceProtocol;
    cdc_dev->notif.intf_desc = cdc_info.notif_intf;
    if (cdc_info.notif_intf) {
        cdc_dev->comm_protocol = (cdc_comm_protocol_t)cdc_dev->notif.intf_desc->bInterfaceProtocol;
    }
    cdc_dev->cdc_func_desc = cdc_info.func;
    cdc_dev->cdc_func_desc_cnt = cdc_info.func_cnt;

    // For CDC compliant devices, this driver provides default implementation of CDC-ACM specific functions.
    // CDC默认接口实现（ 一般未被调用 ）
    if (cdc_dev->cdc_func_desc_cnt > 1) {
        cdc_dev->intf_func.line_coding_get = acm_compliant_line_coding_get;
        cdc_dev->intf_func.line_coding_set = acm_compliant_line_coding_set;
        cdc_dev->intf_func.set_control_line_state = acm_compliant_set_control_line_state;
        cdc_dev->intf_func.send_break = acm_compliant_send_break;
    }

    // The following line is here for backward compatibility with v1.0.*
    // where fixed size of IN buffer (equal to IN Maximum Packet Size) was used
    // 存在接收回调函数、但未设置接收缓冲区大小时，使用端点最大包大小作为接收缓冲区大小
    const size_t in_buf_size = (dev_config->data_cb && (dev_config->in_buffer_size == 0)) ? USB_EP_DESC_GET_MPS(cdc_info.in_ep) : dev_config->in_buffer_size;

    // Allocate USB transfers, claim CDC interfaces and return CDC-ACM handle
    ESP_GOTO_ON_ERROR(
        cdc_acm_transfers_allocate(cdc_dev, cdc_info.notif_ep, cdc_info.in_ep, in_buf_size, cdc_info.out_ep, dev_config->out_buffer_size),
        err, TAG,);
    ESP_GOTO_ON_ERROR(cdc_acm_start(cdc_dev, dev_config->event_cb, dev_config->data_cb, dev_config->user_arg), err, TAG,);
    *cdc_hdl_ret = (cdc_acm_dev_hdl_t)cdc_dev;
    xSemaphoreGive(p_cdc_acm_obj->open_close_mutex);
    return ESP_OK;

err:
    cdc_acm_device_remove(cdc_dev);
exit:
    xSemaphoreGive(p_cdc_acm_obj->open_close_mutex);
    *cdc_hdl_ret = NULL;
    return ret;
}
// 卸载cdc设备
esp_err_t cdc_acm_host_close(cdc_acm_dev_hdl_t cdc_hdl)
{
    CDC_ACM_CHECK(p_cdc_acm_obj, ESP_ERR_INVALID_STATE);
    CDC_ACM_CHECK(cdc_hdl, ESP_ERR_INVALID_ARG);

    xSemaphoreTake(p_cdc_acm_obj->open_close_mutex, portMAX_DELAY);

    // Make sure that the device is in the devices list (that it is not already closed)
    cdc_dev_t *cdc_dev;
    bool device_found = false;
    CDC_ACM_ENTER_CRITICAL();
    SLIST_FOREACH(cdc_dev, &p_cdc_acm_obj->cdc_devices_list, list_entry) {
        if (cdc_dev == (cdc_dev_t *)cdc_hdl) {
            device_found = true;
            break;
        }
    }

    // Device was not found in the cdc_devices_list; it was already closed, return OK
    if (!device_found) {
        CDC_ACM_EXIT_CRITICAL();
        xSemaphoreGive(p_cdc_acm_obj->open_close_mutex);
        return ESP_OK;
    }

    // No user callbacks from this point
    cdc_dev->notif.cb = NULL;
    cdc_dev->data.in_cb = NULL;
    CDC_ACM_EXIT_CRITICAL();

    // Cancel polling of BULK IN and INTERRUPT IN
    if (cdc_dev->data.in_xfer) {
        ESP_ERROR_CHECK(cdc_acm_reset_transfer_endpoint(cdc_dev->dev_hdl, cdc_dev->data.in_xfer));
    }
    if (cdc_dev->notif.xfer != NULL) {
        ESP_ERROR_CHECK(cdc_acm_reset_transfer_endpoint(cdc_dev->dev_hdl, cdc_dev->notif.xfer));
    }

    // Release all interfaces
    ESP_ERROR_CHECK(usb_host_interface_release(p_cdc_acm_obj->cdc_acm_client_hdl, cdc_dev->dev_hdl, cdc_dev->data.intf_desc->bInterfaceNumber));
    if ((cdc_dev->notif.intf_desc != NULL) && (cdc_dev->notif.intf_desc != cdc_dev->data.intf_desc)) {
        ESP_ERROR_CHECK(usb_host_interface_release(p_cdc_acm_obj->cdc_acm_client_hdl, cdc_dev->dev_hdl, cdc_dev->notif.intf_desc->bInterfaceNumber));
    }

    CDC_ACM_ENTER_CRITICAL();
    SLIST_REMOVE(&p_cdc_acm_obj->cdc_devices_list, cdc_dev, cdc_dev_s, list_entry);
    CDC_ACM_EXIT_CRITICAL();

    cdc_acm_device_remove(cdc_dev);
    xSemaphoreGive(p_cdc_acm_obj->open_close_mutex);
    return ESP_OK;
}

void cdc_acm_host_desc_print(cdc_acm_dev_hdl_t cdc_hdl)
{
    assert(cdc_hdl);
    cdc_dev_t *cdc_dev = (cdc_dev_t *)cdc_hdl;

    const usb_device_desc_t *device_desc;
    const usb_config_desc_t *config_desc;
    ESP_ERROR_CHECK_WITHOUT_ABORT(usb_host_get_device_descriptor(cdc_dev->dev_hdl, &device_desc));
    ESP_ERROR_CHECK_WITHOUT_ABORT(usb_host_get_active_config_descriptor(cdc_dev->dev_hdl, &config_desc));
    usb_print_device_descriptor(device_desc);
    usb_print_config_descriptor(config_desc, cdc_print_desc);
}

/**
 * @brief Check finished transfer status
 *
 * Return to on transfer completed OK.
 * Cancel the transfer and issue user's callback in case of an error.
 *
 * @param[in] transfer Transfer to be checked
 * @return true Transfer completed
 * @return false Transfer NOT completed
 */
static bool cdc_acm_is_transfer_completed(usb_transfer_t *transfer)
{
    cdc_dev_t *cdc_dev = (cdc_dev_t *)transfer->context;
    bool completed = false;

    switch (transfer->status) {
    case USB_TRANSFER_STATUS_COMPLETED:
        completed = true;
        break;
    case USB_TRANSFER_STATUS_NO_DEVICE: // User is notified about device disconnection from usb_event_cb
    case USB_TRANSFER_STATUS_CANCELED:
        break;
    case USB_TRANSFER_STATUS_ERROR:
    case USB_TRANSFER_STATUS_TIMED_OUT:
    case USB_TRANSFER_STATUS_STALL:
    case USB_TRANSFER_STATUS_OVERFLOW:
    case USB_TRANSFER_STATUS_SKIPPED:
    default:
        // Transfer was not completed or cancelled by user. Inform user about this
        if (cdc_dev->notif.cb) {
            const cdc_acm_host_dev_event_data_t error_event = {
                .type = CDC_ACM_HOST_ERROR,
                .data.error = (int) transfer->status
            };
            cdc_dev->notif.cb(&error_event, cdc_dev->cb_arg);
        }
    }
    return completed;
}

static void in_xfer_cb(usb_transfer_t *transfer)
{
    ESP_LOGD(TAG, "in xfer cb");
    cdc_dev_t *cdc_dev = (cdc_dev_t *)transfer->context;
    // 确定传输完成
    if (!cdc_acm_is_transfer_completed(transfer)) {
        return;
    }
    // 如果数据接收回调函数不为空
    if (cdc_dev->data.in_cb) {
        // 调用回调函数，将数据写入
        const bool data_processed = cdc_dev->data.in_cb(transfer->data_buffer, transfer->actual_num_bytes, cdc_dev->cb_arg);

        // Information for developers:
        // In order to save RAM and CPU time, the application can indicate that the received data was not processed and that the application expects more data.
        // In this case, the next received data must be appended to the existing buffer.
        // Since the data_buffer in usb_transfer_t is a constant pointer, we must cast away to const qualifier.
        // 如果返回失败，表示数据未被处理，将数据写入缓冲区
        if (!data_processed) {
#if !SOC_CACHE_INTERNAL_MEM_VIA_L1CACHE
            // In case the received data was not processed, the next RX data must be appended to current buffer
            uint8_t **ptr = (uint8_t **)(&(transfer->data_buffer));
            *ptr += transfer->actual_num_bytes;

            // Calculate remaining space in the buffer. Attention: pointer arithmetic!
            size_t space_left = transfer->data_buffer_size - (transfer->data_buffer - cdc_dev->data.in_data_buffer_base);
            uint16_t mps = cdc_dev->data.in_mps;
            transfer->num_bytes = (space_left / mps) * mps; // Round down to MPS for next transfer
            // 输入缓冲区已经满
            if (transfer->num_bytes == 0) {
                // The IN buffer cannot accept more data, inform the user and reset the buffer
                ESP_LOGW(TAG, "IN buffer overflow");
                cdc_dev->serial_state.bOverRun = true;
                if (cdc_dev->notif.cb) {
                    const cdc_acm_host_dev_event_data_t serial_state_event = {
                        .type = CDC_ACM_HOST_SERIAL_STATE,
                        .data.serial_state = cdc_dev->serial_state
                    };
                    cdc_dev->notif.cb(&serial_state_event, cdc_dev->cb_arg);
                }

                cdc_acm_reset_in_transfer(cdc_dev);
                cdc_dev->serial_state.bOverRun = false;
            }
#else
            // For targets that must sync internal memory through L1CACHE, we cannot change the data_buffer
            // because it would lead to unaligned cache sync, which is not allowed
            ESP_LOGW(TAG, "RX buffer append is not yet supported on ESP32-P4!");
#endif
        } else {
            // 告诉驱动程序重置接收缓冲区
            cdc_acm_reset_in_transfer(cdc_dev);
        }
    }

    ESP_LOGD(TAG, "Submitting poll for BULK IN transfer");
    usb_host_transfer_submit(cdc_dev->data.in_xfer);
}

static void notif_xfer_cb(usb_transfer_t *transfer)
{
    ESP_LOGD(TAG, "notif xfer cb");
    cdc_dev_t *cdc_dev = (cdc_dev_t *)transfer->context;

    if (cdc_acm_is_transfer_completed(transfer)) {
        cdc_notification_t *notif = (cdc_notification_t *)transfer->data_buffer;
        switch (notif->bNotificationCode) {
        case USB_CDC_NOTIF_NETWORK_CONNECTION: { // 通常用于网络连接状态的通知
            if (cdc_dev->notif.cb) {
                const cdc_acm_host_dev_event_data_t net_conn_event = {
                    .type = CDC_ACM_HOST_NETWORK_CONNECTION,
                    .data.network_connected = (bool) notif->wValue
                };
                cdc_dev->notif.cb(&net_conn_event, cdc_dev->cb_arg);
            }
            break;
        }
        case USB_CDC_NOTIF_SERIAL_STATE: {  // 串口状态通知 通常用于告知串口已断开
            cdc_dev->serial_state.val = *((uint16_t *)notif->Data);
            if (cdc_dev->notif.cb) {
                const cdc_acm_host_dev_event_data_t serial_state_event = {
                    .type = CDC_ACM_HOST_SERIAL_STATE,
                    .data.serial_state = cdc_dev->serial_state
                };
                cdc_dev->notif.cb(&serial_state_event, cdc_dev->cb_arg);
            }
            break;
        }
        case USB_CDC_NOTIF_RESPONSE_AVAILABLE: // Encapsulated commands not implemented - fallthrough
        default:
            ESP_LOGW(TAG, "Unsupported notification type 0x%02X", notif->bNotificationCode);
            ESP_LOG_BUFFER_HEX(TAG, transfer->data_buffer, transfer->actual_num_bytes);
            break;
        }

        // Start polling for new data again
        ESP_LOGD(TAG, "Submitting poll for INTR IN transfer");
        usb_host_transfer_submit(cdc_dev->notif.xfer);
    }
}

static void out_xfer_cb(usb_transfer_t *transfer)
{
    ESP_LOGD(TAG, "out/ctrl xfer cb");
    assert(transfer->context);
    xSemaphoreGive((SemaphoreHandle_t)transfer->context);
}

static void usb_event_cb(const usb_host_client_event_msg_t *event_msg, void *arg)
{
    switch (event_msg->event) {
    case USB_HOST_CLIENT_EVENT_NEW_DEV:
        // Guard p_cdc_acm_obj->new_dev_cb from concurrent access
        ESP_LOGD(TAG, "New device connected");
        CDC_ACM_ENTER_CRITICAL();
        cdc_acm_new_dev_callback_t _new_dev_cb = p_cdc_acm_obj->new_dev_cb;
        CDC_ACM_EXIT_CRITICAL();
        // if (_new_dev_cb) {
        //     usb_device_handle_t new_dev;
        //     if (usb_host_device_open(p_cdc_acm_obj->cdc_acm_client_hdl, event_msg->new_dev.address, &new_dev) != ESP_OK) {
        //         break;
        //     }
        //     assert(new_dev);
        //     _new_dev_cb(new_dev);
        //     usb_host_device_close(p_cdc_acm_obj->cdc_acm_client_hdl, new_dev);
        // }
        // 新增适配其他USB设备，会开启设备，并检查其ID是否与需要的一致
        if (_new_dev_cb)
        {
            usb_device_handle_t new_dev;
            if (usb_host_device_open(p_cdc_acm_obj->cdc_acm_client_hdl, event_msg->new_dev.address, &new_dev) != ESP_OK) {
                break;
            }
            // 获取打开的USB设备信息
            const usb_device_desc_t *device_desc;
            ESP_ERROR_CHECK(usb_host_get_device_descriptor(new_dev, &device_desc));

            uint8_t usb_device_list_cont = sizeof(g_compatiable_usb_device_list) / sizeof(usb_device_id_t);
            uint8_t i_save = 255;
            for(int i = 0; i < usb_device_list_cont; i ++)
            {
                if ((g_compatiable_usb_device_list[i].vendor_id == device_desc->idVendor) &&
                        (g_compatiable_usb_device_list[i].product_id == device_desc->idProduct)) {
                    // 找到匹配的设备，进行处理
                    compatible_usb_device.device_id.type = g_compatiable_usb_device_list[i].type;
                    compatible_usb_device.device_id.vendor_id = g_compatiable_usb_device_list[i].vendor_id;
                    compatible_usb_device.device_id.product_id = g_compatiable_usb_device_list[i].product_id;
                    i_save = i;
                    break;
                }
            }
            usb_host_device_close(p_cdc_acm_obj->cdc_acm_client_hdl, new_dev);
            if(i_save < 255 )
            {
                if(compatible_usb_device.device_id.type == USB_DEVICE_TYPE_CDC) {
                    const cdc_host_event_t disconn_event = {
                        .event = CDC_DEVICE_CONNECTED,
                        .type = (uint8_t)g_compatiable_usb_device_list[i_save].type,
                        .vendor_id = (uint32_t)g_compatiable_usb_device_list[i_save].vendor_id,
                        .product_id = (uint32_t)g_compatiable_usb_device_list[i_save].product_id
                    };
                    _new_dev_cb(disconn_event,NULL);
                } else if(compatible_usb_device.device_id.type == USB_DEVICE_TYPE_DFU){
                    const cdc_host_event_t disconn_event = {
                        .event = DFU_DEVICE_CONNECTED,
                        .type = (uint8_t)g_compatiable_usb_device_list[i_save].type,
                        .vendor_id = (uint32_t)g_compatiable_usb_device_list[i_save].vendor_id,
                        .product_id = (uint32_t)g_compatiable_usb_device_list[i_save].product_id
                    };
                    _new_dev_cb(disconn_event,NULL);
                    // // DFU测试
                    // dfu_ctx_t ctx = {
                    //     .client = p_cdc_acm_obj->cdc_acm_client_hdl,
                    //     .dev    = event_msg->dev_gone.dev_hdl,
                    //     .intf   = 0,
                    //     .alt    = 0,
                    //     .wTransferSize = 1024,  // 或解析 DFU 描述符获取
                    // };
                    // // 认领接口
                    // ESP_ERROR_CHECK(usb_host_interface_claim(ctx.client, ctx.dev, ctx.intf, ctx.alt));
                    // // 清状态，然后全擦
                    // ESP_ERROR_CHECK(dfu_clear_status(&ctx));
                    // ESP_ERROR_CHECK(dfu_mass_erase(&ctx));
                    // // Manifest：可视需要发送 0 长度 DNLOAD 或直接等待重启
                    // ESP_ERROR_CHECK(dfu_ctrl(&ctx, DFU_RT_DNLOAD, DFU_DNLOAD, 1, ctx.intf, 0, NULL, 1000));
                    // ESP_LOGI(TAG, "Erase + manifest done, device will reset/re-enum");
                }  
            }
        }

        break;
    case USB_HOST_CLIENT_EVENT_DEV_GONE: {
        ESP_LOGI(TAG, "Device suddenly disconnected");
        // Find CDC pseudo-devices associated with this USB device and close them

        // 兼容其他USB设备 发送断开连接
        CDC_ACM_ENTER_CRITICAL();
        cdc_acm_new_dev_callback_t _new_dev_cb = p_cdc_acm_obj->new_dev_cb;
        CDC_ACM_EXIT_CRITICAL();
        union 
        {
            cdc_acm_host_dev_event_data_t disconn_event;
        }cdc_acm_host;
        // 判断是否有回调函数，如果有，当断开时进行处理
        if(_new_dev_cb)
        {
            uint8_t event = 0;
            switch (compatible_usb_device.device_id.type)
            {
                case USB_DEVICE_TYPE_CDC: // CDC设备断开处理
                    {
                        event = CDC_DEVICE_DISCONNECTED;
                        cdc_dev_t *cdc_dev;
                        cdc_dev_t *tcdc_dev;
                        // We are using 'SAFE' version of 'SLIST_FOREACH' which enables user to close the disconnected device in the callback
                        SLIST_FOREACH_SAFE(cdc_dev, &p_cdc_acm_obj->cdc_devices_list, list_entry, tcdc_dev) {
                            if (cdc_dev->dev_hdl == event_msg->dev_gone.dev_hdl && cdc_dev->notif.cb) {
                                // The suddenly disconnected device was opened by this driver: inform user about this
                                cdc_acm_host.disconn_event.type = CDC_ACM_HOST_DEVICE_DISCONNECTED;
                                cdc_acm_host.disconn_event.data.cdc_hdl = (cdc_acm_dev_hdl_t) cdc_dev;
                            }
                        }
                    }
                    break;
                case USB_DEVICE_TYPE_DFU:   // DFU设备断开处理
                    {
                        event = DFU_DEVICE_DISCONNECTED;
                        cdc_dev_t *cdc_dev;
                        cdc_dev_t *tcdc_dev;
                        SLIST_FOREACH_SAFE(cdc_dev, &p_cdc_acm_obj->cdc_devices_list, list_entry, tcdc_dev) {
                            if (cdc_dev->dev_hdl == event_msg->dev_gone.dev_hdl && cdc_dev->notif.cb) {
                                // The suddenly disconnected device was opened by this driver: inform user about this
                                cdc_acm_host.disconn_event.type = DFU_HOST_DEVICE_DISCONNECTED; 
                                cdc_acm_host.disconn_event.data.cdc_hdl = (cdc_acm_dev_hdl_t) cdc_dev;
                            }
                        }
                    }
                    break;
                default:
                    break;
            }
            if(event)
            {
                const cdc_host_event_t disconn_event = {
                    .event = event,
                };
                _new_dev_cb(disconn_event,&cdc_acm_host);
            }
        }
        break;
    }
    default:
        assert(false);
        break;
    }
}

esp_err_t cdc_acm_host_data_tx_blocking(cdc_acm_dev_hdl_t cdc_hdl, const uint8_t *data, size_t data_len, uint32_t timeout_ms)
{
    esp_err_t ret;
    CDC_ACM_CHECK(cdc_hdl, ESP_ERR_INVALID_ARG);
    cdc_dev_t *cdc_dev = (cdc_dev_t *)cdc_hdl;
    CDC_ACM_CHECK(data && (data_len > 0), ESP_ERR_INVALID_ARG);
    CDC_ACM_CHECK(cdc_dev->data.out_xfer, ESP_ERR_NOT_SUPPORTED); // Device was opened as read-only.
    CDC_ACM_CHECK(data_len <= cdc_dev->data.out_xfer->data_buffer_size, ESP_ERR_INVALID_SIZE);

    // Take OUT mutex and fill the OUT transfer
    // 等待获取发送互斥锁
    BaseType_t taken = xSemaphoreTake(cdc_dev->data.out_mux, pdMS_TO_TICKS(timeout_ms));
    if (taken != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    ESP_LOGD(TAG, "Submitting BULK OUT transfer");
    SemaphoreHandle_t transfer_finished_semaphore = (SemaphoreHandle_t)cdc_dev->data.out_xfer->context;
    xSemaphoreTake(transfer_finished_semaphore, 0); // Make sure the semaphore is taken before we submit new transfer
    // 将数据发送出去
    memcpy(cdc_dev->data.out_xfer->data_buffer, data, data_len);
    cdc_dev->data.out_xfer->num_bytes = data_len;
    cdc_dev->data.out_xfer->timeout_ms = timeout_ms;
    ESP_GOTO_ON_ERROR(usb_host_transfer_submit(cdc_dev->data.out_xfer), unblock, TAG,);

    // Wait for OUT transfer completion
    // 等待数据发送完成
    taken = xSemaphoreTake(transfer_finished_semaphore, pdMS_TO_TICKS(timeout_ms));
    if (!taken) {
        cdc_acm_reset_transfer_endpoint(cdc_dev->dev_hdl, cdc_dev->data.out_xfer); // Resetting the endpoint will cause all in-progress transfers to complete
        ESP_LOGW(TAG, "TX transfer timeout");
        ret = ESP_ERR_TIMEOUT;
        goto unblock;
    }

    ESP_GOTO_ON_FALSE(cdc_dev->data.out_xfer->status == USB_TRANSFER_STATUS_COMPLETED, ESP_ERR_INVALID_RESPONSE, unblock, TAG, "Bulk OUT transfer error");
    ESP_GOTO_ON_FALSE(cdc_dev->data.out_xfer->actual_num_bytes == data_len, ESP_ERR_INVALID_RESPONSE, unblock, TAG, "Incorrect number of bytes transferred");
    ret = ESP_OK;

unblock:
    xSemaphoreGive(cdc_dev->data.out_mux);
    return ret;
}

esp_err_t cdc_acm_host_send_custom_request(cdc_acm_dev_hdl_t cdc_hdl, uint8_t bmRequestType, uint8_t bRequest, uint16_t wValue, uint16_t wIndex, uint16_t wLength, uint8_t *data)
{
    CDC_ACM_CHECK(cdc_hdl, ESP_ERR_INVALID_ARG);
    cdc_dev_t *cdc_dev = (cdc_dev_t *)cdc_hdl;
    if (wLength > 0) {
        CDC_ACM_CHECK(data, ESP_ERR_INVALID_ARG);
    }
    CDC_ACM_CHECK(cdc_dev->ctrl_transfer->data_buffer_size >= wLength, ESP_ERR_INVALID_SIZE);

    esp_err_t ret;

    // Take Mutex and fill the CTRL request
    BaseType_t taken = xSemaphoreTake(cdc_dev->ctrl_mux, pdMS_TO_TICKS(CDC_ACM_CTRL_TIMEOUT_MS));
    if (!taken) {
        return ESP_ERR_TIMEOUT;
    }
    usb_setup_packet_t *req = (usb_setup_packet_t *)(cdc_dev->ctrl_transfer->data_buffer);
    uint8_t *start_of_data = (uint8_t *)req + sizeof(usb_setup_packet_t);
    req->bmRequestType = bmRequestType;
    req->bRequest = bRequest;
    req->wValue = wValue;
    req->wIndex = wIndex;
    req->wLength = wLength;

    // For IN transfers we must transfer data ownership to CDC driver
    const bool in_transfer = bmRequestType & USB_BM_REQUEST_TYPE_DIR_IN;
    if (!in_transfer) {
        memcpy(start_of_data, data, wLength);
    }

    cdc_dev->ctrl_transfer->num_bytes = wLength + sizeof(usb_setup_packet_t);
    ESP_GOTO_ON_ERROR(
        usb_host_transfer_submit_control(p_cdc_acm_obj->cdc_acm_client_hdl, cdc_dev->ctrl_transfer),
        unblock, TAG, "CTRL transfer failed");

    taken = xSemaphoreTake((SemaphoreHandle_t)cdc_dev->ctrl_transfer->context, pdMS_TO_TICKS(CDC_ACM_CTRL_TIMEOUT_MS));
    if (!taken) {
        // Transfer was not finished, error in USB LIB. Reset the endpoint
        cdc_acm_reset_transfer_endpoint(cdc_dev->dev_hdl, cdc_dev->ctrl_transfer);
        ret = ESP_ERR_TIMEOUT;
        goto unblock;
    }

    ESP_GOTO_ON_FALSE(cdc_dev->ctrl_transfer->status == USB_TRANSFER_STATUS_COMPLETED, ESP_ERR_INVALID_RESPONSE, unblock, TAG, "Control transfer error");
    ESP_GOTO_ON_FALSE(cdc_dev->ctrl_transfer->actual_num_bytes == cdc_dev->ctrl_transfer->num_bytes, ESP_ERR_INVALID_RESPONSE, unblock, TAG, "Incorrect number of bytes transferred");

    // For OUT transfers, we must transfer data ownership to user
    if (in_transfer) {
        memcpy(data, start_of_data, wLength);
    }
    ret = ESP_OK;

unblock:
    xSemaphoreGive(cdc_dev->ctrl_mux);
    return ret;
}

esp_err_t cdc_acm_host_protocols_get(cdc_acm_dev_hdl_t cdc_hdl, cdc_comm_protocol_t *comm, cdc_data_protocol_t *data)
{
    CDC_ACM_CHECK(cdc_hdl, ESP_ERR_INVALID_ARG);
    cdc_dev_t *cdc_dev = (cdc_dev_t *)cdc_hdl;

    if (comm != NULL) {
        *comm = cdc_dev->comm_protocol;
    }
    if (data != NULL) {
        *data = cdc_dev->data_protocol;
    }
    return ESP_OK;
}

esp_err_t cdc_acm_host_cdc_desc_get(cdc_acm_dev_hdl_t cdc_hdl, cdc_desc_subtype_t desc_type, const usb_standard_desc_t **desc_out)
{
    CDC_ACM_CHECK(cdc_hdl, ESP_ERR_INVALID_ARG);
    CDC_ACM_CHECK(desc_type < USB_CDC_DESC_SUBTYPE_MAX, ESP_ERR_INVALID_ARG);
    cdc_dev_t *cdc_dev = (cdc_dev_t *)cdc_hdl;
    esp_err_t ret = ESP_ERR_NOT_FOUND;
    *desc_out = NULL;

    for (int i = 0; i < cdc_dev->cdc_func_desc_cnt; i++) {
        const cdc_header_desc_t *_desc = (const cdc_header_desc_t *)((*(cdc_dev->cdc_func_desc))[i]);
        if (_desc->bDescriptorSubtype == desc_type) {
            ret = ESP_OK;
            *desc_out = (const usb_standard_desc_t *)_desc;
            break;
        }
    }
    return ret;
}

/********************************DFU************************************/
static void print_dfu_fun_desc(const dfu_function_des_t *dfu_desc)
{
    printf("\t*** DFU Functional Descriptor ***\n");
    printf("\tbLength %d\n", dfu_desc->bLength);
    printf("\tbDescriptorType %d\n", dfu_desc->bDescriptorType);
    printf("\tbmAttributes 0x%x\n", dfu_desc->bmAttributes);
    printf("\twDetachTimeOut %dms\n", dfu_desc->wDetachTimeout);
    printf("\twTransferSize %d bytes\n", dfu_desc->wTransferSize);
    printf("\tbcdDFUVersion %d.%d0\n", ((dfu_desc->bcdDFUVersion >> 8) & 0xF), ((dfu_desc->bcdDFUVersion >> 4) & 0xF));
}
void dfu_print_desc(const usb_standard_desc_t *_desc)
{
    switch(_desc->bDescriptorType)
    {
        case DFU_FUNCTION_DESC:
            print_dfu_fun_desc((const dfu_function_des_t *)_desc);
            break;
        default :
            printf("Unknown descriptor type: 0x%02X\n", _desc->bDescriptorType);
            break;;
    }
}
void dfu_host_desc_print(cdc_acm_dev_hdl_t cdc_hdl)
{
    assert(cdc_hdl);
    cdc_dev_t *cdc_dev = (cdc_dev_t *)cdc_hdl;

    const usb_device_desc_t *device_desc;
    const usb_config_desc_t *config_desc;
    ESP_ERROR_CHECK_WITHOUT_ABORT(usb_host_get_device_descriptor(cdc_dev->dev_hdl, &device_desc));
    ESP_ERROR_CHECK_WITHOUT_ABORT(usb_host_get_active_config_descriptor(cdc_dev->dev_hdl, &config_desc));
    usb_print_device_descriptor(device_desc);
    usb_print_config_descriptor(config_desc, dfu_print_desc);
}

static esp_err_t dfu_transfers_allocate(cdc_dev_t *cdc_dev, const usb_ep_desc_t *notif_ep_desc, const usb_ep_desc_t *in_ep_desc, size_t in_buf_len, const usb_ep_desc_t *out_ep_desc, size_t out_buf_len)
{
    // assert(in_ep_desc);
    // assert(out_ep_desc);
    esp_err_t ret;

    // 1. Setup notification transfer if it is supported
    // 分配通知传输对象，大小，主要是接收通知
    // if (notif_ep_desc) {
    //     ESP_GOTO_ON_ERROR(
    //         usb_host_transfer_alloc(1024 + sizeof(usb_setup_packet_t), 0, &cdc_dev->notif.xfer),
    //         err, TAG,);
    //     cdc_dev->notif.xfer->device_handle = cdc_dev->dev_hdl;
    //     cdc_dev->notif.xfer->bEndpointAddress = notif_ep_desc->bEndpointAddress;
    //     cdc_dev->notif.xfer->callback = notif_xfer_cb;
    //     cdc_dev->notif.xfer->context = cdc_dev;
    //     cdc_dev->notif.xfer->num_bytes = USB_EP_DESC_GET_MPS(notif_ep_desc);
    // }

    // 2. Setup control transfer 
    // 分配控制传输对象 
    ESP_GOTO_ON_ERROR(
        usb_host_transfer_alloc(cdc_dev->data.dfu_msg.fun_des.wTransferSize + sizeof(usb_setup_packet_t), 0, &cdc_dev->ctrl_transfer),
        err, TAG,);
    cdc_dev->ctrl_transfer->timeout_ms = 1000;
    cdc_dev->ctrl_transfer->bEndpointAddress = 0;
    cdc_dev->ctrl_transfer->device_handle = cdc_dev->dev_hdl;
    cdc_dev->ctrl_transfer->callback = out_xfer_cb;
    cdc_dev->ctrl_transfer->context = xSemaphoreCreateBinary();
    ESP_GOTO_ON_FALSE(cdc_dev->ctrl_transfer->context, ESP_ERR_NO_MEM, err, TAG,);
    cdc_dev->ctrl_mux = xSemaphoreCreateMutex();
    ESP_GOTO_ON_FALSE(cdc_dev->ctrl_mux, ESP_ERR_NO_MEM, err, TAG,);
    // DFU不需要批量传输通道
    // // 3. Setup IN data transfer (if it is required (in_buf_len > 0))
    // if (in_buf_len != 0) {
    //     ESP_GOTO_ON_ERROR(
    //         usb_host_transfer_alloc(in_buf_len, 0, &cdc_dev->data.in_xfer),
    //         err, TAG,
    //     );
    //     assert(cdc_dev->data.in_xfer);
    //     cdc_dev->data.in_xfer->callback = in_xfer_cb;
    //     cdc_dev->data.in_xfer->num_bytes = in_buf_len;
    //     cdc_dev->data.in_xfer->bEndpointAddress = in_ep_desc->bEndpointAddress;
    //     cdc_dev->data.in_xfer->device_handle = cdc_dev->dev_hdl;
    //     cdc_dev->data.in_xfer->context = cdc_dev;
    //     cdc_dev->data.in_mps = USB_EP_DESC_GET_MPS(in_ep_desc);
    //     cdc_dev->data.in_data_buffer_base = cdc_dev->data.in_xfer->data_buffer;
    // }

    // // 4. Setup OUT bulk transfer (if it is required (out_buf_len > 0))
    // if (out_buf_len != 0) {
    //     ESP_GOTO_ON_ERROR(
    //         usb_host_transfer_alloc(out_buf_len, 0, &cdc_dev->data.out_xfer),
    //         err, TAG,
    //     );
    //     assert(cdc_dev->data.out_xfer);
    //     cdc_dev->data.out_xfer->device_handle = cdc_dev->dev_hdl;
    //     cdc_dev->data.out_xfer->context = xSemaphoreCreateBinary();
    //     ESP_GOTO_ON_FALSE(cdc_dev->data.out_xfer->context, ESP_ERR_NO_MEM, err, TAG,);
    //     cdc_dev->data.out_mux = xSemaphoreCreateMutex();
    //     ESP_GOTO_ON_FALSE(cdc_dev->data.out_mux, ESP_ERR_NO_MEM, err, TAG,);
    //     cdc_dev->data.out_xfer->bEndpointAddress = out_ep_desc->bEndpointAddress;
    //     cdc_dev->data.out_xfer->callback = out_xfer_cb;
    // }
    return ESP_OK;

err:
    cdc_acm_transfers_free(cdc_dev);
    return ret;
}

static esp_err_t dfu_acm_start(cdc_dev_t *cdc_dev, cdc_acm_host_dev_callback_t event_cb, cdc_acm_data_callback_t in_cb, void *user_arg)
{
    esp_err_t ret = ESP_OK;
    assert(cdc_dev);

    CDC_ACM_ENTER_CRITICAL();
    cdc_dev->notif.cb = event_cb;
    cdc_dev->data.in_cb = in_cb;
    cdc_dev->cb_arg = user_arg;
    CDC_ACM_EXIT_CRITICAL();

    // Claim data interface and start polling its IN endpoint
    // 获取数据接口并开始轮询其IN端点
    // ESP_GOTO_ON_ERROR(
    //     usb_host_interface_claim(
    //         p_cdc_acm_obj->cdc_acm_client_hdl,
    //         cdc_dev->dev_hdl,
    //         cdc_dev->data.intf_desc->bInterfaceNumber,
    //         cdc_dev->data.intf_desc->bAlternateSetting),
    //     err, TAG, "Could not claim interface");
    // if (cdc_dev->data.in_xfer) {
    //     ESP_LOGD(TAG, "Submitting poll for BULK IN transfer");
    //     ESP_ERROR_CHECK(usb_host_transfer_submit(cdc_dev->data.in_xfer));
    // }

    // If notification are supported, claim its interface and start polling its IN endpoint
    // 如果支持通知接口，则声明该接口并开始轮询其IN端点
    // if (cdc_dev->notif.xfer) {
    //     if (cdc_dev->notif.intf_desc != cdc_dev->data.intf_desc) {
    //         ESP_GOTO_ON_ERROR(
    //             usb_host_interface_claim(
    //                 p_cdc_acm_obj->cdc_acm_client_hdl,
    //                 cdc_dev->dev_hdl,
    //                 cdc_dev->notif.intf_desc->bInterfaceNumber,
    //                 cdc_dev->notif.intf_desc->bAlternateSetting),
    //             err, TAG, "Could not claim interface");
    //     }
    //     ESP_LOGD(TAG, "Submitting poll for INTR IN transfer");
    //     ESP_ERROR_CHECK(usb_host_transfer_submit(cdc_dev->notif.xfer));
    // }

    // Everything OK, add the device into list and return
    CDC_ACM_ENTER_CRITICAL();
    SLIST_INSERT_HEAD(&p_cdc_acm_obj->cdc_devices_list, cdc_dev, list_entry);
    CDC_ACM_EXIT_CRITICAL();
    // printf("DFU device started successfully %p %p\r\n",p_cdc_acm_obj->cdc_devices_list.slh_first,cdc_dev);
    return ret;

// err:
//     if (cdc_dev->notif.xfer && (cdc_dev->notif.intf_desc != cdc_dev->data.intf_desc)) {
//         usb_host_interface_release(p_cdc_acm_obj->cdc_acm_client_hdl, cdc_dev->dev_hdl, cdc_dev->notif.intf_desc->bInterfaceNumber);
//     }
//     return ret;
}

esp_err_t dfu_host_open(uint16_t vid, uint16_t pid, uint8_t interface_idx, const cdc_acm_host_device_config_t *dev_config, cdc_acm_dev_hdl_t *cdc_hdl_ret)
{
    esp_err_t ret;
    CDC_ACM_CHECK(p_cdc_acm_obj, ESP_ERR_INVALID_STATE);
    CDC_ACM_CHECK(dev_config, ESP_ERR_INVALID_ARG);
    CDC_ACM_CHECK(cdc_hdl_ret, ESP_ERR_INVALID_ARG);

    xSemaphoreTake(p_cdc_acm_obj->open_close_mutex, portMAX_DELAY);
    // Find underlying USB device
    // 查找设备有需要连接的设备
    cdc_dev_t *cdc_dev;
    ret =  cdc_acm_find_and_open_usb_device(vid, pid, dev_config->connection_timeout_ms, &cdc_dev);
    if (ESP_OK != ret) {
        goto exit;
    }
    ESP_LOGI(TAG,"FIND DFU USB DEVICE VID: %04X PID: %04X succeed", vid, pid);
    // Get Device and Configuration descriptors
    const usb_config_desc_t *config_desc;
    const usb_device_desc_t *device_desc;
    // 获取设备描述符
    ESP_ERROR_CHECK(usb_host_get_device_descriptor(cdc_dev->dev_hdl, &device_desc));
    // 获取配置描述符
    ESP_ERROR_CHECK(usb_host_get_active_config_descriptor(cdc_dev->dev_hdl, &config_desc));
    
    // 保存功能描述符
    usb_config_descriptor(cdc_dev,config_desc);
    // // Parse the required interface descriptor
    // // 解析接口描述符 判断是否是CDC设备
    cdc_parsed_info_t cdc_info;
    ESP_GOTO_ON_ERROR(
        dfu_parse_interface_descriptor(device_desc, config_desc, interface_idx, &cdc_info),
        err, TAG, "Could not open required interface as CDC");

    // Save all members of cdc_dev
    // cdc_dev->data.intf_desc = cdc_info.data_intf;        // DFU没有数据接口
    // cdc_dev->data_protocol = (cdc_data_protocol_t)cdc_dev->data.intf_desc->bInterfaceProtocol;
    cdc_dev->notif.intf_desc = cdc_info.notif_intf;
    if (cdc_info.notif_intf) {
        cdc_dev->comm_protocol = (cdc_comm_protocol_t)cdc_dev->notif.intf_desc->bInterfaceProtocol;
    }
    cdc_dev->cdc_func_desc = cdc_info.func;
    cdc_dev->cdc_func_desc_cnt = cdc_info.func_cnt;

    // The following line is here for backward compatibility with v1.0.*
    // where fixed size of IN buffer (equal to IN Maximum Packet Size) was used
    const size_t in_buf_size = (dev_config->data_cb && (dev_config->in_buffer_size == 0)) ? USB_EP_DESC_GET_MPS(cdc_info.in_ep) : dev_config->in_buffer_size;

    // Allocate USB transfers, claim CDC interfaces and return CDC-ACM handle
    // 分配 USB 传输任务，获取 CDC 接口并返回 CDC-ACM 命柄
    ESP_GOTO_ON_ERROR(
        dfu_transfers_allocate(cdc_dev, cdc_info.notif_ep, cdc_info.in_ep, in_buf_size, cdc_info.out_ep, dev_config->out_buffer_size),
        err, TAG,);
    ESP_GOTO_ON_ERROR(dfu_acm_start(cdc_dev, dev_config->event_cb, dev_config->data_cb, dev_config->user_arg), err, TAG,);
    *cdc_hdl_ret = (cdc_acm_dev_hdl_t)cdc_dev;
    xSemaphoreGive(p_cdc_acm_obj->open_close_mutex);
    return ESP_OK;

err:
    cdc_acm_device_remove(cdc_dev);
exit:
    xSemaphoreGive(p_cdc_acm_obj->open_close_mutex);
    *cdc_hdl_ret = NULL;
    return ret;
}
// 卸载dfu设备
esp_err_t dfu_host_close(cdc_acm_dev_hdl_t cdc_hdl)
{
    CDC_ACM_CHECK(p_cdc_acm_obj, ESP_ERR_INVALID_STATE);
    CDC_ACM_CHECK(cdc_hdl, ESP_ERR_INVALID_ARG);

    xSemaphoreTake(p_cdc_acm_obj->open_close_mutex, portMAX_DELAY);
    // Make sure that the device is in the devices list (that it is not already closed)
    cdc_dev_t *cdc_dev;
    bool device_found = false;

    CDC_ACM_ENTER_CRITICAL();
    SLIST_FOREACH(cdc_dev, &p_cdc_acm_obj->cdc_devices_list, list_entry) {
        if (cdc_dev == (cdc_dev_t *)cdc_hdl) {
            device_found = true;
            break;
        }
    }
    
    // Device was not found in the cdc_devices_list; it was already closed, return OK
    if (!device_found) {
        CDC_ACM_EXIT_CRITICAL();
        xSemaphoreGive(p_cdc_acm_obj->open_close_mutex);
        return ESP_OK;
    }
    // No user callbacks from this point
    cdc_dev->notif.cb = NULL;
    cdc_dev->data.in_cb = NULL;
    CDC_ACM_EXIT_CRITICAL();

    // Cancel polling of BULK IN and INTERRUPT IN
    // if (cdc_dev->notif.xfer != NULL) {
    //     ESP_ERROR_CHECK(cdc_acm_reset_transfer_endpoint(cdc_dev->dev_hdl, cdc_dev->notif.xfer));
    // }

    // // Release all interfaces // 会存在重复注销接口的问题
    // if ((cdc_dev->notif.intf_desc != NULL)) {
    //     printf("release notif intf %d\r\n",cdc_dev->notif.intf_desc->bInterfaceNumber);
    //     ESP_ERROR_CHECK(usb_host_interface_release(p_cdc_acm_obj->cdc_acm_client_hdl, cdc_dev->dev_hdl, cdc_dev->notif.intf_desc->bInterfaceNumber));
    // }
    CDC_ACM_ENTER_CRITICAL();
    SLIST_REMOVE(&p_cdc_acm_obj->cdc_devices_list, cdc_dev, cdc_dev_s, list_entry);
    CDC_ACM_EXIT_CRITICAL();
    cdc_acm_device_remove(cdc_dev);
    xSemaphoreGive(p_cdc_acm_obj->open_close_mutex);
    return ESP_OK;
}
esp_err_t dfu_host_send_custom_request(cdc_acm_dev_hdl_t cdc_hdl, uint8_t bmRequestType, uint8_t bRequest, uint16_t wValue, uint16_t wIndex, uint16_t wLength, uint8_t *data)
{
    CDC_ACM_CHECK(cdc_hdl, ESP_ERR_INVALID_ARG);
    cdc_dev_t *cdc_dev = (cdc_dev_t *)cdc_hdl;
    if (wLength > 0) {
        CDC_ACM_CHECK(data, ESP_ERR_INVALID_ARG);
    }
    // 因为CDC只有少量参数，所以需要检查长度
    // CDC_ACM_CHECK(cdc_dev->ctrl_transfer->data_buffer_size >= wLength, ESP_ERR_INVALID_SIZE);

    esp_err_t ret;

    // Take Mutex and fill the CTRL request
    BaseType_t taken = xSemaphoreTake(cdc_dev->ctrl_mux, pdMS_TO_TICKS(CDC_ACM_CTRL_TIMEOUT_MS));
    if (!taken) {
        return ESP_ERR_TIMEOUT;
    }
    usb_setup_packet_t *req = (usb_setup_packet_t *)(cdc_dev->ctrl_transfer->data_buffer);
    uint8_t *start_of_data = (uint8_t *)req + sizeof(usb_setup_packet_t);
    req->bmRequestType = bmRequestType;
    req->bRequest = bRequest;
    req->wValue = wValue;
    req->wIndex = wIndex;
    req->wLength = wLength;

    // For IN transfers we must transfer data ownership to CDC driver
    const bool in_transfer = bmRequestType & USB_BM_REQUEST_TYPE_DIR_IN;
    if (!in_transfer) {
        memcpy(start_of_data, data, wLength);
    }

    cdc_dev->ctrl_transfer->num_bytes = wLength + sizeof(usb_setup_packet_t);
    ESP_GOTO_ON_ERROR(
        usb_host_transfer_submit_control(p_cdc_acm_obj->cdc_acm_client_hdl, cdc_dev->ctrl_transfer),
        unblock, TAG, "CTRL transfer failed");

    taken = xSemaphoreTake((SemaphoreHandle_t)cdc_dev->ctrl_transfer->context, pdMS_TO_TICKS(CDC_ACM_CTRL_TIMEOUT_MS));
    if (!taken) {
        // Transfer was not finished, error in USB LIB. Reset the endpoint
        cdc_acm_reset_transfer_endpoint(cdc_dev->dev_hdl, cdc_dev->ctrl_transfer);
        ret = ESP_ERR_TIMEOUT;
        goto unblock;
    }

    ESP_GOTO_ON_FALSE(cdc_dev->ctrl_transfer->status == USB_TRANSFER_STATUS_COMPLETED, ESP_ERR_INVALID_RESPONSE, unblock, TAG, "Control transfer error");
    ESP_GOTO_ON_FALSE(cdc_dev->ctrl_transfer->actual_num_bytes == cdc_dev->ctrl_transfer->num_bytes, ESP_ERR_INVALID_RESPONSE, unblock, TAG, "Incorrect number of bytes transferred");

    // For OUT transfers, we must transfer data ownership to user
    if (in_transfer) {
        memcpy(data, start_of_data, wLength);
    }
    ret = ESP_OK;

unblock:
    xSemaphoreGive(cdc_dev->ctrl_mux);
    return ret;
}
esp_err_t dfu_host_send_custom_request_no_mex(cdc_acm_dev_hdl_t cdc_hdl, uint8_t bmRequestType, uint8_t bRequest, uint16_t wValue, uint16_t wIndex, uint16_t wLength, uint8_t *data)
{
    CDC_ACM_CHECK(cdc_hdl, ESP_ERR_INVALID_ARG);
    cdc_dev_t *cdc_dev = (cdc_dev_t *)cdc_hdl;
    if (wLength > 0) {
        CDC_ACM_CHECK(data, ESP_ERR_INVALID_ARG);
    }
    // 因为CDC只有少量参数，所以需要检查长度
    // CDC_ACM_CHECK(cdc_dev->ctrl_transfer->data_buffer_size >= wLength, ESP_ERR_INVALID_SIZE);

    esp_err_t ret;

    usb_setup_packet_t *req = (usb_setup_packet_t *)(cdc_dev->ctrl_transfer->data_buffer);
    uint8_t *start_of_data = (uint8_t *)req + sizeof(usb_setup_packet_t);
    req->bmRequestType = bmRequestType;
    req->bRequest = bRequest;
    req->wValue = wValue;
    req->wIndex = wIndex;
    req->wLength = wLength;

    // For IN transfers we must transfer data ownership to CDC driver
    const bool in_transfer = bmRequestType & USB_BM_REQUEST_TYPE_DIR_IN;
    if (!in_transfer) {
        memcpy(start_of_data, data, wLength);
    }

    cdc_dev->ctrl_transfer->num_bytes = wLength + sizeof(usb_setup_packet_t);
    ESP_GOTO_ON_ERROR(
        usb_host_transfer_submit_control(p_cdc_acm_obj->cdc_acm_client_hdl, cdc_dev->ctrl_transfer),
        unblock, TAG, "CTRL transfer failed");

    ret = ESP_OK;

unblock:
    return ret;
}
// 确认DFU状态，如果存在问题则复位
esp_err_t dfu_status_reset(cdc_acm_dev_hdl_t cdc_hdl)
{
    static uint8_t status[6] = {0};
    // 先读状态，若有错误则清除
    ESP_ERROR_CHECK(dfu_host_send_custom_request(
        cdc_hdl,
        USB_BM_REQUEST_TYPE_DIR_IN | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
        DFU_GETSTATUS, 0, EXAMPLE_DFU_INTERFACE, sizeof(status), status));

    ESP_LOGI(TAG, "DFU Status before: %02X %02X %02X %02X %02X %02X",
                status[0], status[1], status[2], status[3], status[4], status[5]);

    if (status[0] != DFU_STATUS_OK) {
        ESP_ERROR_CHECK(dfu_host_send_custom_request(
            cdc_hdl,
            USB_BM_REQUEST_TYPE_DIR_OUT | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
            DFU_CLRSTATUS, 0, EXAMPLE_DFU_INTERFACE, 0, NULL));

        ESP_ERROR_CHECK(dfu_host_send_custom_request(
            cdc_hdl,
            USB_BM_REQUEST_TYPE_DIR_IN | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
            DFU_GETSTATUS, 0, EXAMPLE_DFU_INTERFACE, sizeof(status), status));
        ESP_LOGI(TAG, "DFU Status after CLRSTATUS: %02X %02X %02X %02X %02X %02X",
                    status[0], status[1], status[2], status[3], status[4], status[5]);

        return ESP_ERR_INVALID_STATE;        
    }
    return ESP_OK;
}
// 设置地址
esp_err_t dfu_set_address_pointer(cdc_acm_dev_hdl_t cdc_hdl, uint32_t address)
{
    uint8_t status[6] = {0};

    uint8_t addr_buf[5];
    addr_buf[0] = 0x21; // 设置地址命令
    addr_buf[1] = (uint8_t)(address & 0xFF);
    addr_buf[2] = (uint8_t)((address >> 8) & 0xFF);
    addr_buf[3] = (uint8_t)((address >> 16) & 0xFF);
    addr_buf[4] = (uint8_t)((address >> 24) & 0xFF);

    esp_err_t ret = dfu_host_send_custom_request(
        cdc_hdl,
        USB_BM_REQUEST_TYPE_DIR_OUT | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
        DFU_DNLOAD, 0, EXAMPLE_DFU_INTERFACE, sizeof(addr_buf), addr_buf);
    if (ret == ESP_OK) {
        // ESP_LOGI(TAG, "DFU set address pointer to 0x%08lX  requested", address);
        while (1) {
            // 轮询状态
            ret = dfu_host_send_custom_request(
                cdc_hdl,
                USB_BM_REQUEST_TYPE_DIR_IN | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
                DFU_GETSTATUS, 0, EXAMPLE_DFU_INTERFACE, sizeof(status), status);
            if (ret == ESP_ERR_TIMEOUT) {
                ESP_LOGW(TAG, "GETSTATUS timeout, retry");
                continue;
            } else if (ret != ESP_OK) {
                ESP_LOGW(TAG, "GETSTATUS failed: %s", esp_err_to_name(ret));
                break;
            }
            ESP_LOGI(TAG, "Status set address: %02X %02X %02X %02X %02X %02X",
                    status[0], status[1], status[2], status[3], status[4], status[5]);

                if (status[4] == STM32_DFU_STATE_DNBUSY) { // dfuDNBUSY
                // 按 bwPollTimeout 等待（单位 ms）
                uint32_t poll =
                    status[1] | (status[2] << 8) | (status[3] << 16);
                vTaskDelay(pdMS_TO_TICKS(poll ? poll : 10));
                // printf("DFU erase busy, wait %ld ms\r\n", poll);
                continue;
            }
            // 到这里要么空闲(df uDNLOAD-IDLE/IDLE)，要么出错
            break;
        }
    } else {
        ESP_LOGW(TAG, "DFU set address pointer failed: %s", esp_err_to_name(ret));
    }
    return ret;
}
// 全盘擦除 (存在问题)
esp_err_t dfu_total_erasure(cdc_acm_dev_hdl_t cdc_hdl)
{
    uint8_t status[6] = {0};
    // STM32 全擦命令：DNLOAD block 0, payload 0x41 FF FF
    const uint8_t mass_erase[] = {0x41};

    esp_err_t ret = dfu_host_send_custom_request(
        cdc_hdl,
        USB_BM_REQUEST_TYPE_DIR_OUT | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
        DFU_DNLOAD, 0, EXAMPLE_DFU_INTERFACE, sizeof(mass_erase), (uint8_t *)mass_erase);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "DFU mass erase requested");
        while (1) {
            // 轮询状态
            ret = dfu_host_send_custom_request(
                cdc_hdl,
                USB_BM_REQUEST_TYPE_DIR_IN | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
                DFU_GETSTATUS, 0, EXAMPLE_DFU_INTERFACE, sizeof(status), status);
            if (ret == ESP_ERR_TIMEOUT) {
                ESP_LOGW(TAG, "GETSTATUS timeout, retry");
                continue;
            } else if (ret != ESP_OK) {
                ESP_LOGW(TAG, "GETSTATUS failed: %s", esp_err_to_name(ret));
                break;
            }
            ESP_LOGI(TAG, "Status after erase: %02X %02X %02X %02X %02X %02X",
                    status[0], status[1], status[2], status[3], status[4], status[5]);

                if (status[4] == STM32_DFU_STATE_DNBUSY) { // dfuDNBUSY
                // 按 bwPollTimeout 等待（单位 ms）
                uint32_t poll =
                    status[1] | (status[2] << 8) | (status[3] << 16);
                // vTaskDelay(pdMS_TO_TICKS(poll ? poll : 10));
                vTaskDelay(pdMS_TO_TICKS(20000));       // 这里需要等待20s，待全擦除完成
                ESP_LOGD(TAG,"DFU erase busy, wait %d ms\r\n", poll);
                continue;
            }
            // 到这里要么空闲(df uDNLOAD-IDLE/IDLE)，要么出错
            break;
        }
    } else {
        ESP_LOGW(TAG, "DFU mass erase failed: %s", esp_err_to_name(ret));
        return ret;
    }

    return ESP_OK;
}
// 取消读保护 （如果成功，系统会重启，需要等待重新连接）
esp_err_t dfu_unprotect(cdc_acm_dev_hdl_t cdc_hdl)
{
    uint8_t status[6] = {0};

    const uint8_t unprotect_cmd[] = {0x92}; // 读保护取消命令

    esp_err_t ret = dfu_host_send_custom_request(
        cdc_hdl,
        USB_BM_REQUEST_TYPE_DIR_OUT | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
        DFU_DNLOAD, 0, EXAMPLE_DFU_INTERFACE, sizeof(unprotect_cmd), (uint8_t *)unprotect_cmd);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "DFU unprotect requested");
        while (1) {
            // 轮询状态
            ret = dfu_host_send_custom_request(
                cdc_hdl,
                USB_BM_REQUEST_TYPE_DIR_IN | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
                DFU_GETSTATUS, 0, EXAMPLE_DFU_INTERFACE, sizeof(status), status);
            if (ret == ESP_ERR_TIMEOUT) {
                ESP_LOGW(TAG, "GETSTATUS timeout, retry");
                continue;
            } else if (ret != ESP_OK) {
                ESP_LOGW(TAG, "GETSTATUS failed: %s", esp_err_to_name(ret));
                break;
            }
            ESP_LOGI(TAG, "Status after unprotect: %02X %02X %02X %02X %02X %02X",
                    status[0], status[1], status[2], status[3], status[4], status[5]);

                if (status[4] == STM32_DFU_STATE_DNBUSY) { // dfuDNBUSY
                // 按 bwPollTimeout 等待（单位 ms）
                uint32_t poll =
                    status[1] | (status[2] << 8) | (status[3] << 16);
                vTaskDelay(pdMS_TO_TICKS(poll ? poll : 10));
                // printf("DFU unprotect busy, wait %ld ms\r\n", poll);
                continue;
            }
            // 到这里要么空闲(df uDNLOAD-IDLE/IDLE)，要么出错
            break;
        }
    } else {
        ESP_LOGW(TAG, "DFU unprotect failed: %s", esp_err_to_name(ret));
        return ret;
    }
    return ESP_OK;
}
esp_err_t dfu_goto_app(cdc_acm_dev_hdl_t cdc_hdl)
{
    uint8_t status[6] = {0};

    esp_err_t ret = dfu_host_send_custom_request(
        cdc_hdl,
        USB_BM_REQUEST_TYPE_DIR_OUT | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
        DFU_DNLOAD, 0, EXAMPLE_DFU_INTERFACE, 0, NULL);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "DFU go app requested");
        ret = dfu_host_send_custom_request_no_mex(
            cdc_hdl,
            USB_BM_REQUEST_TYPE_DIR_IN | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
            DFU_GETSTATUS, 0, EXAMPLE_DFU_INTERFACE, sizeof(status), status);
    } else {
        ESP_LOGW(TAG, "DFU go app failed: %s", esp_err_to_name(ret));
        return ret;
    }
    return ESP_OK;
}
// 读取数据
esp_err_t dfu_read_buf(cdc_acm_dev_hdl_t cdc_hdl, uint8_t *buf, size_t buf_len)
{
    CDC_ACM_CHECK(cdc_hdl && buf, ESP_ERR_INVALID_ARG);

    CDC_ACM_CHECK(buf_len > 0, ESP_ERR_INVALID_SIZE);
    // 因为CDC只有少量参数，所以需要检查
    // CDC_ACM_CHECK(cdc_dev->ctrl_transfer->data_buffer_size >= buf_len + sizeof(usb_setup_packet_t),
    //               ESP_ERR_INVALID_SIZE);

    uint8_t status[6] = {0};
    esp_err_t ret;

    // 1) UPLOAD，第一个块用 2
    ret = dfu_host_send_custom_request(
        cdc_hdl,
        USB_BM_REQUEST_TYPE_DIR_IN | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
        DFU_UPLOAD, 2, EXAMPLE_DFU_INTERFACE, buf_len, buf);
    if (ret != ESP_OK) goto clr_error;

    // 2) 检查状态，期望 bStatus=0，state=dfuUPLOAD_IDLE(0x09) 或 dfuIDLE(0x02)
    ret = dfu_host_send_custom_request(
        cdc_hdl,
        USB_BM_REQUEST_TYPE_DIR_IN | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
        DFU_GETSTATUS, 0, EXAMPLE_DFU_INTERFACE, sizeof(status), status);
    if (ret != ESP_OK || status[0] != 0x00) goto clr_error;
    if (status[4] != STM32_DFU_STATE_UPLOAD_IDLE && status[4] != STM32_DFU_STATE_DFU_IDLE) goto clr_error;

    return ESP_OK;

clr_error:
    dfu_host_send_custom_request(
        cdc_hdl,
        USB_BM_REQUEST_TYPE_DIR_OUT | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
        DFU_CLRSTATUS, 0, EXAMPLE_DFU_INTERFACE, 0, NULL);
    return ret;
}

// 写入固件
esp_err_t dfu_wirte_buf(cdc_acm_dev_hdl_t cdc_hdl, uint8_t *buf, size_t buf_len, uint32_t offset)
{
    uint8_t status[6] = {0};
    // 一次性传入数据大小不对
    CDC_ACM_CHECK(buf_len == cdc_hdl->data.dfu_msg.fun_des.wTransferSize , ESP_ERR_INVALID_SIZE);
    // 计算所属快
    uint32_t size_num  = offset / cdc_hdl->data.dfu_msg.fun_des.wTransferSize + 2; // 计算块编号，块0和块1保留给特殊命令
    // 发送DNLOAD请求
    esp_err_t ret = dfu_host_send_custom_request(
        cdc_hdl,
        USB_BM_REQUEST_TYPE_DIR_OUT | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
        DFU_DNLOAD, size_num, EXAMPLE_DFU_INTERFACE, buf_len, buf);
    if (ret != ESP_OK) goto clr_error;

    // 等待 DNBUSY → DNLOAD_IDLE
    do {
        vTaskDelay(pdMS_TO_TICKS(1));
        ret = dfu_host_send_custom_request(
            cdc_hdl,
            USB_BM_REQUEST_TYPE_DIR_IN | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE,
            DFU_GETSTATUS, 0, EXAMPLE_DFU_INTERFACE, 6, status);
        if (ret != ESP_OK) return ret;
    } while (status[4] == 4);  // dfuDNBUSY

    // 检查错误
    if (status[0] != 0) {
        ESP_LOGE("DFU", "DFU error writing block %d, status=%02X", size_num, status[0]);
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Status after write: %02X %02X %02X %02X %02X %02X",
                    status[0], status[1], status[2], status[3], status[4], status[5]);
    
    return ESP_OK;

clr_error:

    return ret;
}

esp_err_t is_dfu_device(cdc_acm_dev_hdl_t cdc_hdl)
{
    cdc_dev_t *cdc_dev = (cdc_dev_t *)cdc_hdl;
    if (cdc_dev == NULL || cdc_dev->dev_hdl == NULL) {
        ESP_LOGW(TAG, "DFU check failed: null handle");
        return ESP_ERR_INVALID_ARG;
    }

    const usb_device_desc_t *device_desc = NULL;
    esp_err_t err = usb_host_get_device_descriptor(cdc_dev->dev_hdl, &device_desc);
    if (err != ESP_OK || device_desc == NULL) {
        ESP_LOGW(TAG, "DFU check failed: get descriptor err=%s", esp_err_to_name(err));
        return err;
    }

    if (device_desc->idVendor == 0x483 && device_desc->idProduct == 0xDF11) {
        return ESP_OK;
    }

    printf("vid %04X pid %04X\n", device_desc->idVendor, device_desc->idProduct);
    return ESP_FAIL;
}

void fine_usb_device(void)
{
    uint8_t dev_addr_list[10];
    int num_of_devices;
    ESP_ERROR_CHECK(usb_host_device_addr_list_fill(sizeof(dev_addr_list), dev_addr_list, &num_of_devices));

    printf("usb device %d\n\n",num_of_devices);
}