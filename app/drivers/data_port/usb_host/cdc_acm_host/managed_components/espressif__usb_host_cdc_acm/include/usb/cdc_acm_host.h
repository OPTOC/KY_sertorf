/*
 * SPDX-FileCopyrightText: 2015-2024 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "usb/usb_host.h"
#include "usb/usb_types_cdc.h"
#include "usb/cdc_acm_host_ops.h"
#include "usb/cdc_host_types.h"
#include "../esp_private/cdc_host_common.h"

// Pass these to cdc_acm_host_open() to signal that you don't care about VID/PID of the opened device
#define CDC_HOST_ANY_VID (0)
#define CDC_HOST_ANY_PID (0)

#ifdef __cplusplus
extern "C" {
#endif
// 兼容USB设备
typedef struct {
    enum {
        CDC_DEVICE_CONNECTED,
        CDC_DEVICE_DISCONNECTED,

        DFU_DEVICE_CONNECTED,
        DFU_DEVICE_DISCONNECTED,
    } event;

    uint8_t type; 
    uint32_t vendor_id;
    uint32_t product_id;
} cdc_host_event_t;
/**
 * @brief New USB device callback
 *
 * Provides already opened usb_dev, that will be closed after this callback returns.
 * This is useful for peeking device's descriptors, e.g. peeking VID/PID and loading proper driver.
 *
 * @attention This callback is called from USB Host context, so the CDC device can't be opened here.
 */
typedef void (*cdc_acm_new_dev_callback_t)(cdc_host_event_t cdc_eventv, void *arg);

/**
 * @brief Configuration structure of USB Host CDC-ACM driver
 *
 */
typedef struct {
    size_t driver_task_stack_size;         /**< Stack size of the driver's task */
    unsigned driver_task_priority;         /**< Priority of the driver's task */
    int  xCoreID;                          /**< Core affinity of the driver's task */
    cdc_acm_new_dev_callback_t new_dev_cb; /**< New USB device connected callback. Can be NULL. */
} cdc_acm_host_driver_config_t;

/**
 * @brief Install CDC-ACM driver
 *
 * - USB Host Library must already be installed before calling this function (via usb_host_install())
 * - This function should be called before calling any other CDC driver functions
 *
 * @param[in] driver_config Driver configuration structure. If set to NULL, a default configuration will be used.
 * @return
 *   - ESP_OK: Success
 *   - ESP_ERR_INVALID_STATE: The CDC driver is already installed or USB host library is not installed
 *   - ESP_ERR_NO_MEM: Not enough memory for installing the driver
 */
esp_err_t cdc_acm_host_install(const cdc_acm_host_driver_config_t *driver_config);

/**
 * @brief Uninstall CDC-ACM driver
 *
 * - Users must ensure that all CDC devices must be closed via cdc_acm_host_close() before calling this function
 *
 * @return
 *   - ESP_OK: Success
 *   - ESP_ERR_INVALID_STATE: The CDC driver is not installed or not all CDC devices are closed
 *   - ESP_ERR_NOT_FINISHED: The CDC driver failed to uninstall completely
 */
esp_err_t cdc_acm_host_uninstall(void);

/**
 * @brief Register new USB device callback
 *
 * The callback will be called for every new USB device, not just CDC-ACM class.
 *
 * @param[in] new_dev_cb New device callback function
 * @return
 *   - ESP_OK: Success
 */
esp_err_t cdc_acm_host_register_new_dev_callback(cdc_acm_new_dev_callback_t new_dev_cb);

