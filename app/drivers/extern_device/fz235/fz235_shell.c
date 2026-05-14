/**
 * @file fz235_shell.c
 * @brief FZ235 电子负载设备 Shell 命令实现
 * @version 1.0
 * @date 2026-03-30
 *
 * Shell命令结构:
 * fz235 <sub-command> [arguments...]
 *
 * 子命令列表:
 *   init <uart> <tx> <rx>     - 初始化设备
 *   deinit <id>               - 反初始化设备
 *   start <id>                - 启动设备（开启上传）
 *   stop <id>                 - 停止设备（关闭上传）
 *   on <id>                   - 开启负载
 *   off <id>                  - 关闭负载
 *   set-current <id> <value>  - 设置负载电流
 *   set-lvp <id> <value>      - 设置欠压保护
 *   set-ovp <id> <value>      - 设置过压保护
 *   set-ocp <id> <value>      - 设置过流保护
 *   set-opp <id> <value>      - 设置过功率保护
 *   set-oah <id> <value>      - 设置最大容量
 *   set-ohp <id> <hh:mm>      - 设置最大放电时间
 *   read <id>                 - 读取参数设置
 *   status <id>               - 显示设备状态和实时数据
 *   list                      - 列出所有设备
 */

#include "fz235_shell.h"
#include "fz235.h"
#include "shell/sh.h"
#include "sys_log.h"

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
#define SYS_LOG_DOMAIN "FZ235_SH"

/* ============================================================================
 * 内部函数
 * ============================================================================ */

/**
 * @brief 从设备ID字符串获取设备指针
 */
static fz235_device_t* _get_device_by_id(const char *id_str, sh_t *sh_hdl)
{
    if (!id_str) {
        sh_echo(sh_hdl, "Missing device ID\r\n");
        return NULL;
    }

    sh_parse_t pv = sh_parse_value(id_str);
    if (pv.type != _PARSE_TYPE_UNSIGNED) {
        sh_echo(sh_hdl, "Invalid device ID\r\n");
        return NULL;
    }

    uint8_t device_id = (uint8_t)pv.value.val_unsigned;
    fz235_device_t *device = fz235_manager_get_device(device_id);

    if (!device) {
        sh_echo(sh_hdl, "Device %d not found\r\n", device_id);
        return NULL;
    }

    return device;
}

/* ============================================================================
 * Shell 命令函数
 * ============================================================================ */

/**
 * @brief 初始化设备
 * 用法: fz235 init <ch9434_dev_id> <uart_ch> [baudrate]
 */
SH_CMD_FN(_cmd_init)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: fz235 init <ch9434_dev_id> <uart_ch> [baudrate]\r\n");
        sh_echo(sh_hdl, "Example: fz235 init 0 0        (CH9434#0, UART CH0, 9600 baud)\r\n");
        sh_echo(sh_hdl, "Example: fz235 init 0 1 115200  (CH9434#0, UART CH1, 115200 baud)\r\n");
        return -1;
    }

    sh_parse_t pv_dev_id = sh_parse_value(argv[0]);
    sh_parse_t pv_uart_ch = sh_parse_value(argv[1]);

    if (pv_dev_id.type != _PARSE_TYPE_UNSIGNED ||
        pv_uart_ch.type != _PARSE_TYPE_UNSIGNED) {
        sh_echo(sh_hdl, "Invalid parameters\r\n");
        return -1;
    }

    uint32_t baudrate = FZ235_DEFAULT_BAUDRATE;
    if (argc >= 3) {
        sh_parse_t pv_baud = sh_parse_value(argv[2]);
        if (pv_baud.type == _PARSE_TYPE_UNSIGNED) {
            baudrate = pv_baud.value.val_unsigned;
        }
    }

    fz235_config_t config = {
        .ch9434_device_id = (uint8_t)pv_dev_id.value.val_unsigned,
        .uart_ch = (uint8_t)pv_uart_ch.value.val_unsigned,
        .baudrate = baudrate,
        .buffer_size = FZ235_DEFAULT_BUFFER_SIZE,
        .frame_timeout_ms = 0,
    };

    int device_id = fz235_manager_register_device(&config);
    if (device_id < 0) {
        sh_echo(sh_hdl, "Failed to register device: %d\r\n", device_id);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d initialized (CH9434#%d, CH%d, %lu baud)\r\n",
            device_id, config.ch9434_device_id, config.uart_ch, (unsigned long)config.baudrate);
    return 0;
}

/**
 * @brief 反初始化设备
 * 用法: fz235 deinit <device_id>
 */
