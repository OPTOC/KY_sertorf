# FZ235 电子负载设备驱动需求文档

## 一、产品概述

### 1.1 设备描述
FZ235 是一款基于串口通信的可编程直流电子负载仪，用于电池放电测试、电源测试等场景。设备通过 UART 接收控制命令，并定时回传实时测试数据。

### 1.2 核心功能
- **负载控制**：开启/关闭负载功能
- **参数设置**：电流、电压保护阈值、过流保护、过功率保护
- **保护功能**：欠压保护(LVP)、过压保护(OVP)、过流保护(OCP)、过功率保护(OPP)
- **容量限制**：最大放电容量(OAH)、最大放电时间(OHP)
- **实时监控**：定时上传电压、电流、容量等数据

## 二、通信协议规范

### 2.1 物理层
- **接口类型**：UART
- **波特率**：9600 (默认，可配置)
- **数据位**：8
- **停止位**：1
- **校验位**：无
- **流控制**：无

### 2.2 命令格式
所有命令均以字符串形式发送，**无需添加换行符**（`\r\n`）。

| 命令 | 格式 | 说明 | 返回值 |
|------|------|------|--------|
| 开启上传 | `start` | 设备开始定时上传数据 | success / fail |
| 关闭上传 | `stop` | 设备停止定时上传数据 | success / fail |
| 开启负载 | `on` | 开启负载功能，设备开始工作 | success / fail |
| 关闭负载 | `off` | 关闭负载功能，设备停止工作 | success / fail |
| 设置电流 | `x.xxA` | 设置负载电流，单位：安培 | success / fail |
| 欠压保护 | `LVP:xx.x` | 设置欠压保护阈值，单位：伏特 | success / fail |
| 过压保护 | `OVP:xx.x` | 设置过压保护阈值，单位：伏特 | success / fail |
| 过流保护 | `OCP:x.xx` | 设置过流保护阈值，单位：安培 | success / fail |
| 过功率保护 | `OPP:xx.xx` | 设置过功率保护阈值，单位：瓦特 | success / fail |
| 最大容量 | `OAH:x.xxx` | 设置最大放电容量，单位：Ah | success / fail |
| 最大时间 | `OHP:xx:xx` | 设置最大放电时间，格式：时:分 | success / fail |
| 读取参数 | `read` | 读取当前设备参数设置 | 参数列表 |

### 2.3 上传数据格式
设备在 `start` 命令后会定时上传数据，格式为：
```
xx.xxV,x.xxA,x.xxxAh,xx.xxW
```
示例：`12.50V,1.500A,0.500Ah,18.75W`

| 字段 | 说明 | 单位 |
|------|------|------|
| xx.xxV | 当前电压 | V (伏特) |
| x.xxA | 当前电流 | A (安培) |
| x.xxxAh | 累计容量 | Ah (安时) |
| xx.xxW | 当前功率 | W (瓦特) |

### 2.4 响应格式
- **成功**：`success` (不区分大小写)
- **失败**：`fail` (不区分大小写)

### 2.5 错误反馈
当触发保护的，会定时发送(OVP/OCP/OPP/LVP/OAH/OHP/OTP)

## 三、软件架构设计

### 3.1 文件结构
```
app/drivers/extern_device/
├── fz235/
│   ├── fz235.h                  # 驱动头文件，定义API接口
│   ├── fz235.c                  # 驱动实现
│   ├── fz235_shell.h            # Shell命令头文件
│   └── fz235_shell.c            # Shell命令实现
└── FZ235_device_demand.md       # 本需求文档
```

### 3.2 核心数据结构

#### 3.2.1 设备实例结构
```c
typedef struct fz235_device_s fz235_device_t;

struct fz235_device_s {
    // 设备标识
    uint8_t device_id;                      // 设备ID（支持多设备）

    // 通信接口
    sb_data_port_t *data_port;              // 数据端口（UART）

    // 工作队列
    os_work_t rx_work;                      // 接收数据处理任务

    // 状态标志
    bool is_initialized;                    // 初始化标志
    bool is_uploading;                      // 上传使能标志

    // 实时数据
    struct {
        float voltage;                      // 电压 (V)
        float current;                      // 电流 (A)
        float capacity;                     // 容量 (Ah)
        float power;                        // 功率 (W)
    } realtime_data;

    // 保护参数
    struct {
        float lvp;                          // 欠压保护 (V)
        float ovp;                          // 过压保护 (V)
        float ocp;                          // 过流保护 (A)
        float opp;                          // 过功率保护 (W)
        float oah;                          // 最大容量 (Ah)
        uint16_t ohp_hour;                  // 最大时间-小时
        uint16_t ohp_min;                   // 最大时间-分钟
    } protection;

    // 回调函数
    void (*data_callback)(fz235_device_t *device, void *user_data);
    void *callback_user_data;
};
```

