#include "drivers/data_port/sb_data_port.h"

/*
 * SPDX-FileCopyrightText: 2015-2023 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include "esp_system.h"
#include "esp_log.h"
#include "esp_err.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/ringbuf.h"

#include "usb/cdc_acm_host.h"
#include "cdc_host_common.h"
#include "os/os.h"
#include "sys_log.h"

#define EXAMPLE_USB_HOST_PRIORITY   (20)
#define EXAMPLE_USB_DEVICE_VID      (0x303A)
#define EXAMPLE_USB_DEVICE_PID      (0x4001) // 0x303A:0x4001 (TinyUSB CDC device)
#define EXAMPLE_USB_DEVICE_DUAL_PID (0x4002) // 0x303A:0x4002 (TinyUSB Dual CDC device)
#define EXAMPLE_TX_STRING           ("CDC test string!")
#define EXAMPLE_TX_TIMEOUT_MS       (1000)
#define BUFFER_SIZE_BULK_IN 512
// 信号量 给 USB 卸载做准备
static SemaphoreHandle_t device_disconnected_sem;
// 数据接口
static sb_data_port_t s_port;
// 缓冲空间
typedef struct
{
    os_pipe_t pipe_obj;
    os_work_t *rx_resume_work;
} __usb_data_t;
static __usb_data_t s_usb_data;
// 防止缓冲区溢出标志位
static uint8_t bufferException = 0;
// 任务句柄
static TaskHandle_t s_usb_task_handle;
// CDC 设备句柄
cdc_acm_dev_hdl_t cdc_dev = NULL;

// 全局连接状态
uint8_t globalConnectionStatus = 0;
// 当前已连接兼容设备的 VID/PID,用于区分机型(如 H743=0x1209:0x5740)
static uint16_t s_connected_vid = 0;
static uint16_t s_connected_pid = 0;

/******************************CDC功能开始********************************/
/**
 * @brief 数据接收回调函数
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
    // SYS_LOG_DBG("Data received");
    if (!bufferException)
    {
        int write_result = os_pipe_fifo_fill(&s_usb_data.pipe_obj, data, data_len);
        if (write_result != (int)data_len)
        {
            SYS_LOG_WRN("[ERROR]write data to pipe_obj failed, remain: %d bytes, data_len:%d!!",
                        write_result,
                        data_len);
        }
    }
    if (os_pipe_get_empty_size(&s_usb_data.pipe_obj) < BUFFER_SIZE_BULK_IN)
    {
        bufferException = 1;
        // SYS_LOG_WRN("USB RX buffer nearly full, dropping incoming data");
    }
    os_thread_sleep(1);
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
        SYS_LOG_WRN("CDC-ACM error has occurred, err_no = %i", event->data.error);
        globalConnectionStatus = 0;
        ESP_ERROR_CHECK(cdc_acm_host_close(event->data.cdc_hdl));
        os_pipe_clr(&s_usb_data.pipe_obj);
        bufferException = 0;
        break;
    // case CDC_ACM_HOST_DEVICE_DISCONNECTED:
    //     SYS_LOG_INF( "Device suddenly disconnected");
    //     ESP_ERROR_CHECK(cdc_acm_host_close(event->data.cdc_hdl));
    //     cdc_dev = NULL;
    //     xSemaphoreGive(device_disconnected_sem);
    //     break;
    case CDC_ACM_HOST_SERIAL_STATE:
        SYS_LOG_INF( "Serial state notif 0x%04X", event->data.serial_state.val);
        break;
    case CDC_ACM_HOST_NETWORK_CONNECTION:
    default:
        SYS_LOG_WRN("Unsupported CDC event: %i", event->type);
        break;
    }
}
// static void drvice_handle_event(cdc_host_event_t cdc_eventv, void *arg)
// {
//     SYS_LOG_INF("cdc event received: %d", cdc_eventv.event);
//     switch (cdc_eventv.event) {
//     // 打开CDC设备
//     case CDC_DEVICE_CONNECTED:
//         SYS_LOG_INF("Compatible USB device connected: Type=%d, VID=0x%04X, PID=0x%04X",
//                  cdc_eventv.type, (int)cdc_eventv.vendor_id, (int)cdc_eventv.product_id);
//         // 打开cdc设备
//         const cdc_acm_host_device_config_t dev_config = {
//             .connection_timeout_ms = 1000,
//             .out_buffer_size = 512,
//             .in_buffer_size = 512,
//             .user_arg = NULL,
//             .event_cb = handle_event,
//             .data_cb = handle_rx
//         };
    
//         esp_err_t err = cdc_acm_host_open(cdc_eventv.vendor_id, cdc_eventv.product_id, 0, &dev_config, &cdc_dev);
//         if (ESP_OK != err) {
//             SYS_LOG_INF("Failed to open device");
//             break;
//         }
//         globalConnectionStatus = 1;
//         break;
//     // 注销CDC设备
//     case CDC_DEVICE_DISCONNECTED:
//         cdc_acm_host_dev_event_data_t* cdc_acm_host_dev_event = (cdc_acm_host_dev_event_data_t *)arg;

//         SYS_LOG_INF("Compatible USB device disconnected: Type=%d, VID=0x%04X, PID=0x%04X",
//                  cdc_eventv.type, (int)cdc_eventv.vendor_id, (int)cdc_eventv.product_id);
//         globalConnectionStatus = 0;
//         ESP_ERROR_CHECK(cdc_acm_host_close(cdc_acm_host_dev_event->data.cdc_hdl));
//         os_pipe_clr(&s_usb_data.pipe_obj);
//         bufferException = 0;
//             // xSemaphoreGive(device_disconnected_sem);
//         break;

//     case DFU_DEVICE_CONNECTED:
//         SYS_LOG_INF("Compatible DFU device connected: Type=%d, VID=0x%04X, PID=0x%04X",
//                  cdc_eventv.type, (int)cdc_eventv.vendor_id, (int)cdc_eventv.product_id);
//         break;
        
//     case DFU_DEVICE_DISCONNECTED:
//         SYS_LOG_INF("Compatible DFU device disconnected: Type=%d, VID=0x%04X, PID=0x%04X",
//                  cdc_eventv.type, (int)cdc_eventv.vendor_id, (int)cdc_eventv.product_id);
//         break;
//     default:
//         SYS_LOG_WRN("Unknown event received: %d", cdc_eventv.event);
//         break;
//     }
// }
static void drvice_handle_event(cdc_host_event_t cdc_eventv, void *arg)
{
    switch (cdc_eventv.event) {
    // 打开CDC设备
    case CDC_DEVICE_CONNECTED:
        SYS_LOG_INF("Compatible USB device connected: Type=%d, VID=0x%04X, PID=0x%04X",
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
                    SYS_LOG_INF("Failed to open device");
            }
            globalConnectionStatus = 1;
            s_connected_vid = (uint16_t)cdc_eventv.vendor_id;
            s_connected_pid = (uint16_t)cdc_eventv.product_id;
        }
        break;
    // 注销CDC设备
    case CDC_DEVICE_DISCONNECTED:
        {
            cdc_acm_host_dev_event_data_t* cdc_acm_host_dev_event = (cdc_acm_host_dev_event_data_t *)arg;

            SYS_LOG_INF("Compatible USB device disconnected: Type=%d, VID=0x%04X, PID=0x%04X",
                    cdc_eventv.type, (int)cdc_eventv.vendor_id, (int)cdc_eventv.product_id);
            globalConnectionStatus = 0;
            s_connected_vid = 0;
            s_connected_pid = 0;
            ESP_ERROR_CHECK(cdc_acm_host_close(cdc_acm_host_dev_event->data.cdc_hdl));
            os_pipe_clr(&s_usb_data.pipe_obj);
            bufferException = 0;
        }
        break;

    case DFU_DEVICE_CONNECTED:
        SYS_LOG_INF("Compatible DFU device connected: Type=%d, VID=0x%04X, PID=0x%04X",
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
                    SYS_LOG_INF("Failed to open device");
            }
            // dfu_host_desc_print(cdc_dev);
        }
        break;
        
    case DFU_DEVICE_DISCONNECTED:
    {
        cdc_acm_host_dev_event_data_t* cdc_acm_host_dev_event = (cdc_acm_host_dev_event_data_t *)arg;
        SYS_LOG_INF("Compatible DFU device disconnected: Type=%d, VID=0x%04X, PID=0x%04X",
                 cdc_eventv.type, (int)cdc_eventv.vendor_id, (int)cdc_eventv.product_id);
        ESP_ERROR_CHECK(dfu_host_close(cdc_acm_host_dev_event->data.cdc_hdl));
        xSemaphoreGive(device_disconnected_sem);
    }
        break;
    default:
        SYS_LOG_WRN("Unknown event received: %d", cdc_eventv.event);
        break;
    }
}
/**
 * @brief 搜索USB设备任务
 */
