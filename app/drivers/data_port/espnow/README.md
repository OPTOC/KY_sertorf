# ESP-NOW One-to-Many 通信模块

## 简介

ESP-NOW One-to-Many 是基于 ESP-NOW 协议实现的一对多通信模块，支持 Master（主机）和 Slave（从机）两种角色，提供完整的生命周期管理、数据管道缓冲、回调机制等功能。

### 特性

- ✅ **完整的生命周期管理**: init → start → stop → deinit
- ✅ **防止队列溢出**: 延迟回调注册，防止 init 后队列溢出
- ✅ **数据管道缓冲**: 使用 `os_pipe_t` 缓存接收数据
- ✅ **标准数据端口接口**: 实现 `sb_data_port_t` 统一接口
- ✅ **数据回调机制**: Master 支持接收数据后自动触发回调
- ✅ **从机管理**: Master 自动管理从机列表，支持超时检测
- ✅ **可选周期广播**: Slave 可配置是否启用周期广播任务

## 架构

```
┌─────────────────────────────────────────────────────────────┐
│                        Application                          │
└──────────────────────┬──────────────────────────────────────┘
                       │ sb_data_port_t
┌──────────────────────▼──────────────────────────────────────┐
│                  ESP-NOW One-to-Many                        │
├──────────────────────┬──────────────────────────────────────┤
│      Master          │              Slave                    │
│  ┌──────────────┐   │   ┌──────────────────┐               │
│  │ Slave List   │   │   │ Pipe Buffer      │               │
│  │ (max: 20)    │   │   │ (2KB)            │               │
│  └──────────────┘   │   └──────────────────┘               │
│  ┌──────────────┐   │   ┌──────────────────┐               │
│  │ Data Callback│   │   │ Ordinary Task    │               │
│  │ (optional)   │   │   │ (optional)       │               │
│  └──────────────┘   │   └──────────────────┘               │
└──────────────────────┴──────────────────────────────────────┘
                       │ ESP-NOW Protocol
┌──────────────────────▼──────────────────────────────────────┐
│                    ESP-NOW Layer                            │
└─────────────────────────────────────────────────────────────┘
```

## 协议格式

```c
typedef struct {
    uint8_t protocol_version;     // 协议版本: 0xFA
    uint8_t device_type;          // 设备类型: 0x01(Master), 0x02(Slave)
    uint8_t msg_type;             // 消息类型
    uint16_t data_len;           // 数据长度
    uint8_t seq_num;             // 序列号
    uint8_t reserved[2];         // 保留字段
    uint8_t src_mac[6];          // 源MAC地址
} espnow_data_header_t;

#define ESPNOW_HEADER_LEN  16    // 协议头长度
#define ESPNOW_MAX_DATA_LEN  220 // 最大数据长度
```

---

## ESPNOW Master 使用指南

### 概述

Master（主机）负责：
- 管理从机列表（最多 20 个）
- 广播数据到所有从机
- 接收从机数据并写入管道（可选）
- 触发数据回调，支持向指定从机发送响应

### API 文档

#### 1. 初始化

```c
void espnow_master_init(bool enable_pipe_receive);
```

**参数:**
- `enable_pipe_receive`: 是否启用管道接收从机数据

**示例:**
```c
// 不启用管道接收（仅使用回调）
espnow_master_init(false);

// 启用管道接收（可以从管道读取数据）
espnow_master_init(true);
```

#### 2. 设置数据回调

```c
typedef esp_err_t (*espnow_send_func_t)(const uint8_t *dest_mac,
                                       espnow_msg_type_t msg_type,
                                       const uint8_t *data,
                                       uint16_t data_len);

typedef int (*espnow_slave_data_cb_t)(const uint8_t *mac_addr,
                                     const uint8_t *data,
                                     uint16_t len,
                                     void *user_data,
                                     espnow_send_func_t send_func);

void espnow_master_set_data_callback(espnow_slave_data_cb_t callback,
                                     void *user_data);
```

**回调函数参数:**
- `mac_addr`: 发送数据的从机 MAC 地址
- `data`: 接收到的数据（不包含协议头）
- `len`: 数据长度
- `user_data`: 用户自定义数据
- `send_func`: 发送函数指针，可用于向从机发送响应

**返回值:** 需要发送的数据长度，0 表示不发送

**示例:**
```c
// 回调函数实现
int slave_data_callback(const uint8_t *mac_addr,
                        const uint8_t *data,
                        uint16_t len,
                        void *user_data,
                        espnow_send_func_t send_func)
{
    // 处理从机数据
    SYS_LOG_INF("Received from slave: "MACSTR", len=%d", MAC2STR(mac_addr), len);

    // 使用 send_func 向该从机发送响应
    const char *response = "ACK";
    esp_err_t ret = send_func(mac_addr, ESPNOW_MSG_TYPE_DATA,
                             (const uint8_t *)response,
                             strlen(response) + 1);

    if (ret == ESP_OK) {
        return strlen(response) + 1;
    }
    return 0;
}

// 设置回调
espnow_master_set_data_callback(slave_data_callback, NULL);
```