#### 3.2.2 配置结构
```c
typedef struct {
    uint8_t uart_num;                       // UART端口号 (1, 2)
    uint32_t baudrate;                      // 波特率
    int tx_pin;                             // 发送引脚
    int rx_pin;                             // 接收引脚
    uint16_t buffer_size;                   // 接收缓冲区大小
    uint8_t frame_timeout_ms;               // 帧超时时间
} fz235_config_t;
```

### 3.3 API 接口定义

#### 3.3.1 初始化与控制
```c
/**
 * @brief 初始化 FZ235 设备
 * @param device 设备实例指针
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
 * @brief 启动设备
 * @param device 设备实例指针
 * @return 0=成功, <0=失败
 */
int fz235_start(fz235_device_t *device);

/**
 * @brief 停止设备
 * @param device 设备实例指针
 * @return 0=成功, <0=失败
 */
int fz235_stop(fz235_device_t *device);
```

#### 3.3.2 命令发送
```c
/**
 * @brief 发送命令并等待响应
 * @param device 设备实例指针
 * @param cmd 命令字符串
 * @param timeout_ms 超时时间
 * @return 0=成功响应, <0=失败或超时
 */
int fz235_send_command(fz235_device_t *device, const char *cmd, uint32_t timeout_ms);

/**
 * @brief 快捷命令宏
 */
#define fz235_cmd_start(dev)        fz235_send_command(dev, "start", 500)
#define fz235_cmd_stop(dev)         fz235_send_command(dev, "stop", 500)
#define fz235_cmd_on(dev)           fz235_send_command(dev, "on", 500)
#define fz235_cmd_off(dev)          fz235_send_command(dev, "off", 500)
```

#### 3.3.3 参数设置
```c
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
```

#### 3.3.4 数据获取
```c
/**
 * @brief 读取设备参数
 * @param device 设备实例指针
 * @return 0=成功, <0=失败
 */
int fz235_read_params(fz235_device_t *device);

/**
 * @brief 获取实时数据
 * @param device 设备实例指针
 * @return 实时数据结构体指针
 */
const fz235_realtime_data_t* fz235_get_realtime_data(fz235_device_t *device);

/**
 * @brief 设置数据回调函数
 * @param device 设备实例指针
 * @param callback 回调函数指针
 * @param user_data 用户数据
 */
void fz235_set_callback(fz235_device_t *device,
                        void (*callback)(fz235_device_t *, void *),
                        void *user_data);
```

### 3.4 多设备管理

#### 3.4.1 设备管理器
```c
#define FZ235_MAX_DEVICES  4   // 最大支持设备数量

typedef struct {
    fz235_device_t devices[FZ235_MAX_DEVICES];
    uint8_t device_count;
    os_mutex_t lock;
} fz235_device_manager_t;

/**
 * @brief 初始化设备管理器
 */
void fz235_manager_init(void);

/**
 * @brief 注册新设备
 * @param config 设备配置
 * @return 设备ID，<0表示失败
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
```

## 四、Shell 命令设计

### 4.1 命令结构
```
fz235 <sub-command> [arguments...]
```

### 4.2 子命令列表

| 命令 | 参数 | 说明 |
|------|------|------|
| `init <uart> <tx> <rx>` | UART号, TX引脚, RX引脚 | 初始化设备 |
| `deinit <id>` | 设备ID | 反初始化设备 |
| `start <id>` | 设备ID | 启动设备（开启上传） |
| `stop <id>` | 设备ID | 停止设备（关闭上传） |
| `on <id>` | 设备ID | 开启负载 |
| `off <id>` | 设备ID | 关闭负载 |
| `set-current <id> <value>` | 设备ID, 电流值(A) | 设置负载电流 |
| `set-lvp <id> <value>` | 设备ID, 电压值(V) | 设置欠压保护 |
| `set-ovp <id> <value>` | 设备ID, 电压值(V) | 设置过压保护 |
| `set-ocp <id> <value>` | 设备ID, 电流值(A) | 设置过流保护 |
| `set-opp <id> <value>` | 设备ID, 功率值(W) | 设置过功率保护 |
| `set-oah <id> <value>` | 设备ID, 容量值(Ah) | 设置最大容量 |
| `set-ohp <id> <hh:mm>` | 设备ID, 时间(时:分) | 设置最大放电时间 |
| `read <id>` | 设备ID | 读取参数设置 |
| `status <id>` | 设备ID | 显示设备状态和实时数据 |
| `list` | - | 列出所有设备 |