/******************************CDC功能结束********************************/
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
        // 将断开连接的设备释放掉
        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            ESP_ERROR_CHECK(usb_host_device_free_all());
            SYS_LOG_INF("USB: All clients deregistered");
        }
        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_ALL_FREE) {
            SYS_LOG_INF("USB: All devices freed");
            // Continue handling USB events to allow device reconnection
        }
    }
}

// static void searchingForUsbDevices(void *arg)
// {
//     const cdc_acm_host_device_config_t dev_config = {
//         .connection_timeout_ms = 1000,
//         .out_buffer_size = 1024,
//         .in_buffer_size = 1024,
//         .user_arg = NULL,
//         .event_cb = handle_event,
//         .data_cb = handle_rx
//     };
//     while(1){
//         // 根据vendor_id 和 product_id 来打开设备
//         if(!globalConnectionStatus)
//         {
//             SYS_LOG_INF("Searching for compatible USB devices...");
//             for(int i = 0; i < sizeof(g_compatiable_usb_device_list)/sizeof(usb_device_id_t);i ++)
//             {
//                 esp_err_t err = cdc_acm_host_open(g_compatiable_usb_device_list[i].vendor_id, g_compatiable_usb_device_list[i].product_id, 0, &dev_config, &cdc_dev);
//                 if (ESP_OK == err) {
//                     // 连接上设备
//                     globalConnectionStatus = 1;
//                     SYS_LOG_INF("Opening CDC ACM device 0x%04X:0x%04X type %d...", g_compatiable_usb_device_list[i].vendor_id, g_compatiable_usb_device_list[i].product_id,g_compatiable_usb_device_list[i].type);
//                     globalUsbDeviceType = g_compatiable_usb_device_list[i].type;
//                     break;
//                 } else if (err != ESP_ERR_NOT_FOUND) {
//                     SYS_LOG_WRN("cdc_acm_host_open failed vid=0x%04X pid=0x%04X err=%d",
//                                 g_compatiable_usb_device_list[i].vendor_id,
//                                 g_compatiable_usb_device_list[i].product_id, err);
//                 }
//             }
//         }
//         vTaskDelay(pdMS_TO_TICKS(1000));
//     }
// }
/**********************准备兼容性设备的接口******************************/
static bool s_is_started = false;
static int _usb_cdc_port_start(sb_data_port_t *port)
{
    s_is_started = true;
    return 0;
}

