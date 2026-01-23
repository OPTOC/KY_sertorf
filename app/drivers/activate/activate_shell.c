#include "activate_shell.h"
#include "activate.h"
// static int32_t s_value = 0;


SH_CMD_FN(start_slave);
SH_CMD_FN(stop_slave);
SH_CMD_FN(start_master);
SH_CMD_FN(stop_master);
SH_CMD_FN(clr);

//设置子命令
SH_DEF_SUB_CMD(
    sub_activate,
    SH_SETUP_CMD("start_slave", "初始化从机activate", start_slave, NULL), //
    SH_SETUP_CMD("stop_slave", "关闭从机activate", stop_slave, NULL), //
    SH_SETUP_CMD("start_master", "初始化从机activate", start_master, NULL), //
    SH_SETUP_CMD("stop_master", "关闭从机activate", stop_master, NULL), //
    SH_SETUP_CMD("clr", "退出", clr, NULL),                     //

);
//设置主命令
SH_DEF_CMD(
    _register_cmd,
    SH_SETUP_CMD("activate", "activate测试", NULL, sub_activate), //
);
//设置存储解析到的数据
// static int _set_value(const char *argv[]) { return SET_VAR(&s_value, 0, 0x100); }

void activate_shell_register(void)
{
    sh_register_cmd(&_register_cmd);
}

void activate_shell_unregister(void)
{
    
}

SH_CMD_FN(start_slave)
{
    activate_slave_init();
    return 0;
}
SH_CMD_FN(stop_slave)
{

    return 0;
}

SH_CMD_FN(start_master)
{
    activate_master_init();
    return 0;
}
SH_CMD_FN(stop_master)
{
    espnow_master_deinit();
    return 0;
}



SH_CMD_FN(clr)
{
    
    return 0;
}