SH_CMD_FN(_cmd_deinit)
{
    if (argc < 1) {
        sh_echo(sh_hdl, "Usage: fz235 deinit <device_id>\r\n");
        return -1;
    }

    sh_parse_t pv = sh_parse_value(argv[0]);
    if (pv.type != _PARSE_TYPE_UNSIGNED) {
        sh_echo(sh_hdl, "Invalid device ID\r\n");
        return -1;
    }

    uint8_t device_id = (uint8_t)pv.value.val_unsigned;
    int ret = fz235_manager_unregister_device(device_id);

    if (ret != FZ235_OK) {
        sh_echo(sh_hdl, "Failed to unregister device %d: %d\r\n", device_id, ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d deinitialized\r\n", device_id);
    return 0;
}

/**
 * @brief 启动设备（开启数据上传）
 * 用法: fz235 start <device_id>
 */
SH_CMD_FN(_cmd_start)
{
    fz235_device_t *device = _get_device_by_id(argc > 0 ? argv[0] : NULL, sh_hdl);
    if (!device) {
        return -1;
    }

    int ret = fz235_start(device);
    if (ret != FZ235_OK) {
        sh_echo(sh_hdl, "Failed to start device: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d started\r\n", device->device_id);
    return 0;
}

/**
 * @brief 停止设备（关闭数据上传）
 * 用法: fz235 stop <device_id>
 */
SH_CMD_FN(_cmd_stop)
{
    fz235_device_t *device = _get_device_by_id(argc > 0 ? argv[0] : NULL, sh_hdl);
    if (!device) {
        return -1;
    }

    int ret = fz235_stop(device);
    if (ret != FZ235_OK) {
        sh_echo(sh_hdl, "Failed to stop device: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d stopped\r\n", device->device_id);
    return 0;
}

/**
 * @brief 开启负载
 * 用法: fz235 on <device_id>
 */
SH_CMD_FN(_cmd_on)
{
    fz235_device_t *device = _get_device_by_id(argc > 0 ? argv[0] : NULL, sh_hdl);
    if (!device) {
        return -1;
    }

    int ret = fz235_load_on(device);
    if (ret != FZ235_OK) {
        sh_echo(sh_hdl, "Failed to enable load: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d: Load enabled\r\n", device->device_id);
    return 0;
}

/**
 * @brief 关闭负载
 * 用法: fz235 off <device_id>
 */
SH_CMD_FN(_cmd_off)
{
    fz235_device_t *device = _get_device_by_id(argc > 0 ? argv[0] : NULL, sh_hdl);
    if (!device) {
        return -1;
    }

    int ret = fz235_load_off(device);
    if (ret != FZ235_OK) {
        sh_echo(sh_hdl, "Failed to disable load: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d: Load disabled\r\n", device->device_id);
    return 0;
}

/**
 * @brief 设置负载电流
 * 用法: fz235 set-current <device_id> <current>
 */
SH_CMD_FN(_cmd_set_current)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: fz235 set-current <device_id> <current(A)>\r\n");
        return -1;
    }

    fz235_device_t *device = _get_device_by_id(argv[0], sh_hdl);
    if (!device) {
        return -1;
    }

    sh_parse_t pv = sh_parse_value(argv[1]);
    float current = 0;

    if (pv.type == _PARSE_TYPE_FLOAT) {
        current = pv.value.val_float;
    } else if (pv.type == _PARSE_TYPE_UNSIGNED || pv.type == _PARSE_TYPE_INTEGER) {
        current = (float)pv.value.val_integer;
    } else {
        sh_echo(sh_hdl, "Invalid current value\r\n");
        return -1;
    }

    int ret = fz235_set_current(device, current);
    if (ret != FZ235_OK) {
        sh_echo(sh_hdl, "Failed to set current: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d: Current set to %.3fA\r\n", device->device_id, current);
    return 0;
}

/**
 * @brief 设置欠压保护
 * 用法: fz235 set-lvp <device_id> <voltage>
 */
SH_CMD_FN(_cmd_set_lvp)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: fz235 set-lvp <device_id> <voltage(V)>\r\n");
        return -1;
    }

    fz235_device_t *device = _get_device_by_id(argv[0], sh_hdl);
    if (!device) {
        return -1;
    }

    sh_parse_t pv = sh_parse_value(argv[1]);
    float voltage = 0;

    if (pv.type == _PARSE_TYPE_FLOAT) {
        voltage = pv.value.val_float;
    } else if (pv.type == _PARSE_TYPE_UNSIGNED || pv.type == _PARSE_TYPE_INTEGER) {
        voltage = (float)pv.value.val_integer;
    } else {
        sh_echo(sh_hdl, "Invalid voltage value\r\n");
        return -1;
    }

    int ret = fz235_set_lvp(device, voltage);
    if (ret != FZ235_OK) {
        sh_echo(sh_hdl, "Failed to set LVP: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d: LVP set to %.1fV\r\n", device->device_id, voltage);
    return 0;
}

/**
 * @brief 设置过压保护
 * 用法: fz235 set-ovp <device_id> <voltage>
 */
SH_CMD_FN(_cmd_set_ovp)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: fz235 set-ovp <device_id> <voltage(V)>\r\n");
        return -1;
    }

    fz235_device_t *device = _get_device_by_id(argv[0], sh_hdl);
    if (!device) {
        return -1;
    }

    sh_parse_t pv = sh_parse_value(argv[1]);
    float voltage = 0;

    if (pv.type == _PARSE_TYPE_FLOAT) {
        voltage = pv.value.val_float;
    } else if (pv.type == _PARSE_TYPE_UNSIGNED || pv.type == _PARSE_TYPE_INTEGER) {
        voltage = (float)pv.value.val_integer;
    } else {
        sh_echo(sh_hdl, "Invalid voltage value\r\n");
        return -1;
    }

    int ret = fz235_set_ovp(device, voltage);
    if (ret != FZ235_OK) {
        sh_echo(sh_hdl, "Failed to set OVP: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d: OVP set to %.1fV\r\n", device->device_id, voltage);
    return 0;
}

/**
 * @brief 设置过流保护
 * 用法: fz235 set-ocp <device_id> <current>
 */
SH_CMD_FN(_cmd_set_ocp)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: fz235 set-ocp <device_id> <current(A)>\r\n");
        return -1;
    }

    fz235_device_t *device = _get_device_by_id(argv[0], sh_hdl);
    if (!device) {
        return -1;
    }

    sh_parse_t pv = sh_parse_value(argv[1]);
    float current = 0;

    if (pv.type == _PARSE_TYPE_FLOAT) {
        current = pv.value.val_float;
    } else if (pv.type == _PARSE_TYPE_UNSIGNED || pv.type == _PARSE_TYPE_INTEGER) {
        current = (float)pv.value.val_integer;
    } else {
        sh_echo(sh_hdl, "Invalid current value\r\n");
        return -1;
    }

    int ret = fz235_set_ocp(device, current);
    if (ret != FZ235_OK) {
        sh_echo(sh_hdl, "Failed to set OCP: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d: OCP set to %.2fA\r\n", device->device_id, current);
    return 0;
}

/**
 * @brief 设置过功率保护
 * 用法: fz235 set-opp <device_id> <power>
 */
SH_CMD_FN(_cmd_set_opp)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: fz235 set-opp <device_id> <power(W)>\r\n");
        return -1;
    }

    fz235_device_t *device = _get_device_by_id(argv[0], sh_hdl);
    if (!device) {
        return -1;
    }

    sh_parse_t pv = sh_parse_value(argv[1]);
    float power = 0;

    if (pv.type == _PARSE_TYPE_FLOAT) {
        power = pv.value.val_float;
    } else if (pv.type == _PARSE_TYPE_UNSIGNED || pv.type == _PARSE_TYPE_INTEGER) {
        power = (float)pv.value.val_integer;
    } else {
        sh_echo(sh_hdl, "Invalid power value\r\n");
        return -1;
    }

    int ret = fz235_set_opp(device, power);
    if (ret != FZ235_OK) {
        sh_echo(sh_hdl, "Failed to set OPP: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d: OPP set to %.2fW\r\n", device->device_id, power);
    return 0;
}

/**
 * @brief 设置最大容量
 * 用法: fz235 set-oah <device_id> <capacity>
 */
SH_CMD_FN(_cmd_set_oah)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: fz235 set-oah <device_id> <capacity(Ah)>\r\n");
        return -1;
    }

    fz235_device_t *device = _get_device_by_id(argv[0], sh_hdl);
    if (!device) {
        return -1;
    }

    sh_parse_t pv = sh_parse_value(argv[1]);
    float capacity = 0;

    if (pv.type == _PARSE_TYPE_FLOAT) {
        capacity = pv.value.val_float;
    } else if (pv.type == _PARSE_TYPE_UNSIGNED || pv.type == _PARSE_TYPE_INTEGER) {
        capacity = (float)pv.value.val_integer;
    } else {
        sh_echo(sh_hdl, "Invalid capacity value\r\n");
        return -1;
    }

    int ret = fz235_set_oah(device, capacity);
    if (ret != FZ235_OK) {
        sh_echo(sh_hdl, "Failed to set OAH: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d: OAH set to %.3fAh\r\n", device->device_id, capacity);
    return 0;
}