#### 3. 启动/停止

```c
void espnow_master_start(void);
void espnow_master_stop(void);
```

#### 4. 绑定数据端口

```c
sb_data_port_t* espnow_master_bind_port(os_work_t *rx_resume_work);
```

**示例:**
```c
// 绑定数据端口
sb_data_port_t *port = espnow_master_bind_port(NULL);

// 启动端口
sb_data_port_start(port);

// 广播数据
sb_data_port_write(port, "Hello Slaves", 13, 1000);

// 如果启用了管道接收，可以读取从机数据
uint8_t buffer[128];
int len = sb_data_port_read(port, buffer, sizeof(buffer), 1000);
```

#### 5. 反初始化

```c
void espnow_master_deinit(void);
```

### 完整使用示例

```c
#include "espnow_onetomany_master.h"

// 数据回调函数
int my_slave_callback(const uint8_t *mac_addr,
                      const uint8_t *data,
                      uint16_t len,
                      void *user_data,
                      espnow_send_func_t send_func)
{
    // 处理从机数据
    SYS_LOG_INF("Received: %.*s from "MACSTR, len, data, MAC2STR(mac_addr));

    // 向从机发送响应
    const char *response = "OK";
    send_func(mac_addr, ESPNOW_MSG_TYPE_DATA,
            (const uint8_t *)response, strlen(response) + 1);

    return strlen(response) + 1;
}

void app_main(void)
{
    // 1. 初始化 Master（不启用管道接收，仅使用回调）
    espnow_master_init(false);

    // 2. 设置数据回调
    espnow_master_set_data_callback(my_slave_callback, NULL);

    // 3. 启动
    espnow_master_start();

    // 4. 绑定数据端口
    sb_data_port_t *port = espnow_master_bind_port(NULL);
    sb_data_port_start(port);

    // 5. 周期性广播数据
    while (1) {
        const char *msg = "Hello from Master";
        sb_data_port_write(port, msg, strlen(msg) + 1, 1000);
        os_thread_sleep(1000);
    }
}
```

### 从机管理

Master 自动管理从机列表，包括：

- **自动添加**: 收到新的从机数据时自动添加
- **超时检测**: 10 秒未收到数据自动移除
- **最大数量**: 最多支持 20 个从机

```c
// 获取从机数量
int slave_count = s_espnow_master.s_slave_count;

// 获取从机信息
for (int i = 0; i < slave_count; i++) {
    slave_info_t *slave = &s_espnow_master.s_slaves[i];
    SYS_LOG_INF("Slave %d: "MACSTR, i, MAC2STR(slave->mac_addr));
}
```

---

## ESPNOW Slave 使用指南

### 概述

Slave（从机）负责：
- 接收 Master 广播数据
- 将接收到的数据写入管道
- 周期性广播数据（可选）
- 通过数据端口接口读取/发送数据

### API 文档

#### 1. 初始化

```c
void espnow_slave_init(bool enable_ordinary_task);
```

**参数:**
- `enable_ordinary_task`: 是否启用周期广播任务

**示例:**
```c
// 不启用周期广播（纯数据接收）
espnow_slave_init(false);

// 启用周期广播（每秒发送一次数据）
espnow_slave_init(true);
```

#### 2. 启动/停止

```c
void espnow_slave_start(void);
void espnow_slave_stop(void);
```

#### 3. 绑定数据端口

```c
sb_data_port_t* espnow_slave_bind_port(os_work_t *rx_resume_work);
```

**示例:**
```c
// 绑定数据端口
sb_data_port_t *port = espnow_slave_bind_port(NULL);

// 启动端口
sb_data_port_start(port);

// 读取 Master 发送的数据
uint8_t buffer[128];
int len = sb_data_port_read(port, buffer, sizeof(buffer), 1000);

// 发送数据到 Master
sb_data_port_write(port, "Hello Master", 13, 1000);
```

#### 4. 反初始化

```c
void espnow_slave_deinit(void);
```

### 完整使用示例

```c
#include "espnow_onetomany_slave.h"

void app_main(void)
{
    // 1. 初始化 Slave（不启用周期广播）
    espnow_slave_init(false);

    // 2. 启动
    espnow_slave_start();

    // 3. 绑定数据端口
    sb_data_port_t *port = espnow_slave_bind_port(NULL);
    sb_data_port_start(port);

    // 4. 接收 Master 数据并响应
    uint8_t buffer[128];
    while (1) {
        int len = sb_data_port_read(port, buffer, sizeof(buffer), 1000);
        if (len > 0) {
            SYS_LOG_INF("Received from Master: %.*s", len, buffer);

            // 发送响应
            const char *response = "Slave ACK";
            sb_data_port_write(port, response, strlen(response) + 1, 1000);
        }
    }
}
```

