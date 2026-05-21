/**
 * @file fz235.h
 * @brief FZ235 电子负载设备驱动
 * @version 1.0
 * @date 2026-03-30
 *
 * @copyright Copyright (c) 2026
 *
 * FZ235 是一款基于串口通信的可编程直流电子负载仪
 * 用于电池放电测试、电源测试等场景
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * 常量定义
 * ============================================================================ */

#define FZ235_MAX_DEVICES          4       /* 最大支持设备数量 */
#define FZ235_RESPONSE_SUCCESS     "sucess" /* 成功响应 */
#define FZ235_RESPONSE_FAIL        "fail"    /* 失败响应 */
#define FZ350_RESPONSE_ERROR       "error"   /* 错误响应 */

#define FZ235_DEFAULT_BAUDRATE     9600   /* 默认波特率 */
#define FZ235_DEFAULT_BUFFER_SIZE  512      /* 默认缓冲区大小 */
#define FZ353_DEFAULT_FRAME_MS     0       /* 默认帧超时(ms) */
#define FZ235_CMD_TIMEOUT_MS       3000      /* 命令超时时间(ms) */

/* 错误码定义 */
#define FZ235_OK                   0        /* 成功 */
#define FZ235_ERR_INVALID_PARAM    -1       /* 无效参数 */
#define FZ235_ERR_NOT_INITIALIZED  -2       /* 未初始化 */
#define FZ235_ERR_ALREADY_INIT     -3       /* 已初始化 */
#define FZ235_ERR_NO_MEMORY        -4       /* 内存不足 */
#define FZ235_ERR_TIMEOUT          -5       /* 超时 */
#define FZ235_ERR_COMM_FAIL        -6       /* 通信失败 */
#define FZ235_ERR_DEVICE_NOT_FOUND -7       /* 设备未找到 */
#define FZ235_ERR_MAX_DEVICES      -8       /* 达到最大设备数 */

/* 保护类型 */
typedef enum {
    FZ235_PROTECT_LVP = 0,  /* 欠压保护 */
    FZ235_PROTECT_OVP,      /* 过压保护 */
    FZ235_PROTECT_OCP,      /* 过流保护 */
    FZ235_PROTECT_OPP,      /* 过功率保护 */
    FZ235_PROTECT_OAH,      /* 过容量保护 */
    FZ235_PROTECT_OHP,      /* 过时间保护 */
    FZ235_PROTECT_OTP,      /* 过温保护 */
} fz235_protect_type_t;

/* ============================================================================
 * 数据结构
 * ============================================================================ */

/**
 * @brief 实时数据结构
 */
typedef struct {
    float voltage;          /* 电压 (V) */
    float current;          /* 电流 (A) */
    float capacity;         /* 容量 (Ah) */
    float power;            /* 功率 (W) */
    bool is_valid;          /* 数据是否有效 */
} fz235_realtime_data_t;

/**
 * @brief 保护参数结构
 */
typedef struct {
    float lvp;              /* 欠压保护 (V) */
    float ovp;              /* 过压保护 (V) */
    float ocp;              /* 过流保护 (A) */
    float opp;              /* 过功率保护 (W) */
    float oah;              /* 最大容量 (Ah) */
    uint16_t ohp_hour;      /* 最大时间-小时 */
    uint16_t ohp_min;       /* 最大时间-分钟 */
} fz235_protection_t;

/**
 * @brief 设备配置结构
 */
typedef struct {
    uint8_t ch9434_device_id;       /* CH9434 设备 ID (0-1) */
    uint8_t uart_ch;                 /* CH9434 UART 通道号 (0-3) */
    uint32_t baudrate;               /* 波特率 (默认 9600) */
    uint16_t buffer_size;            /* 接收缓冲区大小 */
    uint8_t frame_timeout_ms;        /* 帧超时时间 (0=流模式) */
} fz235_config_t;

/* 前向声明 */
typedef struct fz235_device_s fz235_device_t;

/**
 * @brief 数据回调函数类型
 * @param device 设备实例指针
 * @param user_data 用户数据
 */
typedef void (*fz235_data_callback_t)(fz235_device_t *device, void *user_data);