/**
 * @brief 设置最大放电时间
 * 用法: fz235 set-ohp <device_id> <hh:mm>
 */
SH_CMD_FN(_cmd_set_ohp)
{
    if (argc < 2) {
        sh_echo(sh_hdl, "Usage: fz235 set-ohp <device_id> <hh:mm>\r\n");
        sh_echo(sh_hdl, "Example: fz235 set-ohp 0 1:30\r\n");
        return -1;
    }

    fz235_device_t *device = _get_device_by_id(argv[0], sh_hdl);
    if (!device) {
        return -1;
    }

    /* 解析时间格式 HH:MM */
    uint16_t hour = 0, minute = 0;
    if (sscanf(argv[1], "%hu:%hu", &hour, &minute) != 2) {
        sh_echo(sh_hdl, "Invalid time format. Use HH:MM\r\n");
        return -1;
    }

    int ret = fz235_set_ohp(device, hour, minute);
    if (ret != FZ235_OK) {
        sh_echo(sh_hdl, "Failed to set OHP: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d: OHP set to %d:%d\r\n", device->device_id, hour, minute);
    return 0;
}

/**
 * @brief 读取参数设置
 * 用法: fz235 read <device_id>
 */
SH_CMD_FN(_cmd_read)
{
    fz235_device_t *device = _get_device_by_id(argc > 0 ? argv[0] : NULL, sh_hdl);
    if (!device) {
        return -1;
    }

    char response[256] = {0};
    int ret = fz235_cmd_read(device, response, sizeof(response));
    if (ret != FZ235_OK) {
        sh_echo(sh_hdl, "Failed to read parameters: %d\r\n", ret);
        return -1;
    }

    sh_echo(sh_hdl, "Device %d parameters:\r\n%s\r\n", device->device_id, response);
    return 0;
}

/**
 * @brief 显示设备状态和实时数据
 * 用法: fz235 status <device_id>
 */
SH_CMD_FN(_cmd_status)
{
    fz235_device_t *device = _get_device_by_id(argc > 0 ? argv[0] : NULL, sh_hdl);
    if (!device) {
        return -1;
    }

    const fz235_realtime_data_t *data = fz235_get_realtime_data(device);
    const fz235_protection_t *prot = fz235_get_protection(device);

    sh_echo(sh_hdl, "\r\n");
    sh_echo(sh_hdl, "========== FZ235 Device %d Status ==========\r\n", device->device_id);
    sh_echo(sh_hdl, "State:\r\n");
    sh_echo(sh_hdl, "  Initialized: %s\r\n", fz235_is_initialized(device) ? "Yes" : "No");
    sh_echo(sh_hdl, "  Uploading:   %s\r\n", fz235_is_uploading(device) ? "Yes" : "No");
    sh_echo(sh_hdl, "  Loading:     %s\r\n", fz235_is_loading(device) ? "Yes" : "No");

    sh_echo(sh_hdl, "\r\nRealtime Data:\r\n");
    if (data && data->is_valid) {
        sh_echo(sh_hdl, "  Voltage:  %.2f V\r\n", data->voltage);
        sh_echo(sh_hdl, "  Current:  %.3f A\r\n", data->current);
        sh_echo(sh_hdl, "  Capacity: %.3f Ah\r\n", data->capacity);
        sh_echo(sh_hdl, "  Power:    %.2f W\r\n", data->power);
    } else {
        sh_echo(sh_hdl, "  No valid data\r\n");
    }

    if (prot) {
        sh_echo(sh_hdl, "\r\nProtection Settings:\r\n");
        sh_echo(sh_hdl, "  LVP: %.1f V\r\n", prot->lvp);
        sh_echo(sh_hdl, "  OVP: %.1f V\r\n", prot->ovp);
        sh_echo(sh_hdl, "  OCP: %.2f A\r\n", prot->ocp);
        sh_echo(sh_hdl, "  OPP: %.2f W\r\n", prot->opp);
        sh_echo(sh_hdl, "  OAH: %.3f Ah\r\n", prot->oah);
        sh_echo(sh_hdl, "  OHP: %d:%d\r\n", prot->ohp_hour, prot->ohp_min);
    }

    sh_echo(sh_hdl, "==========================================\r\n");
    sh_echo(sh_hdl, "\r\n");

    return 0;
}

/**
 * @brief 列出所有设备
 * 用法: fz235 list
 */
SH_CMD_FN(_cmd_list)
{
    uint8_t count = fz235_manager_get_device_count();

    sh_echo(sh_hdl, "\r\n");
    sh_echo(sh_hdl, "========== FZ235 Device List ==========\r\n");
    sh_echo(sh_hdl, "Total devices: %d / %d\r\n", count, FZ235_MAX_DEVICES);
    sh_echo(sh_hdl, "\r\n");

    for (int i = 0; i < FZ235_MAX_DEVICES; i++) {
        fz235_device_t *device = fz235_manager_get_device(i);
        if (device && fz235_is_initialized(device)) {
            sh_echo(sh_hdl, "Device %d:\r\n", i);
            sh_echo(sh_hdl, "  Uploading: %s\r\n", fz235_is_uploading(device) ? "Yes" : "No");
            sh_echo(sh_hdl, "  Loading:   %s\r\n", fz235_is_loading(device) ? "Yes" : "No");

            const fz235_realtime_data_t *data = fz235_get_realtime_data(device);
            if (data && data->is_valid) {
                sh_echo(sh_hdl, "  Voltage:  %.2f V\r\n", data->voltage);
                sh_echo(sh_hdl, "  Current:  %.3f A\r\n", data->current);
                sh_echo(sh_hdl, "  Power:    %.2f W\r\n", data->power);
            }
            sh_echo(sh_hdl, "\r\n");
        }
    }

    sh_echo(sh_hdl, "======================================\r\n");
    sh_echo(sh_hdl, "\r\n");

    return 0;
}

/* ============================================================================
 * Shell 命令注册
 * ============================================================================ */

/* 子命令定义 */
SH_DEF_SUB_CMD(
    sub_fz235,
    SH_SETUP_CMD("init", "初始化设备 <ch9434_dev_id> <uart_ch> [baudrate]", _cmd_init, NULL),
    SH_SETUP_CMD("deinit", "反初始化设备 <id>", _cmd_deinit, NULL),
    SH_SETUP_CMD("start", "启动设备/开启上传 <id>", _cmd_start, NULL),
    SH_SETUP_CMD("stop", "停止设备/关闭上传 <id>", _cmd_stop, NULL),
    SH_SETUP_CMD("on", "开启负载 <id>", _cmd_on, NULL),
    SH_SETUP_CMD("off", "关闭负载 <id>", _cmd_off, NULL),
    SH_SETUP_CMD("set-current", "设置负载电流 <id> <A>", _cmd_set_current, NULL),
    SH_SETUP_CMD("set-lvp", "设置欠压保护 <id> <V>", _cmd_set_lvp, NULL),
    SH_SETUP_CMD("set-ovp", "设置过压保护 <id> <V>", _cmd_set_ovp, NULL),
    SH_SETUP_CMD("set-ocp", "设置过流保护 <id> <A>", _cmd_set_ocp, NULL),
    SH_SETUP_CMD("set-opp", "设置过功率保护 <id> <W>", _cmd_set_opp, NULL),
    SH_SETUP_CMD("set-oah", "设置最大容量 <id> <Ah>", _cmd_set_oah, NULL),
    SH_SETUP_CMD("set-ohp", "设置最大放电时间 <id> <hh:mm>", _cmd_set_ohp, NULL),
    SH_SETUP_CMD("read", "读取参数设置 <id>", _cmd_read, NULL),
    SH_SETUP_CMD("status", "显示设备状态 <id>", _cmd_status, NULL),
    SH_SETUP_CMD("list", "列出所有设备", _cmd_list, NULL),
);

/* 主命令定义 */
SH_DEF_CMD(
    _register_cmd_fz235,
    SH_SETUP_CMD("fz235", "FZ235电子负载控制命令", NULL, sub_fz235),
);

/* 注册函数 */
void fz235_shell_register(void)
{
    /* 初始化设备管理器 */
    fz235_manager_init();

    sh_register_cmd(&_register_cmd_fz235);
    SYS_LOG_INF("FZ235 shell commands registered");
}

/* 注销函数 */
void fz235_shell_unregister(void)
{
    sh_unregister_cmd(&_register_cmd_fz235);
    SYS_LOG_INF("FZ235 shell commands unregistered");
}