/**
 * @brief Open CDC-ACM device
 *
 * The driver first looks for CDC compliant descriptor, if it is not found the driver checks if the interface has 2 Bulk endpoints that can be used for data
 *
 * Use CDC_HOST_ANY_* macros to signal that you don't care about the device's VID and PID. In this case, first USB device will be opened.
 * It is recommended to use this feature if only one device can ever be in the system (there is no USB HUB connected).
 *
 * @param[in] vid           Device's Vendor ID, set to CDC_HOST_ANY_VID for any
 * @param[in] pid           Device's Product ID, set to CDC_HOST_ANY_PID for any
 * @param[in] interface_idx Index of device's interface used for CDC-ACM communication
 * @param[in] dev_config    Configuration structure of the device
 * @param[out] cdc_hdl_ret  CDC device handle
 * @return
 *   - ESP_OK: Success
 *   - ESP_ERR_INVALID_STATE: The CDC driver is not installed
 *   - ESP_ERR_INVALID_ARG: dev_config or cdc_hdl_ret is NULL
 *   - ESP_ERR_NO_MEM: Not enough memory for opening the device
 *   - ESP_ERR_NOT_FOUND: USB device with specified VID/PID is not connected or does not have specified interface
 */
esp_err_t cdc_acm_host_open(uint16_t vid, uint16_t pid, uint8_t interface_idx, const cdc_acm_host_device_config_t *dev_config, cdc_acm_dev_hdl_t *cdc_hdl_ret);

// This function is deprecated, please use cdc_acm_host_open()
static inline esp_err_t cdc_acm_host_open_vendor_specific(uint16_t vid, uint16_t pid, uint8_t interface_num, const cdc_acm_host_device_config_t *dev_config, cdc_acm_dev_hdl_t *cdc_hdl_ret)
{
    return cdc_acm_host_open(vid, pid, interface_num, dev_config, cdc_hdl_ret);
}

/**
 * @brief Close CDC device and release its resources
 *
 * @note All in-flight transfers will be prematurely canceled.
 * @param[in] cdc_hdl CDC handle obtained from cdc_acm_host_open()
 * @return
 *   - ESP_OK: Success - device closed
 *   - ESP_ERR_INVALID_STATE: cdc_hdl is NULL or the CDC driver is not installed
 */
esp_err_t cdc_acm_host_close(cdc_acm_dev_hdl_t cdc_hdl);

/**
 * @brief Transmit data - blocking mode
 *
 * @param cdc_hdl CDC handle obtained from cdc_acm_host_open()
 * @param[in] data       Data to be sent
 * @param[in] data_len   Data length
 * @param[in] timeout_ms Timeout in [ms]
 * @return esp_err_t
 */
esp_err_t cdc_acm_host_data_tx_blocking(cdc_acm_dev_hdl_t cdc_hdl, const uint8_t *data, size_t data_len, uint32_t timeout_ms);

/**
 * @brief Print device's descriptors
 *
 * Device and full Configuration descriptors are printed in human readable format to stdout.
 *
 * @param cdc_hdl CDC handle obtained from cdc_acm_host_open()
 */
void cdc_acm_host_desc_print(cdc_acm_dev_hdl_t cdc_hdl);

/**
 * @brief Get protocols defined in USB-CDC interface descriptors
 *
 * @param cdc_hdl   CDC handle obtained from cdc_acm_host_open()
 * @param[out] comm Communication protocol
 * @param[out] data Data protocol
 * @return
 *   - ESP_OK: Success
 *   - ESP_ERR_INVALID_ARG: Invalid device
 */
esp_err_t cdc_acm_host_protocols_get(cdc_acm_dev_hdl_t cdc_hdl, cdc_comm_protocol_t *comm, cdc_data_protocol_t *data);

/**
 * @brief Get CDC functional descriptor
 *
 * @param cdc_hdl       CDC handle obtained from cdc_acm_host_open()
 * @param[in] desc_type Type of functional descriptor
 * @param[out] desc_out Pointer to the required descriptor
 * @return
 *   - ESP_OK: Success
 *   - ESP_ERR_INVALID_ARG: Invalid device or descriptor type
 *   - ESP_ERR_NOT_FOUND: The required descriptor is not present in the device
 */
