# ESP-NOW One-to-Many 快速入门

## 5 分钟快速开始

### 场景 1: 简单的 Master-Slave 通信

#### Slave 端代码

```c
#include "espnow_onetomany_slave.h"

void app_main(void)
{
    // 初始化（不启用周期广播）
    espnow_slave_init(false);

    // 启动
    espnow_slave_start();

    // 绑定数据端口
    sb_data_port_t *port = espnow_slave_bind_port(NULL);
    sb_data_port_start(port);

    // 接收循环
    uint8_t buffer[128];
    while (1) {
        int len = sb_data_port_read(port, buffer, sizeof(buffer), 100);
        if (len > 0) {
            printf("Received: %.*s\n", len, buffer);
        }
    }
}
```

#### Master 端代码

```c
#include "espnow_onetomany_master.h"

void app_main(void)
{
    // 初始化（不启用管道接收）
    espnow_master_init(false);

    // 启动
    espnow_master_start();

    // 绑定数据端口
    sb_data_port_t *port = espnow_master_bind_port(NULL);
    sb_data_port_start(port);

    // 广播数据
    while (1) {
        const char *msg = "Hello Slaves";
        sb_data_port_write(port, msg, strlen(msg) + 1, 1000);
        os_thread_sleep(1000);
    }
}
```

---

### 场景 2: 带回调的双向通信

#### Master 端（带回调）

```c
#include "espnow_onetomany_master.h"

// 数据回调函数
int on_slave_data(const uint8_t *mac_addr,
                  const uint8_t *data,
                  uint16_t len,
                  void *user_data,
                  espnow_send_func_t send_func)
{
    printf("Received from slave: %.*s\n", len, data);

    // 响应从机
    const char *response = "ACK";
    send_func(mac_addr, ESPNOW_MSG_TYPE_DATA,
             (const uint8_t *)response, strlen(response) + 1);

    return strlen(response) + 1;
}

void app_main(void)
{
    espnow_master_init(false);
    espnow_master_set_data_callback(on_slave_data, NULL);
    espnow_master_start();

    sb_data_port_t *port = espnow_master_bind_port(NULL);
    sb_data_port_start(port);

    // 周期性广播
    while (1) {
        sb_data_port_write(port, "PING", 5, 1000);
        os_thread_sleep(5000);
    }
}
```

#### Slave 端（响应）

```c
#include "espnow_onetomany_slave.h"

void app_main(void)
{
    espnow_slave_init(false);
    espnow_slave_start();

    sb_data_port_t *port = espnow_slave_bind_port(NULL);
    sb_data_port_start(port);

    uint8_t buffer[128];
    while (1) {
        int len = sb_data_port_read(port, buffer, sizeof(buffer), 100);
        if (len > 0) {
            printf("Received: %.*s\n", len, buffer);

            // 发送响应
            sb_data_port_write(port, "PONG", 5, 1000);
        }
    }
}
```

---

### 场景 3: 使用管道接收

#### Master 端

```c
#include "espnow_onetomany_master.h"

void app_main(void)
{
    // 启用管道接收
    espnow_master_init(true);
    espnow_master_start();

    sb_data_port_t *port = espnow_master_bind_port(NULL);
    sb_data_port_start(port);

    // 从管道读取从机数据
    uint8_t buffer[128];
    while (1) {
        uint32_t rx_len = sb_data_port_get_rx_length(port);
        if (rx_len > 0) {
            int len = sb_data_port_read(port, buffer, sizeof(buffer), 0);
            if (len > 0) {
                printf("Read from pipe: %.*s\n", len, buffer);
            }
        }

        // 周期性广播
        static uint32_t last_broadcast = 0;
        if (os_get_sys_time() - last_broadcast > 1000) {
            sb_data_port_write(port, "Broadcast", 10, 1000);
            last_broadcast = os_get_sys_time();
        }

        os_thread_sleep(10);
    }
}
```

---

## 常用代码片段

### 检查运行状态

```c
// Master
if (espnow_master_is_running()) {
    printf("Master is running\n");
}

// Slave
if (espnow_slave_is_running()) {
    printf("Slave is running\n");
}
```

### 发送不同类型的数据

```c
// 发送字符串
const char *msg = "Hello";
sb_data_port_write(port, msg, strlen(msg) + 1, 1000);

// 发送二进制数据
uint8_t data[32];
// ... 填充数据 ...
sb_data_port_write(port, data, sizeof(data), 1000);

// 发送结构体
typedef struct {
    int id;
    float value;
} sensor_data_t;

sensor_data_t sensor = { .id = 1, .value = 25.5 };
sb_data_port_write(port, &sensor, sizeof(sensor), 1000);
```

### 非阻塞读取

```c
uint8_t buffer[128];
int len = sb_data_port_read(port, buffer, sizeof(buffer), 0);  // timeout=0
if (len > 0) {
    // 处理数据
}
```

### 获取可读数据长度

```c
uint32_t rx_len = sb_data_port_get_rx_length(port);
if (rx_len > 0) {
    printf("There are %d bytes to read\n", rx_len);
}
```

---

## 编译配置

### CMakeLists.txt

```cmake
idf_component_register(SRCS "espnow_onetomany.c"
                             "espnow_onetomany_master.c"
                             "espnow_onetomany_slave.c"
                       INCLUDE_DIRS "."
                       REQUIRES driver espnow nvs_flash fatfs)
```

### 主程序 CMakeLists.txt

```cmake
idf_component_register(SRCS "app_main.c"
                       INCLUDE_DIRS "."
                       REQUIRES espnow_onetomany)
```

---

## 调试技巧

### 启用调试日志

```c
// 在 app_main() 之前
#define SYS_LOG_LEVEL SYS_LOG_LEVEL_DEBUG
```

### 查看 ESPNOW 事件

```c
// 在回调中添加日志
static void espnow_recv_cb(const esp_now_recv_info_t *recv_info,
                           const uint8_t *data, int len)
{
    SYS_LOG_DBG("Received: %d bytes from "MACSTR, len, MAC2STR(recv_info->src_addr));
    // ...
}
```

### 监控从机状态

```c
extern espnow_onetomany_master_t s_espnow_master;

void print_slave_status(void)
{
    printf("Total slaves: %d\n", s_espnow_master.s_slave_count);
    for (int i = 0; i < s_espnow_master.s_slave_count; i++) {
        slave_info_t *slave = &s_espnow_master.s_slaves[i];
        printf("  [%d] "MACSTR" %s\n",
               i, MAC2STR(slave->mac_addr),
               slave->is_active ? "active" : "inactive");
    }
}
```

---

## 故障排查

### 问题 1: 无法发送数据

**检查清单:**
- [ ] 是否调用了 `espnow_xxx_start()`
- [ ] 是否绑定了数据端口 `espnow_xxx_bind_port()`
- [ ] 是否启动了端口 `sb_data_port_start(port)`

### 问题 2: 无法接收数据

**检查清单:**
- [ ] Master: `enable_pipe_receive` 是否为 `true`
- [ ] Slave: 管道是否创建成功
- [ ] 是否在接收循环中调用 `sb_data_port_read()`

### 问题 3: 从机频繁掉线

**解决方法:**
```c
// Slave 启用周期广播，保持连接
espnow_slave_init(true);  // enable_ordinary_task = true
```

---

## 下一步

- 📖 阅读完整文档: [README.md](README.md)
- 🔧 查看示例代码: `examples/` 目录
- 💬 提交问题: GitHub Issues