static int _usb_cdc_port_stop(sb_data_port_t *port)
{
    s_is_started = false;
    return 0;
}

static int _usb_cdc_port_write(sb_data_port_t *port, const void *data, uint32_t size)
{
    if(!globalConnectionStatus){
        // SYS_LOG_WRN("USB device not connected");
        return -1;
    }
    esp_err_t err = cdc_acm_host_data_tx_blocking(cdc_dev, (const uint8_t *)data, size, 1000);

    if(err == ESP_OK)
        return (int)size;
    SYS_LOG_WRN("cdc_acm_host_data_tx_blocking err=%d", err);
    return -(int)err;
}

static int _usb_cdc_port_read(sb_data_port_t *port, void *data, uint32_t size)
{
    if(!globalConnectionStatus){
        // SYS_LOG_WRN("USB device not connected");
        return -1;
    }
    if (os_pipe_is_valid(&s_usb_data.pipe_obj))
    {
        int ret = os_pipe_fifo_read(&s_usb_data.pipe_obj, data, size);
        if (ret > 0 && os_pipe_get_empty_size(&s_usb_data.pipe_obj) >= BUFFER_SIZE_BULK_IN)
        {
            bufferException = 0;
        }

        // SYS_LOG_INF("Data readed %d bytes", ret);

        return ret;
    }
    else
    {
        SYS_LOG_INF("pipe invalid");
        return -1;
    }
}