esp_err_t cdc_acm_host_cdc_desc_get(cdc_acm_dev_hdl_t cdc_hdl, cdc_desc_subtype_t desc_type, const usb_standard_desc_t **desc_out);

/**
 * @brief Send command to CTRL endpoint
 *
 * Sends Control transfer as described in USB specification chapter 9.
 * This function can be used by device drivers that use custom/vendor specific commands.
 * These commands can either extend or replace commands defined in USB CDC-PSTN specification rev. 1.2.
 *
 * @param        cdc_hdl       CDC handle obtained from cdc_acm_host_open()
 * @param[in]    bmRequestType Field of USB control request
 * @param[in]    bRequest      Field of USB control request
 * @param[in]    wValue        Field of USB control request
 * @param[in]    wIndex        Field of USB control request
 * @param[in]    wLength       Field of USB control request
 * @param[inout] data          Field of USB control request
 * @return esp_err_t
 */
esp_err_t cdc_acm_host_send_custom_request(cdc_acm_dev_hdl_t cdc_hdl, uint8_t bmRequestType, uint8_t bRequest, uint16_t wValue, uint16_t wIndex, uint16_t wLength, uint8_t *data);

#ifdef __cplusplus
}
class CdcAcmDevice {
public:
    // Operators
    CdcAcmDevice() : cdc_hdl(NULL) {};
    virtual ~CdcAcmDevice()
    {
        // Close CDC-ACM device, if it wasn't explicitly closed
        if (this->cdc_hdl != NULL) {
            this->close();
        }
    }

    inline esp_err_t tx_blocking(uint8_t *data, size_t len, uint32_t timeout_ms = 100)
    {
        return cdc_acm_host_data_tx_blocking(this->cdc_hdl, data, len, timeout_ms);
    }

    inline esp_err_t open(uint16_t vid, uint16_t pid, uint8_t interface_idx, const cdc_acm_host_device_config_t *dev_config)
    {
        return cdc_acm_host_open(vid, pid, interface_idx, dev_config, &this->cdc_hdl);
    }

    inline esp_err_t open_vendor_specific(uint16_t vid, uint16_t pid, uint8_t interface_idx, const cdc_acm_host_device_config_t *dev_config)
    {
        return cdc_acm_host_open(vid, pid, interface_idx, dev_config, &this->cdc_hdl);
    }

    inline esp_err_t close()
    {
        const esp_err_t err = cdc_acm_host_close(this->cdc_hdl);
        if (err == ESP_OK) {
            this->cdc_hdl = NULL;
        }
        return err;
    }

    virtual inline esp_err_t line_coding_get(cdc_acm_line_coding_t *line_coding) const
    {
        return cdc_acm_host_line_coding_get(this->cdc_hdl, line_coding);
    }

    virtual inline esp_err_t line_coding_set(cdc_acm_line_coding_t *line_coding)
    {
        return cdc_acm_host_line_coding_set(this->cdc_hdl, line_coding);
    }

    virtual inline esp_err_t set_control_line_state(bool dtr, bool rts)
    {
        return cdc_acm_host_set_control_line_state(this->cdc_hdl, dtr, rts);
    }

    virtual inline esp_err_t send_break(uint16_t duration_ms)
    {
        return cdc_acm_host_send_break(this->cdc_hdl, duration_ms);
    }

    inline esp_err_t send_custom_request(uint8_t bmRequestType, uint8_t bRequest, uint16_t wValue, uint16_t wIndex, uint16_t wLength, uint8_t *data)
    {
        return cdc_acm_host_send_custom_request(this->cdc_hdl, bmRequestType, bRequest, wValue, wIndex, wLength, data);
    }

protected:
    cdc_acm_dev_hdl_t cdc_hdl;

private:
    CdcAcmDevice &operator= (const CdcAcmDevice &Copy);
    bool operator== (const CdcAcmDevice &param) const;
    bool operator!= (const CdcAcmDevice &param) const;
};
#endif

