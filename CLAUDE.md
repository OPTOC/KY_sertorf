# CLAUDE.md

此文件为 Claude Code (claude.ai/code) 提供在此代码库中工作的指导。

## 项目概述

基于 ESP32 的固件项目，在 ESP-IDF/FreeRTOS 之上实现了自定义抽象层 (SAL)。代码库支持多个产品变体（SERTRF、ACTIVATION、EXTESE、SBDEMO 等），每种产品有不同的板级配置。

**架构模式：**
```
应用层 (work_app_main) <---> 设备抽象 (sb_data_port) <---> 驱动 (BLE/WiFi/USB) <---> 硬件抽象 (os_*) <---> ESP-IDF
```

## 编译命令

### 环境设置
```bash
get_idf  # 设置 ESP-IDF 环境变量（每个终端需运行一次）
```

### 编译和烧录
```bash
# 为特定产品编译（参见 .release-*.sh 脚本）
./.release-sertrf_s3.sh              # 编译 ESP32-S3 的 SERTRF 固件
./.release-sertrf_c3.sh              # 编译 ESP32-C3 的 SERTRF 固件
./.release-activation_s3.sh          # 编译 ESP32-S3 的 ACTIVATION 固件

# 标准 ESP-IDF 命令
idf.py build                          # 使用当前配置编译
idf.py flash monitor                  # 烧录并打开串口监视器
idf.py menuconfig                     # 打开配置菜单
```

### 产品发布脚本
发布脚本位于 `.release-{PRODUCT_ID}_{CHIP}.sh`：
- `FW_NAME`：6字符产品ID（必须与 version.h 匹配）
- `CHIP_NAME`：目标芯片（esp32s3、esp32c3 等）
- 脚本在 `release/` 目录生成 OTA 和量产固件
- 使用 `save` 参数运行可归档发布版本：`./.release-X.sh save`

## 代码架构

### 入口点
- `main/main.c:app_main()` - 平台初始化、NVS 初始化
- 调用 `os_entry()` 创建工作队列并调用 `work_app_main()`
- `app/app_main.c:work_app_main()` - 应用程序入口

### 配置系统

**板级配置 (`app/config/board_config/`)：**
- 硬件相关配置（GPIO 引脚、外设设置）
- 存储在 flash 分区，通过 `g_cfg_board` 指针只读访问
- 默认配置在 `board_config/_default_config.h`
- 各板级变体在 `board_config/{产品}_{芯片}.h`

**应用配置 (`app/config/app_config.h`)：**
- 应用设置（WiFi、BLE、设备名称、功能开关）
- 存储在 NVS，通过 `g_cfg_app` 指针访问
- 所有配置值都有设置函数（如 `app_cfg_set_rf_mode()`）

### OS 抽象层 (`components/system/include/os/`)

所有 RTOS 操作必须通过以下头文件：
- `os/os.h` - 主头文件
- `os/os_thread.h` - 线程管理
- `os/os_work.h` - 工作队列（代替直接创建任务）
- `os/os_timer.h` - 软件定时器
- `os/os_semaphore.h`、`os/os_mutex.h` - 同步原语

实现在 `sal/esp32/kernel/` 映射到 FreeRTOS。

### 数据端口架构 (`app/drivers/data_port/`)

所有通信驱动的统一接口 `sb_data_port_t`：
- BLE SPP（客户端/服务端）
- WiFi（socket/inet）
- USB host
- ESPNOW

驱动实现 `sb_data_port_vtable_t`，包含：`start`、`stop`、`write`、`read`、`is_started`、`get_rx_length`

### Shell 系统 (`components/system/source/shell/`)

支持 VT100 的命令行界面：
- 使用 `SH_REGISTER_CMD` 或 `sh_register_cmd()` 注册命令
- 支持隐藏命令（使用 `which info` 查找）
- 通过 `work_app_main()` 中的 `shell_start()` 启动
- 示例：`app/drivers/ws2812_spi/ws2812_spi_shell.c`

### 按键模块 (`app/button/`)

多按键检测模块：
- `btn_attach()` - 注册按键回调
- 事件：`EVENT_PRESS_DOWN`、`EVENT_PRESS_UP`、`EVENT_LONG_PRESS_HOLD`
- 接口位于 `app/button/button.h`

### 日志系统 (`components/system/include/sys_log.h`)

```c
#define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_DBG
#define SYS_LOG_DOMAIN "MODULE"
#include "sys_log.h"

SYS_LOG_INF("Message");   // 信息
SYS_LOG_WRN("Warning");   // 警告
SYS_LOG_ERR("Error");     // 错误
SYS_LOG_DBG("Debug");     // 调试
```

隐藏命令 `syslogON` 可在新设备上启用日志。

## 添加新产品变体

1. 在 `app/config/version.h` 中添加 `CONFIG_PRODUCT_ID_<NAME>`
2. 创建板级配置头文件：`app/config/board_config/{名称}_{芯片}.h`
3. 创建发布脚本：`.release-{PRODUCT_ID}_{CHIP}.sh`
4. 生成默认配置：`idf.py save-defconfig` → 复制到 `sdkconfig_defaults/`
5. 更新发布脚本中的版本号

## 关键文件位置

- `app/config/version.h` - 产品 ID 和版本号
- `app/drivers/` - 硬件驱动（sertrf、activate、ws2812、data_port）
- `sal/esp32/` - 系统抽象层实现
- `components/system/include/` - 抽象接口定义
- `sdkconfig_defaults/` - 各产品/芯片的默认配置