/**
 * @brief 保护触发回调函数类型
 * @param device 设备实例指针
 * @param type 保护类型
 * @param user_data 用户数据
 */
typedef void (*fz235_protect_callback_t)(fz235_device_t *device, fz235_protect_type_t type, void *user_data);

/**
 * @brief FZ235 设备实例结构
 */
struct fz235_device_s {
    /* 设备标识 */
    uint8_t device_id;                      /* 设备ID（支持多设备） */
    bool is_initialized;                    /* 初始化标志 */

    /* 状态标志 */
    bool is_uploading;                      /* 上传使能标志 */
    bool is_loading;                        /* 负载开启标志 */

    /* 实时数据 */
    fz235_realtime_data_t realtime_data;

    /* 保护参数 */
    fz235_protection_t protection;

    /* 回调函数 */
    fz235_data_callback_t data_callback;
    fz235_protect_callback_t protect_callback;
    void *callback_user_data;

    /* 内部数据（私有） */
    void *internal_data;
};

/* ============================================================================
 * API 接口 - 基础控制
 * ============================================================================ */

/**
 * @brief 初始化 FZ235 设备
 * @param device 设备实例指针（由调用者分配）
 * @param config 设备配置参数
 * @return 0=成功, <0=失败
 */
int fz235_init(fz235_device_t *device, const fz235_config_t *config);

/**
 * @brief 反初始化设备
 * @param device 设备实例指针
 */
void fz235_deinit(fz235_device_t *device);

/**
 * @brief 启动设备（开启数据上传）
 * @param device 设备实例指针
 * @return 0=成功, <0=失败
 */
int fz235_start(fz235_device_t *device);

/**
 * @brief 停止设备（关闭数据上传）
 * @param device 设备实例指针
 * @return 0=成功, <0=失败
 */
int fz235_stop(fz235_device_t *device);

/* ============================================================================
 * API 接口 - 负载控制
 * ============================================================================ */

/**
 * @brief 开启负载
 * @param device 设备实例指针
 * @return 0=成功, <0=失败
 */
int fz235_load_on(fz235_device_t *device);

/**
 * @brief 关闭负载
 * @param device 设备实例指针
 * @return 0=成功, <0=失败
 */
int fz235_load_off(fz235_device_t *device);

/* ============================================================================
 * API 接口 - 命令发送
 * ============================================================================ */

/**
 * @brief 发送命令并等待响应
 * @param device 设备实例指针
 * @param cmd 命令字符串（无需添加换行符）
 * @param response 响应缓冲区（可为NULL）
 * @param resp_size 响应缓冲区大小
 * @param timeout_ms 超时时间
 * @return 0=成功响应, <0=失败或超时
 */
int fz235_send_command(fz235_device_t *device,
                        const char *cmd,
                        char *response,
                        uint32_t resp_size,
                        uint32_t timeout_ms);

/**
 * @brief 快捷命令 - 开启上传
 */
#define fz235_cmd_start(dev)        fz235_send_command(dev, "start", NULL, 0, FZ235_CMD_TIMEOUT_MS)

/**
 * @brief 快捷命令 - 关闭上传
 */
#define fz235_cmd_stop(dev)         fz235_send_command(dev, "stop", NULL, 0, FZ235_CMD_TIMEOUT_MS)

/**
 * @brief 快捷命令 - 开启负载
 */
#define fz235_cmd_on(dev)           fz235_send_command(dev, "on", NULL, 0, FZ235_CMD_TIMEOUT_MS)

/**
 * @brief 快捷命令 - 关闭负载
 */
#define fz235_cmd_off(dev)          fz235_send_command(dev, "off", NULL, 0, FZ235_CMD_TIMEOUT_MS)

/**
 * @brief 快捷命令 - 读取参数
 */
#define fz235_cmd_read(dev, resp, size) fz235_send_command(dev, "read", resp, size, FZ235_CMD_TIMEOUT_MS)

/* ============================================================================
 * API 接口 - 参数设置
 * ============================================================================ */

/**
 * @brief 设置负载电流
 * @param device 设备实例指针
 * @param current 电流值 (A)
 * @return 0=成功, <0=失败
 */