static bool _usb_cdc_port_is_start(sb_data_port_t *port)
{
    return s_is_started;
}

static uint32_t _usb_cdc_port_get_rx_length(sb_data_port_t *port)
{
    if(!globalConnectionStatus){
        // SYS_LOG_WRN("USB device not connected");
        return 0;
    }
    return os_pipe_get_valid_size(&s_usb_data.pipe_obj);
}

static sb_data_port_vtable_t const s_usb_cdc_vtable = {
    .start = _usb_cdc_port_start,
    .stop = _usb_cdc_port_stop,
    .write = _usb_cdc_port_write,
    .read = _usb_cdc_port_read,
    .is_started = _usb_cdc_port_is_start,
    .get_rx_length = _usb_cdc_port_get_rx_length,
};


int usb_host_init(void* arg)
{
    // 初始化接口
    SYS_LOG_INF("usbport_init");
    if (s_port.vtable)
    {
        SYS_LOG_WRN("repeated initialize");
        return -1;
    }

    s_port.vtable = &s_usb_cdc_vtable;
    s_port.data = &s_usb_data;
    // 初始化缓冲区
    memset(&s_usb_data, 0, sizeof(__usb_data_t));
    if (os_pipe_create(&s_usb_data.pipe_obj, 1024 * 2) != OS_OK) {
        SYS_LOG_WRN("os_pipe_create failed");
        return -1;
    }
    // 初始化信号量
    device_disconnected_sem = xSemaphoreCreateBinary();
    assert(device_disconnected_sem);

    // Install USB Host driver. Should only be called once in entire application
    SYS_LOG_INF("Installing USB Host");
    const usb_host_config_t host_config = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LEVEL1,
    };
    ESP_ERROR_CHECK(usb_host_install(&host_config));

    // Create a task that will handle USB library events
    if (s_usb_task_handle == NULL)
    {
        xTaskCreatePinnedToCore(usb_lib_task, "usb_lib_task", 4096, NULL, EXAMPLE_USB_HOST_PRIORITY, &s_usb_task_handle, 0);
        assert(s_usb_task_handle);
    }
    // 注册CDC驱动
    SYS_LOG_INF("Installing CDC-ACM driver");
    const cdc_acm_host_driver_config_t cdc_acm_driver_config_default = {
        .driver_task_stack_size = 4096,
        .driver_task_priority = 10,
        .xCoreID = 0,
        .new_dev_cb = drvice_handle_event,
    };
    ESP_ERROR_CHECK(cdc_acm_host_install(&cdc_acm_driver_config_default));

    // if (s_device_task_handle == NULL)
    // {
    //     xTaskCreatePinnedToCore(searchingForUsbDevices, "device_events", 4096, NULL, 15, &s_device_task_handle, 0);
    //     assert(s_device_task_handle);
    // }
    // 获取句柄
    if(true){
        // printf("get cdc device handle\n\n\n\n\n\n");
        cdc_acm_dev_hdl_t **cdc_dev_ptr = (cdc_acm_dev_hdl_t**)arg;
        *cdc_dev_ptr = &cdc_dev;
        // printf("get cdc device handle: %p %p\n\n\n\n\n\n", *cdc_dev_ptr,&cdc_dev);
    }
       
    return 0;
}
sb_data_port_t *usbport_bind(os_work_t *rx_resume_work)
{
    if (s_port.data == NULL)
    {
        SYS_LOG_WRN("usb host not initialized");
        return NULL;
    }

    __usb_data_t *usb_data = s_port.data;
    usb_data->rx_resume_work = rx_resume_work;

    os_pipe_regist(&usb_data->pipe_obj, rx_resume_work, 0);

    return &s_port;
}

void fine_usb_device_host(void)
{
    static uint64_t new;
    if(os_get_sys_time() - new > 5000){
        fine_usb_device();
        new = os_get_sys_time();
    }
}

uint16_t usb_host_get_connected_vid(void)
{
    return s_connected_vid;
}

uint16_t usb_host_get_connected_pid(void)
{
    return s_connected_pid;
}