/********************************DFU******************************/

#define DFU_DETACH          0x00
#define DFU_DNLOAD          0x01
#define DFU_UPLOAD          0x02
#define DFU_GETSTATUS           0x03
#define DFU_CLRSTATUS           0x04
#define DFU_GETSTATE            0x05
#define DFU_ABORT           0x06

#define EXAMPLE_DFU_INTERFACE       (0)      // DFU 接口号，按实际设备修改

#define DFU_STATUS_OK           0x00    // 无错误
#define DFU_STATUS_ERR_WRITE    0x0A    // 写入错误
#define DFU_STATUS_ERR_ERASE    0x0B    // 擦除错误
#define DFU_STATUS_ERR_CHECK    0x0C    // 擦除校验失败
#define DFU_STATUS_ERR_PROG     0x0D    // 编程失败
#define DFU_STATUS_ERR_VERIFY   0x0E    // 校验失败
#define DFU_STATUS_ERR_ADDRESS  0x0F    // 地址无效
#define DFU_STATUS_ERR_NOT_DONE 0x10    // 操作未完成
#define DFU_STATUS_ERR_FW       0x11    // 固件格式/内容错误
#define DFU_STATUS_ERR_VENDOR   0x12    // 厂商自定义错误
#define DFU_STATUS_ERR_USBR     0x13    // USB 协议错误
#define DFU_STATUS_ERR_POR      0x14    // 上电复位错误
#define DFU_STATUS_ERR_UNKNOWN  0x15    // 未知错误
#define DFU_STATUS_ERR_STALLED  0x16    // 端点 STALL


#define STM32_DFU_STATE_APP_IDLE             0   // 应用模式空闲
#define STM32_DFU_STATE_APP_DETACH           1   // 应用请求分离/进入 DFU
#define STM32_DFU_STATE_DFU_IDLE             2   // DFU 空闲，等待命令
#define STM32_DFU_STATE_DNLOAD_SYNC          3   // 接收完数据等待同步
#define STM32_DFU_STATE_DNBUSY               4   // 正在执行下载/擦写
#define STM32_DFU_STATE_DNLOAD_IDLE          5   // 下载完成，等待下一块
#define STM32_DFU_STATE_MAINFES_SYNC         6   // Manifest 同步
#define STM32_DFU_STATE_MAINFEST             7   // Manifest 正在执行
#define STM32_DFU_STATE_MAINFEST_WAIT_RESET  8   // Manifest 完成，等待复位
#define STM32_DFU_STATE_UPLOAD_IDLE          9   // 上传空闲，等待上传块
#define STM32_DFU_STATE_ERROR                10  // 错误状态

/**
 * @brief 打印 DFU 设备的描述符信息
 *
 * 读取设备描述符、配置描述符以及 DFU 功能描述符，并以可读形式输出，便于确认设备能力
 * 与端点布局。
 *
 * @param cdc_hdl DFU 设备句柄
 */
void dfu_host_desc_print(cdc_acm_dev_hdl_t cdc_hdl);

/**
 * @brief 打开 DFU 设备
 *
 * 查找匹配 VID/PID 的设备，解析 DFU 接口描述符，准备控制传输缓冲区并完成接口声明，
 * 返回可用于 DFU 交互的句柄。
 *
 * @param vid           目标设备 VID
 * @param pid           目标设备 PID
 * @param interface_idx 需要打开的 DFU 接口号
 * @param dev_config    设备配置（超时、回调、缓冲大小等）
 * @param cdc_hdl_ret   成功时返回的 DFU 设备句柄
 * @return
 *  - ESP_OK: 打开成功
 *  - ESP_ERR_INVALID_STATE: 驱动未安装
 *  - ESP_ERR_INVALID_ARG: 参数为空
 *  - 其他: 查找设备、解析描述符或接口声明失败时返回的错误码
 */