int fz235_set_current(fz235_device_t *device, float current);

/**
 * @brief 设置欠压保护
 * @param device 设备实例指针
 * @param voltage 电压值 (V)
 * @return 0=成功, <0=失败
 */
int fz235_set_lvp(fz235_device_t *device, float voltage);

/**
 * @brief 设置过压保护
 * @param device 设备实例指针
 * @param voltage 电压值 (V)
 * @return 0=成功, <0=失败
 */
int fz235_set_ovp(fz235_device_t *device, float voltage);

/**
 * @brief 设置过流保护
 * @param device 设备实例指针
 * @param current 电流值 (A)
 * @return 0=成功, <0=失败
 */
int fz235_set_ocp(fz235_device_t *device, float current);

/**
 * @brief 设置过功率保护
 * @param device 设备实例指针
 * @param power 功率值 (W)
 * @return 0=成功, <0=失败
 */
int fz235_set_opp(fz235_device_t *device, float power);

/**
 * @brief 设置最大容量
 * @param device 设备实例指针
 * @param capacity 容量值 (Ah)
 * @return 0=成功, <0=失败
 */
int fz235_set_oah(fz235_device_t *device, float capacity);

/**
 * @brief 设置最大放电时间
 * @param device 设备实例指针
 * @param hour 小时数
 * @param minute 分钟数
 * @return 0=成功, <0=失败
 */
int fz235_set_ohp(fz235_device_t *device, uint16_t hour, uint16_t minute);

/* ============================================================================
 * API 接口 - 数据获取
 * ============================================================================ */

/**
 * @brief 获取实时数据
 * @param device 设备实例指针
 * @return 实时数据结构体指针
 */
const fz235_realtime_data_t* fz235_get_realtime_data(fz235_device_t *device);

/**
 * @brief 获取保护参数
 * @param device 设备实例指针
 * @return 保护参数结构体指针
 */
const fz235_protection_t* fz235_get_protection(fz235_device_t *device);

/**
 * @brief 设置数据回调函数
 * @param device 设备实例指针
 * @param callback 回调函数指针
 * @param user_data 用户数据
 */
void fz235_set_callback(fz235_device_t *device,
                        fz235_data_callback_t callback,
                        void *user_data);

/**
 * @brief 设置保护触发回调函数
 * @param device 设备实例指针
 * @param callback 回调函数指针
 * @param user_data 用户数据
 */
void fz235_set_protect_callback(fz235_device_t *device,
                                 fz235_protect_callback_t callback,
                                 void *user_data);

/**
 * @brief 检查设备是否已初始化
 * @param device 设备实例指针
 * @return true=已初始化, false=未初始化
 */
bool fz235_is_initialized(fz235_device_t *device);

/**
 * @brief 检查设备是否正在上传数据
 * @param device 设备实例指针
 * @return true=正在上传, false=未上传
 */
bool fz235_is_uploading(fz235_device_t *device);

/**
 * @brief 检查负载是否开启
 * @param device 设备实例指针
 * @return true=已开启, false=已关闭
 */
bool fz235_is_loading(fz235_device_t *device);

/* ============================================================================
 * 设备管理器
 * ============================================================================ */

/**
 * @brief 初始化设备管理器
 * 在系统启动时调用一次
 */
void fz235_manager_init(void);

/**
 * @brief 注册新设备
 * @param config 设备配置
 * @return 设备ID (0-FZ235_MAX_DEVICES-1)，<0表示失败
 */
int fz235_manager_register_device(const fz235_config_t *config);

/**
 * @brief 获取设备实例
 * @param device_id 设备ID
 * @return 设备指针，NULL表示未找到
 */
fz235_device_t* fz235_manager_get_device(uint8_t device_id);

/**
 * @brief 注销设备
 * @param device_id 设备ID
 * @return 0=成功, <0=失败
 */
int fz235_manager_unregister_device(uint8_t device_id);

/**
 * @brief 获取设备数量
 * @return 当前已注册的设备数量
 */
uint8_t fz235_manager_get_device_count(void);

#ifdef __cplusplus
}
#endif
