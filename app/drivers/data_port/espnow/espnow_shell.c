#include "espnow_shell.h"
#include "espnow_onetomany_master.h"
#include "espnow_onetomany_slave.h"

// static int32_t s_value = 0;

SH_CMD_FN(init_master);
SH_CMD_FN(start_master);
SH_CMD_FN(stop_master);
SH_CMD_FN(deinit_master);
SH_CMD_FN(init_slave);
SH_CMD_FN(start_slave);
SH_CMD_FN(stop_slave);
SH_CMD_FN(deinit_slave);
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
    SH_SETUP_CMD("clr", "退出", clr, NULL),                     //

);
//设置主命令
SH_DEF_CMD(
    _register_cmd,
    SH_SETUP_CMD("espnow", "ESPNOW协议测试", NULL, sub_espnow), //
);
//设置存储解析到的数据
// static int _set_value(const char *argv[]) { return SET_VAR(&s_value, 0, 0x100); }

void espnow_strip_shell_register(void)
{
    sh_register_cmd(&_register_cmd);
}

void led_strip_shell_unregister(void)
{

}
SH_CMD_FN(init_master)
{
    espnow_master_init();
    return 0;
}
SH_CMD_FN(start_master)
{
    espnow_master_start();
    return 0;
}
SH_CMD_FN(stop_master)
{
    espnow_master_stop();
    return 0;
}
SH_CMD_FN(deinit_master)
{
    espnow_master_deinit();
    return 0;
}
SH_CMD_FN(init_slave)
{
    espnow_slave_init();
    return 0;
}
SH_CMD_FN(start_slave)
{
    espnow_slave_start();
    return 0;
}
SH_CMD_FN(stop_slave)
{
    espnow_slave_stop();
    return 0;
}
SH_CMD_FN(deinit_slave)
{
    espnow_slave_deinit();
    return 0;
}
SH_CMD_FN(clr)
{
    
    return 0;
}