esp_err_t dfu_host_open(uint16_t vid, uint16_t pid, uint8_t interface_idx, const cdc_acm_host_device_config_t *dev_config, cdc_acm_dev_hdl_t *cdc_hdl_ret);

/**
 * @brief 关闭 DFU 设备
 *
 * 释放 DFU 句柄相关的控制传输与中断端点资源，并将设备从内部列表移除。
 *
 * @param cdc_hdl DFU 设备句柄
 * @return ESP_OK 或对应错误码
 */
esp_err_t dfu_host_close(cdc_acm_dev_hdl_t cdc_hdl);

/**
 * @brief 发送 DFU 控制请求并等待完成
 *
 * 构造标准 USB 控制传输（IN/OUT 均可），提交后阻塞等待完成并在需要时复制数据，
 * 适用于常规 DFU 命令交互。
 *
 * @param cdc_hdl       DFU 设备句柄
 * @param bmRequestType USB 请求类型与方向
 * @param bRequest      USB 请求码
 * @param wValue        请求 wValue 字段
 * @param wIndex        请求 wIndex 字段（通常为接口号）
 * @param wLength       数据阶段长度
 * @param data          数据缓冲区（IN 请求用于接收，OUT 请求提供待发送数据）
 * @return ESP_OK 或传输错误码 / 超时
 */
esp_err_t dfu_host_send_custom_request(cdc_acm_dev_hdl_t cdc_hdl, uint8_t bmRequestType, uint8_t bRequest, uint16_t wValue, uint16_t wIndex, uint16_t wLength, uint8_t *data);

/**
 * @brief 发送 DFU 控制请求但不等待回传
 *
 * 与 dfu_host_send_custom_request 类似，但不阻塞等待完成，也不检查状态，适用于设备
 * 可能立刻复位、无法及时响应的场景（如跳转到应用）。
 *
 * @param cdc_hdl       DFU 设备句柄
 * @param bmRequestType USB 请求类型与方向
 * @param bRequest      USB 请求码
 * @param wValue        请求 wValue 字段
 * @param wIndex        请求 wIndex 字段（通常为接口号）
 * @param wLength       数据阶段长度
 * @param data          数据缓冲区
 * @return ESP_OK 或提交阶段的错误码
 */
esp_err_t dfu_host_send_custom_request_no_mex(cdc_acm_dev_hdl_t cdc_hdl, uint8_t bmRequestType, uint8_t bRequest, uint16_t wValue, uint16_t wIndex, uint16_t wLength, uint8_t *data);

/**
 * @brief 读取并清除 DFU 状态
 *
 * 先获取 DFU_GETSTATUS，若存在错误则发送 DFU_CLRSTATUS 清除状态，返回清除前状态
 * 是否为错误态。
 *
 * @param cdc_hdl DFU 设备句柄
 * @return ESP_OK 表示状态正常；ESP_ERR_INVALID_STATE 表示发现并清除了错误；其他为传输错误
 */
esp_err_t dfu_status_reset(cdc_acm_dev_hdl_t cdc_hdl);

/**
 * @brief 设置 STM32 DFU 写指针
 *
 * 使用特殊 DNLOAD 负载 0x21 + 地址的格式设置后续写入地址，并轮询 GETSTATUS 直到
 * 写指针就绪或出错。
 *
 * @param cdc_hdl DFU 设备句柄
 * @param address 目标 Flash 地址
 * @return ESP_OK 或错误码
 */
esp_err_t dfu_set_address_pointer(cdc_acm_dev_hdl_t cdc_hdl, uint32_t address);

/**
 * @brief 取消读保护
 *
 * 发送 0x92 命令请求解除读保护，并轮询状态直到完成；成功后目标设备通常会复位。
 *
 * @param cdc_hdl DFU 设备句柄
 * @return ESP_OK 或错误码
 */
esp_err_t dfu_unprotect(cdc_acm_dev_hdl_t cdc_hdl);

