#include "espnow_shell.h"
#include "espnow_onetomany_master.h"
#include "espnow_onetomany_slave.h"

#include "drivers/data_port/sb_data_port.h"
static int32_t s_value = 0;

sb_data_port_t* s_slave_port;
sb_data_port_t* s_master_port;


SH_CMD_FN(init_master);
SH_CMD_FN(start_master);
SH_CMD_FN(stop_master);
SH_CMD_FN(deinit_master);
SH_CMD_FN(init_slave);
SH_CMD_FN(start_slave);
SH_CMD_FN(stop_slave);
SH_CMD_FN(deinit_slave);

SH_CMD_FN(send_master);
SH_CMD_FN(recv_master);
SH_CMD_FN(send_slave);
SH_CMD_FN(recv_slave);

SH_CMD_FN(set_slave);
SH_CMD_FN(clr);

//设置子命令
SH_DEF_SUB_CMD(
    sub_espnow,
    SH_SETUP_CMD("init_master", "初始化主机ESPNOW", init_master, NULL), //
    SH_SETUP_CMD("start_master", "开启主机ESPNOW", start_master, NULL), //
    SH_SETUP_CMD("stop_master", "暂停启主机ESPNOW", stop_master, NULL), //
    SH_SETUP_CMD("deinit_master", "关闭主机ESPNOW", deinit_master, NULL),   //
    SH_SETUP_CMD("init_slave", "初始化从机ESPNOW", init_slave, NULL), //
    SH_SETUP_CMD("start_slave", "开启从机ESPNOW", start_slave, NULL), //
    SH_SETUP_CMD("stop_slave", "暂停从机ESPNOW", stop_slave, NULL), //
    SH_SETUP_CMD("deinit_slave", "关闭从机ESPNOW", deinit_slave, NULL),   //

    SH_SETUP_CMD("send_master", "向从机发送数据", send_master, NULL), //
    SH_SETUP_CMD("recv_master", "从从机接收数据", recv_master, NULL), //
    SH_SETUP_CMD("send_slave", "向从机发送数据", send_slave, NULL), //
    SH_SETUP_CMD("recv_slave", "从从机接收数据", recv_slave, NULL), //

    SH_SETUP_CMD("set_slave", "设置从机数据 <周期> <数据>", set_slave, NULL), //

    SH_SETUP_CMD("clr", "退出", clr, NULL),                     //

);
//设置主命令
SH_DEF_CMD(
    _register_cmd,
    SH_SETUP_CMD("espnow", "ESPNOW协议测试", NULL, sub_espnow), //
);
//设置存储解析到的数据
static int _set_value(const char *argv[]) { return SET_VAR(&s_value, 0, 0x100); }

void espnow_strip_shell_register(void)
{
    sh_register_cmd(&_register_cmd);
}
// 主机函数接受到从机时的回调
int espnow_slave_data_cb(const uint8_t *mac_addr, const uint8_t *data, uint16_t len, void *user_data, espnow_send_func_t send_func)
{
    printf("Received data from slave %02X:%02X:%02X:%02X:%02X:%02X: %.*s\n",
           mac_addr[0], mac_addr[1], mac_addr[2],
           mac_addr[3], mac_addr[4], mac_addr[5],
           len, data);
    
    send_func(mac_addr, ESPNOW_MSG_TYPE_DATA, data, len);
    return 0;
}
void led_strip_shell_unregister(void)
{

}
SH_CMD_FN(init_master)
{
    espnow_master_init(0);
    s_master_port = espnow_master_bind_port(NULL);
    espnow_master_set_data_callback(espnow_slave_data_cb, NULL); // 设置回调
    return 0;
}
SH_CMD_FN(start_master)
{
    sb_data_port_start(s_master_port);
    return 0;
}
SH_CMD_FN(stop_master)
{
    sb_data_port_stop(s_master_port);
    return 0;
}
SH_CMD_FN(deinit_master)
{
    espnow_master_deinit();
    return 0;
}
SH_CMD_FN(init_slave)
{
    // espnow_slave_init(0);
    espnow_slave_init(1);
    s_slave_port = espnow_slave_bind_port(NULL);
    return 0;
}
SH_CMD_FN(start_slave)
{
    sb_data_port_start(s_slave_port);
    return 0;
}
SH_CMD_FN(stop_slave)
{
    sb_data_port_stop(s_slave_port);
    return 0;
}
SH_CMD_FN(deinit_slave)
{
    espnow_slave_deinit();
    return 0;
}

SH_CMD_FN(send_master)
{
    sb_data_port_write(s_master_port, argv[0], strlen(argv[0]), 0);
    return 0;
}
SH_CMD_FN(recv_master)
{
    
    return 0;
}

SH_CMD_FN(send_slave)
{
    sb_data_port_write(s_slave_port, argv[0], strlen(argv[0]), 0);
    return 0;
}
SH_CMD_FN(recv_slave)
{
    uint32_t len = sb_data_port_get_rx_length(s_slave_port);
    uint8_t data[len];
    sb_data_port_read(s_slave_port, data, len, 0);
    printf("%.*s\n", len, data);
    return 0;
}
SH_CMD_FN(set_slave)
{
    uint32_t cycle = 0, data_len = 0; 
    if (argc < 2)
    {
        sh_echo(sh_hdl, "输入少于 2 个参数\r\n");
        return -1;
    }
    
    if (argc >= 1 && _set_value(&argv[0]))
        return -1;
    cycle = *(volatile __typeof(s_value) *)&s_value;

    data_len = strlen(argv[1]);

    espnow_slave_set_broadcast_data((uint8_t *)argv[1], data_len, cycle);
    return 0;
}
SH_CMD_FN(clr)
{
    
    return 0;
}