## 功能需求概述

### 1. SERTRF 串口转射频桥接模块 (`app/drivers/sertrf/`)

**核心功能：**
- 双向数据透传：飞控(UART) <---> 手机APP(BLE/WiFi)
- 支持多种连接模式：BLE、WiFi AP、WiFi STA、组合模式(BLE+AP、BLE+STA)
- 自动协议识别和透传

**支持的飞控协议：**
- MSP 协议 (`protocol/MSP.c`)
- Mavlink 协议 (`protocol/mavlink_control.c`)
- 自动识别飞控连接状态

**线程架构：**
- `embedded_thread` - 处理飞控数据接收和转发
- `pc_thread` - 处理 APP 数据接收和转发
- `app_thread` - 处理自定义协议命令（获取参数、MAC 地址等）
- `task_thread` - 状态监控和 LED 显示更新
- `data_handle_thread` - 固件升级数据处理

### 2. 工厂激活系统 (`app/drivers/activate/`)

**主机模式 (ACTIVATION 产品)：**
- 接收从机广播的加密 MAC 地址
- 重新加密后发送回从机完成激活验证
- 通过 UART 将设备信息发送给上位机

**从机模式 (其他产品)：**
- 读取 EFUSE MAC 地址并使用 AES 加密
- 通过 ESP-NOW 广播加密后的 MAC + 产品 ID
- 接收主机回传的数据并验证完成激活
- 激活成功后保存标志位到 NVS

**安全特性：**
- AES-CTR 加密算法
- 产品 ID 与密钥映射（支持多产品不同密钥）
- 启动时验证激活状态

### 3. 固件升级功能

**ESP32 自身 OTA 升级：**
- 接收固件数据并写入 OTA 分区
- 支持进度反馈和错误处理

**飞控固件升级 (通过 UART)：**
- STM ISP 协议支持 (`protocol/stmisp.c`)
- DFU 协议支持 (仅 ESP32-S3 + USB Host)
- 硬复位/软复位支持
- 全片擦除和写入
- 强刷模式（按键触发）

### 4. 数据端口抽象层 (`app/drivers/data_port/`)

统一接口 `sb_data_port_t`，支持：
- **BLE SPP** - Server/Client，双通道（CMD/VAL）
- **WiFi** - TCP/UDP socket，AP/STA 模式
- **UART** - 串口透传，支持可变波特率
- **ESP-NOW** - 一对多主从通信
- **USB Host** - CDC ACM 和 DFU 设备（仅 ESP32-S3）

### 5. LED 灯带控制 (`app/drivers/led_strip/`)

基于 WS2812 RGB 灯珠的状态指示系统：
- 双通道独立控制（RF 状态灯、电源/协议状态灯）
- 多种显示模式：常亮、闪烁、呼吸、流水
- 状态指示颜色：
  - 绿色 = BLE 连接
  - 白色 = WiFi AP 连接
  - 紫色 = WiFi STA 连接
  - 橙色 = 飞控通讯正常
  - 红色 = 飞控无数据/异常
  - 蓝色 = 正在升级固件
  - 黄色 = 激活成功

### 6. WiFi 管理模块 (`app/drivers/data_port/socket_inet/`)

- AP 模式：作为热点供手机连接
- STA 模式：连接路由器
- TCP/UDP 透传
- 多连接支持（最多 12 个 STA 设备）
- 自动重连机制

### 7. 自定义应用协议 (`app/drivers/sertrf/protocol/resend_protl.c`)

**支持的命令：**
- `RESEND_CMD_SET_PARAM` - 设置 WiFi/BLE 参数
- `RESEND_CMD_GET_PARAM` - 获取当前参数
- `RESEND_CMD_GET_MAC` - 获取加密 MAC 地址
- `RESEND_CMD_OTA_START/DATA/END` - ESP32 OTA 升级
- `RESEND_CMD_FC_ISP_START/DATA/END` - 飞控固件升级
- `RESEND_CMD_ERROR_CODE` - 错误码上报

### 8. 按键系统 (`app/button/` 和 `app/drivers/activate/activate_key.c`)

- 多按键检测（短按、长按、松开事件）
- 强刷模式触发（激活前按住按键）
- 模式切换控制

### 9. 配置存储系统

**板级配置：**
- 存储在自定义 Flash 分区
- GPIO 引脚定义、外设参数
- 生产厂商数据（License Code）

**应用配置：**
- 存储在 NVS
- WiFi 参数、BLE 名称、功能开关
- 激活标志位和 MAC 地址
- 版本控制和自动恢复默认值

### 10. 错误处理机制

**错误码定义：**
- OTA 相关：初始化失败、数据传输异常、结束异常
- 飞控 ISP 相关：协议识别失败、同步失败、写入失败、跳转失败
- 飞控 DFU 相关：类似 ISP 错误码

### 11. USB Host 功能 (仅 ESP32-S3)

- CDC ACM 设备识别和通信
- DFU 模式设备识别
- 飞控 DFU 固件升级
- 动态 USB 设备插入检测

## 产品变体说明

| 产品 ID | 描述 | 主要功能 |
|---------|------|----------|
| SERTRF | 串口转射频桥接 | 飞控透传、固件升级 |
| ACTIVATION | 工厂激活主机 | 接收设备广播并验证 |
| EXTESE | 信号扩展器 | 类似 SERTRF 功能 |
| SBDEMO | 演示板 | 开发测试用 |
