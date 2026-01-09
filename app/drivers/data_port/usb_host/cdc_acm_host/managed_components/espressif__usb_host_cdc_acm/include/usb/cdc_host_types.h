/*
 * SPDX-FileCopyrightText: 2025 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "usb/usb_types_cdc.h"

typedef struct cdc_dev_s *cdc_acm_dev_hdl_t;

/**
 * @brief CDC-ACM Device Event types to upper layer
 */
typedef enum {
    CDC_ACM_HOST_ERROR,
    CDC_ACM_HOST_SERIAL_STATE,              // 串口连接状态
    CDC_ACM_HOST_NETWORK_CONNECTION,        // 网络连接状态
    CDC_ACM_HOST_DEVICE_DISCONNECTED,       // 设备断开
    DFU_HOST_DEVICE_DISCONNECTED,       // 设备断开
} cdc_acm_host_dev_event_t;

// 用于适配其他USB设备
// USB 设备类型
typedef enum {
    USB_DEVICE_TYPE_NONE = 0, // 没有外设
    USB_DEVICE_TYPE_CDC = 1,  // 外设处于cdc状态
    USB_DEVICE_TYPE_DFU = 2,  // 外设处于dfu状态
    USB_DEVICE_TYPE_MSC = 3,  // 外设处于dfu状态
} usb_device_type_e;
typedef struct {
    uint8_t type; // usbport_status_e
    uint32_t vendor_id;
    uint32_t product_id;
} usb_device_id_t;

typedef struct {
    usb_device_id_t device_id;
    uint8_t connected; // 0:未连接 1:已连接
}compatible_usb_device_t;

/**
 * @brief CDC-ACM Device Event data structure
 */
typedef struct {
    cdc_acm_host_dev_event_t type;
    union {
        int error;                         //!< Error code from USB Host
        cdc_acm_uart_state_t serial_state; //!< Serial (UART) state
        bool network_connected;            //!< Network connection event
        cdc_acm_dev_hdl_t cdc_hdl;         //!< Disconnection event
    } data;
    usb_device_id_t usb_device_id;
} cdc_acm_host_dev_event_data_t;

/**
 * @brief Data receive callback type
 *
 * @param[in] data     Pointer to received data
 * @param[in] data_len Length of received data in bytes
 * @param[in] user_arg User's argument passed to open function
 * @return true        Received data was processed     -> Flush RX buffer
 * @return false       Received data was NOT processed -> Append new data to the buffer
 */
typedef bool (*cdc_acm_data_callback_t)(const uint8_t *data, size_t data_len, void *user_arg);

/**
 * @brief Device event callback type
 *
 * @param[in] event    Event structure
 * @param[in] user_arg User's argument passed to open function
 */
typedef void (*cdc_acm_host_dev_callback_t)(const cdc_acm_host_dev_event_data_t *event, void *user_ctx);

/**
 * @brief Configuration structure of CDC-ACM device
 */
typedef struct {
    uint32_t connection_timeout_ms;       /**< Timeout for USB device connection in [ms] */
    size_t out_buffer_size;               /**< Maximum size of USB bulk out transfer, set to 0 for read-only devices */
    size_t in_buffer_size;                /**< Maximum size of USB bulk in transfer */
    cdc_acm_host_dev_callback_t event_cb; /**< Device's event callback function. Can be NULL */
    cdc_acm_data_callback_t data_cb;      /**< Device's data RX callback function. Can be NULL for write-only devices */
    void *user_arg;                       /**< User's argument that will be passed to the callbacks */
} cdc_acm_host_device_config_t;



/**************DFU*******************/

#define DFU_FUNCTION_DESC 0X21  //ms

typedef union 
{
    struct 
    {
        uint8_t bLength;            //功能描述符总长度（通常为9）
        uint8_t bDescriptorType;    //必须为 0x21 （DFU功能描述符类型）
        uint8_t bmAttributes;       //属性位图：bit0=canDownload, bit1=canUpload, bit2=manifestationTolerant
        uint16_t wDetachTimeout;    //主机发送DETACH后等待设备断开的时间（毫秒）
        uint16_t wTransferSize;     //每次传输的数据块大小上限
        uint16_t bcdDFUVersion;     //支持的DFU协议版本（0x0110表示1.1）
    } __attribute__((packed));
    uint8_t val[9];         /**< Descriptor value */
}dfu_function_des_t;



typedef struct 
{
    dfu_function_des_t fun_des; // 功能描述符
    
    uint32_t adder_offset;          //地址偏移
}dfu_device_msg_t;