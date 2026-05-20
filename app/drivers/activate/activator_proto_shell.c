#include "activator_proto_shell.h"
#include "activator_proto.h"
#include "sys_log.h"

SH_CMD_FN(proto_status);
SH_CMD_FN(proto_hello);
SH_CMD_FN(proto_test_activation);
SH_CMD_FN(proto_start);
SH_CMD_FN(proto_stop);

// 设置子命令
SH_DEF_SUB_CMD(
    sub_activator_proto,
    SH_SETUP_CMD("status", "查看协议状态/配额/计数", proto_status, NULL),
    SH_SETUP_CMD("hello", "手动发送测试 HELLO", proto_hello, NULL),
    SH_SETUP_CMD("test", "发送测试 ACTIVATION 帧", proto_test_activation, NULL),
    SH_SETUP_CMD("start", "发送 START 命令(带配额参数)", proto_start, NULL),
    SH_SETUP_CMD("stop", "发送 STOP 命令", proto_stop, NULL),
);

// 设置主命令
SH_DEF_CMD(
    _register_cmd,
    SH_SETUP_CMD("activator_proto", "ACTIVATOR 串口协议调试", NULL, sub_activator_proto),
);

void activator_proto_shell_register(void)
{
    sh_register_cmd(&_register_cmd);
}

// 状态显示
SH_CMD_FN(proto_status)
{
    (void)sh_hdl;
    (void)argc;
    (void)argv;

    activator_state_t state = activator_proto_get_state();
    uint32_t count = activator_proto_get_activated_count();

    SYS_LOG_INF("=== ACTIVATOR Protocol Status ===");
    SYS_LOG_INF("State: %s", state == ACTIVATOR_STATE_IDLE ? "IDLE" : "READY");
    SYS_LOG_INF("Activated count: %lu", (unsigned long)count);
    SYS_LOG_INF("=================================");

    return 0;
}

// 手动 HELLO（调试用，实际 HELLO 应该由上位机发送）
SH_CMD_FN(proto_hello)
{
    (void)sh_hdl;
    (void)argc;
    (void)argv;
    // HELLO 由上位机发送，此处仅打印信息
    SYS_LOG_INF("HELLO should be sent by the host PC, not by the device.");
    SYS_LOG_INF("Use the QC test client to send HELLO command.");
    return 0;
}

// 测试 ACTIVATION 帧
SH_CMD_FN(proto_test_activation)
{
    (void)sh_hdl;
    (void)argc;

    const char *device_id = "PDA-TEST-00-11-22-33";
    const char *sn = "PCBA-TEST-001";
    const char *fw = "v1.0.0";
    const char *region = "CN-SH";
    const char *remark = "shell test";

    int ret = activator_proto_send_activation(device_id, sn, fw, NULL, region, remark, (const uint8_t[]){0,0,0,0,0,0}, 0);
    SYS_LOG_INF("Test ACTIVATION sent, ret=%d", ret);
    return ret;
}

// 模拟发送 START（测试用，驱动会响应 START_ACK）
SH_CMD_FN(proto_start)
{
    (void)sh_hdl;
    (void)argc;
    SYS_LOG_INF("START should be sent by the host PC, not by the device.");
    SYS_LOG_INF("Use the QC test client to send START command with quota.");
    return 0;
}

// 模拟发送 STOP（测试用）
SH_CMD_FN(proto_stop)
{
    (void)sh_hdl;
    (void)argc;
    SYS_LOG_INF("STOP should be sent by the host PC, not by the device.");
    SYS_LOG_INF("Use the QC test client to send STOP command.");
    return 0;
}