#include "board_config.h"

#include "driver/uart.h"

#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_DBG
#define SYS_LOG_DOMAIN "CFG"
#define CONS_ABORT()
#include "sys_log.h"

#include "board_config/devkit_esp32c2.h"
#include "board_config/devkit_esp32c3.h"
#include "board_config/devkit_esp32s3.h"

const cfg_board_t *g_cfg_board = &s_cfg_board_default;