### 4.3 使用示例
```shell
# 初始化设备0，使用UART1，TX=GPIO17, RX=GPIO18
fz235 init 0 17 18

# 启动设备0
fz235 start 0

# 设置负载电流为1.5A
fz235 set-current 0 1.5

# 开启负载
fz235 on 0

# 查看状态
fz235 status 0

# 关闭负载
fz235 off 0
```

## 五、实现要求

### 5.1 代码规范
1. **命名规范**：
   - 文件名：小写 + 下划线 (fz235_device.c)
   - 函数名：小写 + 下划线，前缀 `fz235_`
   - 类型名：小写 + 下划线，后缀 `_t`
   - 宏定义：大写 + 下划线，前缀 `FZ235_`

2. **头文件保护**：使用 `#pragma once`

3. **日志规范**：
   ```c
   #define CONFIG_SYS_LOG_LEVEL SYS_LOG_LEVEL_INF
   #define SYS_LOG_DOMAIN "FZ235"
   #include "sys_log.h"

   SYS_LOG_INF("Device %d initialized", device_id);
   SYS_LOG_ERR("Failed to send command: %d", ret);
   ```

4. **错误处理**：
   - 所有公共API返回值：0=成功，负数=错误码
   - 使用 `errno` 风格定义错误码
   - 关键操作失败时记录日志

### 5.2 可移植性要求
1. 依赖于 `sb_data_port` 抽象层，不直接调用 UART 驱动
2. 使用 `os_*` 抽象层进行RTOS操作
3. 硬件相关配置通过参数传入，不硬编码

### 5.3 线程安全
1. 多设备访问使用互斥锁保护
2. 数据回调函数中避免耗时操作
3. Shell命令与数据接收分离处理

### 5.4 内存管理
1. 设备实例由调用者分配（支持静态分配）
2. 内部动态内存需在deinit时释放
3. 避免内存泄漏和碎片

## 六、单元测试要求

### 6.1 测试场景
1. **基本功能测试**：
   - 设备初始化/反初始化
   - 命令发送与响应验证
   - 参数设置与读取

2. **多设备测试**：
   - 同时初始化多个设备
   - 独立控制各设备
   - 设备切换功能

3. **异常测试**：
   - 超时处理
   - 无效参数处理
   - 通信中断恢复

4. **压力测试**：
   - 长时间运行
   - 频繁命令发送
   - 大数据量接收

### 6.2 测试方法
1. 通过 Shell 命令手动测试
2. 可选：编写自动化测试脚本
3. 使用 `idf.py build` 编译验证
4. 实际硬件连接测试

## 七、编译验证

### 7.1 CMakeLists.txt 配置
需要在 `app/CMakeLists.txt` 中添加：
```cmake
# External Device Drivers
set(EXTERN_DEVICE_INC_DIRS
    ${EXTERN_DEVICE_INC_DIRS}
    ${CMAKE_CURRENT_SOURCE_DIR}/drivers/extern_device/fz235
)
set(EXTERN_DEVICE_SRCS
    ${EXTERN_DEVICE_SRCS}
    ${CMAKE_CURRENT_SOURCE_DIR}/drivers/extern_device/fz235/fz235.c
    ${CMAKE_CURRENT_SOURCE_DIR}/drivers/extern_device/fz235/fz235_shell.c
)
```

### 7.2 编译命令
```bash
idf.py build
```

### 7.3 验证清单
- [ ] 编译无警告
- [ ] 编译无错误
- [ ] 固件大小在合理范围内
- [ ] Shell命令注册成功
- [ ] 实际硬件功能正常

## 八、参考文件

1. `app/drivers/key_sys/key_sys_shell.c` - Shell命令实现参考
2. `app/drivers/data_port/ble_spp/ble_spp_server_shell.c` - 数据端口使用参考
3. `app/drivers/data_port/uart/uart_port.h` - UART数据端口接口
4. `app/drivers/data_port/sb_data_port.h` - 统一数据端口抽象

## 九、版本历史

| 版本 | 日期 | 作者 | 说明 |
|------|------|------|------|
| v1.0 | 2026-03-30 | - | 初始版本 |

## 十、附录

### 10.1 硬件连接示例
```
ESP32          FZ235
------         ------
GPIO17 (TX) --> RX
GPIO18 (RX) <-- TX
GND      ---> GND
```

### 10.2 典型应用流程
```
1. 上电初始化：fz235_init()
2. 配置保护参数：fz235_set_lvp/ovp/ocp/opp/oah/ohp()
3. 设置负载电流：fz235_set_current()
4. 开启数据上传：fz235_cmd_start()
5. 开启负载：fz235_cmd_on()
6. 监控实时数据：通过回调函数获取
7. 结束测试：fz235_cmd_off() -> fz235_cmd_stop()
```