/**
 * @brief 执行整片擦除
 *
 * 触发 DNLOAD 0x41 进行 Mass Erase，并按设备返回的 bwPollTimeout 轮询 GETSTATUS，
 * 直至擦除完成或返回错误。
 *
 * @param cdc_hdl DFU 设备句柄
 * @return ESP_OK 或错误码
 */
esp_err_t dfu_total_erasure(cdc_acm_dev_hdl_t cdc_hdl);

/**
 * @brief 退出 DFU 模式并跳转到应用
 *
 * 发送零长度 DNLOAD 触发 manifest，再发一次 GETSTATUS（不等待互斥）以允许设备自行复位
 * 或跳转。
 *
 * @param cdc_hdl DFU 设备句柄
 * @return ESP_OK 或错误码
 */
esp_err_t dfu_goto_app(cdc_acm_dev_hdl_t cdc_hdl);

/**
 * @brief 从 DFU 设备读取一块数据
 *
 * 使用 DFU_UPLOAD 读取块号 2 的数据，随后检查 GETSTATUS 保证状态正常；若失败会发送
 * CLRSTATUS 以恢复。
 *
 * @param cdc_hdl DFU 设备句柄
 * @param buf     读出数据缓冲区
 * @param buf_len 读取长度
 * @return ESP_OK 或错误码
 */
esp_err_t dfu_read_buf(cdc_acm_dev_hdl_t cdc_hdl, uint8_t *buf, size_t buf_len);

/**
 * @brief 将一块固件数据写入 DFU 设备
 *
 * 将偏移转换为 DFU 块编号（从 2 起），发送 DFU_DNLOAD，再轮询 GETSTATUS 直到离开
 * dfuDNBUSY 状态；缓冲区长度必须等于 DFU 描述符 wTransferSize。
 *
 * @param cdc_hdl DFU 设备句柄
 * @param buf     待写入的数据块
 * @param buf_len 数据块长度（须等于传输尺寸）
 * @param offset  当前固件写入偏移，用于计算块号
 * @return ESP_OK 或错误码
 */
esp_err_t dfu_wirte_buf(cdc_acm_dev_hdl_t cdc_hdl, uint8_t *buf, size_t buf_len, uint32_t offset);

/**
 * @brief 检查当前句柄指向的设备是否为期望的 DFU 设备
 *
 * 读取设备描述符并比对 VID/PID（默认 STM32 DFU: 0x0483/0xDF11）。
 *
 * @param cdc_hdl DFU 设备句柄
 * @return ESP_OK 表示匹配，否则返回 ESP_FAIL 或底层错误
 */
esp_err_t is_dfu_device(cdc_acm_dev_hdl_t cdc_hdl);

/**
 * @brief 枚举并打印当前连接的 USB 设备数量
 */
void fine_usb_device(void);

/**
 * @brief DFU 固件升级流程起始
 *
 * 复位目标设备并等待 DFU 枚举，清理状态、查询支持的 DFU 命令、执行全擦并设置写指针。
 * @return 0 成功，非零表示失败
 */
int DFU_firmware_upgrade_start(void);

/**
 * @brief DFU 升级数据流式写入
 *
 * 从环形缓冲区按 DFU 传输尺寸取块发送，更新写偏移并向上层发送 ACK/错误码。
 * @return 0 表示处理完成（成功或已反馈错误）
 */
int DFU_firmware_upgrade_write(void);

/**
 * @brief DFU 升级结束时写入最后一块并清理状态
 *
 * 处理尾块不足一帧的情况（填零补齐），写入后更新偏移并重置任务状态。
 * @return 0 表示处理完成
 */
int DFU_firmware_upgrade_write_end(void);

/**
 * @brief 结束 DFU 升级并让目标跳转到应用
 *
 * 发送跳转命令，恢复内部标志与串口配置。
 * @return 0 表示处理完成
 */
int DFU_firmware_upgrade_end(void);