---

## 生命周期管理

### 状态转换

```
未初始化
   │
   ├─[init]──────> 已初始化
   │                    │
   │                    ├─[start]──> 运行中
   │                    │              │
   │                    │              ├─[stop]───> 已初始化
   │                    │              │              │
   │                    │              └─[deinit]────┘
   │                    │
   │                    └─[deinit]────┘
   │
   └─[deinit]──────────────────────────> 未初始化
```

### 规则

1. **init 后才能 start**: 未初始化调用 start 会失败
2. **stop 后可以 start**: 暂停后可以重新启动
3. **deinit 后不能 start**: 必须重新 init 才能 start
4. **deinit 前自动 stop**: 如果正在运行，会先自动 stop

---

## 数据端口接口

### 统一接口

Master 和 Slave 都实现了标准的 `sb_data_port_t` 接口：

```c
typedef struct {
    int (*start)(sb_data_port_t *port);
    int (*stop)(sb_data_port_t *port);
    int (*write)(sb_data_port_t *port, const void *data, uint32_t size);
    int (*read)(sb_data_port_t *port, void *buffer, uint32_t length);
    bool (*is_started)(sb_data_port_t *port);
    uint32_t (*get_rx_length)(sb_data_port_t *port);
} sb_data_port_vtable_t;
```

### 接口使用

```c
// 1. 绑定端口
sb_data_port_t *port = espnow_xxx_bind_port(NULL);

// 2. 启动端口
sb_data_port_start(port);

// 3. 写数据
sb_data_port_write(port, data, size, timeout_ms);

// 4. 读数据
int len = sb_data_port_read(port, buffer, size, timeout_ms);

// 5. 获取可读长度
uint32_t rx_len = sb_data_port_get_rx_length(port);

// 6. 停止端口
sb_data_port_stop(port);
```

---

## 配置参数

### ESPNOW 配置

```c
#define ESPNOW_CHANNEL              1       // WiFi 信道
#define ESPNOW_WIFI_MODE            WIFI_MODE_STA
#define ESPNOW_WIFI_IF              WIFI_IF_STA
#define ESPNOW_PROTOCOL_VERSION     0xFA    // 协议版本
#define ESPNOW_QUEUE_SIZE           10      // 事件队列大小
#define ESPNOW_MAX_DATA_LEN         220     // 最大数据长度
```

### Master 配置

```c
#define MAX_SLAVES                  20      // 最大从机数量
#define SLAVE_TIMEOUT_SEC           10      // 从机超时时间（秒）
#define PIPE_BUFFER_SIZE            2048    // 管道缓冲区大小（2KB）
```

### Slave 配置

```c
#define BroadcastCycle              1000    // 广播周期（毫秒）
#define PIPE_BUFFER_SIZE            2048    // 管道缓冲区大小（2KB）
```

---

## 常见问题

### 1. 广播发送失败（错误码 12393）

**问题**: `esp_now_send failed: 12393`

**原因**: 未添加广播 peer

**解决**: 已在 `espnow_init()` 中自动添加广播 peer

### 2. 队列溢出

**问题**: init 后 start 前收到数据导致队列溢出

**解决**: 延迟回调注册，在 start 时才注册回调函数

### 3. 无法接收数据

**问题**: `sb_data_port_read()` 返回 0

**原因**:
- Master: `enable_pipe_receive` 设置为 `false`
- Slave: 管道未启用或数据未写入

**解决**: 检查 init 参数配置

### 4. 从机超时被移除

**问题**: 从机连接后 10 秒被移除

**原因**: 从机未周期性发送数据

**解决**: 从机启用 `Ordinary_task` 或周期性发送数据

---

## 性能参数

| 参数 | 值 | 说明 |
|-----|---|-----|
| 最大从机数 | 20 | Master 支持的最大从机数量 |
| 从机超时 | 10 秒 | 未收到数据自动移除 |
| 最大数据长度 | 220 字节 | 单次发送最大数据量 |
| 管道缓冲区 | 2 KB | 接收数据缓冲区大小 |
| 事件队列 | 10 | 事件队列深度 |
| 广播周期 | 1000 ms | Slave 周期广播间隔 |

---

## 许可证

MIT License

---

## 更新日志

### v1.0.0 (2024-01-21)
- ✅ 实现完整的生命周期管理
- ✅ 添加数据管道缓冲功能
- ✅ 实现标准数据端口接口
- ✅ 添加数据回调机制
- ✅ 支持从机管理和超时检测
- ✅ 支持可选周期广播
