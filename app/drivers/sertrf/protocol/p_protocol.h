#pragma once

#ifndef PROJECT_H
#define PROJECT_H

#include "../device.h"
#include "mavlink_control.h"
#include "MSP.h"
#include "../led_strip/led_strip.h"
typedef struct
{   
    int* uart_fd;
    sb_data_port_t** data_port;
}protocol_port_t;
typedef enum
{
   PROTOCOL_IDLE,
   PROTOCOL_MSP,
   PROTOCOL_MAVLINK, 
}protocol_type_m;
typedef enum
{
    PORT_LINUX_UART = 0,
    PORT_LINUX_SBDATA,
}port_type_e;
typedef enum
{
    MESSAGE_IDLE = 0,
    MESSAGE_OTA,
    MESSAGE_FC_ISP,
}message_status_e;
typedef enum
{
    PROTOCOL_STATUS_OK = 0,
    PROTOCOL_STATUS_NO_DATA,                        //没有收到数据，或者数据小于一定量
    PROTOCOL_STATUS_TYPE_IDLE,                      //协议类型未知
    PROTOCOL_STATUS_ANALYSIS_ERROR,                 //长时间解析失败
    PROTOCOL_STATUS_IN_OTA,                         //OTA中
}protocol_status_e;
typedef struct 
{
    uint8_t arm;    //飞控武装状态
    uint8_t mode;   //飞控模式

    struct 
    {
        float voltage;  //电池电压
        float current;  //电池电流
        float voltage_cells; //电池芯数量
        float voltage_min;  //电池最小电压
        float voltage_max;  //电池最大电压
    }power;

}protocol_parse_data_t;
typedef struct
{
    protocol_port_t port;
    protocol_type_m pro_type;
    port_type_e port_type;

    mavlink_device_t mavlink_device;
    msp_port_t msp;

    protocol_status_e protocol_status;
    uint16_t analysis_sussess_count;        //数据解析成功次数

    message_status_e message_status;  

    mavlink_message_t message;   

    protocol_parse_data_t parse_data;
    
    // 模块自己发送的MSP命令ID，用于区分模块请求和APP请求的响应
    uint16_t module_msp_cmd;           // 模块发送的MSP命令ID，0表示没有等待的响应
    uint8_t module_msp_waiting;       // 是否正在等待模块请求的MSP响应
    uint8_t module_msp_response_flag; // 当前数据包是否为模块请求的响应，1表示是，需要过滤
}protocol_t;

extern protocol_t protocol;
/**
 * @brief 初始化协议前端
 * 
 * @param port_type 使用的设备类型（如串口或其他）
 * @param port  由对应的驱动提供的绑定接口获得的句柄
 */
void Protocol_init(port_type_e port_type, void* port);
/**
 * @brief 搜索协议
 * 
 * @retval 协议类型
 */
int Protocol_search();
/**
 * @brief 使用串口进行数据获取的主运行函数（针对需要使用串口读取）
 */
void Protocol_loop(void* arg);
/**
 * @brief 搜索协议
 * 
 * @param data 数据缓存
 * @param size 数据长度
 * @retval 协议类型
 */
int Protocol_buf_search(void* data, uint32_t size);
/**
 * @brief 解析数据 （针对已获取到数据缓存）
 * 
 * @param data 数据缓存
 * @param size 数据长度
 */
void Protocol_buf_decode(void* data, uint32_t size);
/**
 * @brief 设置消息状态
 * 
 * @param status 消息状态
*/
void protocol_set_message_status(message_status_e status);
/**
 * @brief 获取协议状态
 * 
 * @retval 协议状态
 */
protocol_status_e get_protocol_status(void);

/**
 * @brief 飞控重启命令
 * 
 */
int fc_reboot(void);

/**
 * @brief 让飞控进入 DFU (STM32 ROM bootloader)
 *        MAVLINK: 发送 ArduPilot 进 DFU 的魔法命令(param 42/24/71/99),
 *        用于 H743 等软复位+BOOT0 进 DFU 不可靠的机型;非 MAVLINK 退回 fc_reboot()。
 */
int fc_reboot_to_dfu(void);

/**
 * @brief 获取飞控武装状态
 */
void get_fc_arm_status(uint8_t arm);
/**
 * @brief 请求武装情况
 */
void get_fc_status(void);
/**
 * @brief 获取飞控电源状态
 */
void get_fc_powerStatus(float voltage, float current);
/**
 * @brief 设置飞控电源状态
 */
void set_fc_powerconfig(uint8_t voltage_cells, float voltage_min, float voltage_max);
/**
 * @brief 设置协议类型
 */
void set_protocol_type(uint8_t type);

#endif