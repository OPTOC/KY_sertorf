# CH9434M SPI转4路UART 驱动需求文档

## 一、芯片概述

### 1.1 芯片描述
CH9434M 是南京沁恒微电子推出的一款 SPI 转四串口芯片，通过 SPI 接口扩展出 4 路独立的 UART 接口。ESP32 通过 SPI 与 CH9434M 通信，从而间接控制 4 路 UART 端口。

### 1.2 主要特性
- **接口**: SPI (支持最高 15MHz)
- **串口数量**: 4 路独立 UART
- **波特率**: 支持最高 921600 bps（取决于晶振）
- **数据位**: 5, 6, 7, 8 位
- **停止位**: 1, 2 位
- **校验位**: 无校验、奇校验、偶校验
- **FIFO**: 每路 UART 有 256 字节 FIFO
- **工作电压**: 3.3V
- **封装**: SOP-16

### 1.3 引脚定义
| 引脚 | 名称 | 功能 |
|------|------|------|
| 1 | VCC | 电源 (3.3V) |
| 2 | GND | 地 |
| 3 | SPI_SCK | SPI 时钟输入 |
| 4 | SPI_MOSI | SPI 数据输入 |
| 5 | SPI_MISO | SPI 数据输出 |
| 6 | SPI_CS | SPI 片选 |
| 7 | INT# | 中断输出（低有效）|
| 8 | RST# | 复位输入（低有效）|
| 9-16 | UART0-RX/TX, UART1-RX/TX, UART2-RX/TX, UART3-RX/TX | 四路 UART 端口 |

---

## 二、硬件连接

### 2.1 ESP32-S3 与 CH9434M 连接

| ESP32-S3 | CH9434M | 说明 |
|----------|---------|------|
| GPIO17 | SPI_SCK (引脚3) | SPI 时钟 |
| GPIO18 | SPI_CS (引脚6) | SPI 片选 |
| GPIO16 | SPI_MOSI (引脚4) | SPI 主输出从输入 |
| GPIO15 | SPI_MISO (引脚5) | SPI 主输入从输出 |
| - | INT# (引脚7) | 中断（可选，暂不使用） |
| - | RST# (引脚8) | 复位（接上拉电阻） |
| - | VCC (引脚1) | 3.3V |
| - | GND (引脚2) | 地 |

### 2.2 ESP32-S3 与 CH9434M 扩展 UART 的连接

| CH9434M | 连接目标 | 说明 |
|---------|----------|------|
| UART0_RX/TX | ttyACM0 (USB虚拟串口) | 调试/日志输出 |
| UART1_RX/TX | (预留) | - |
| UART2_RX/TX | (预留) | - |
| UART3_RX/TX | (预留) | - |

> **说明**: CH9434M 的 UART0 经由 USB 转串口芯片（如 CH340）连接到 ESP32-S3 的 /dev/ttyACM0，实现日志输出功能。

### 2.3 SPI 配置参数
```c
#define CH9434_SPI_HOST         SPI2_HOST      // 使用 SPI2
#define CH9434_SPI_FREQ          10000000       // 10MHZ   （太高会导致模块识别不到）
#define CH9434_SPI_MODE          0              // SPI mode 0 (CPOL=0, CPHA=0)
#define CH9434_SPI_BIT_ORDER     SPI_MASTER_BIT_MSB  // MSB first

#define CH9434_PIN_SCK           17
#define CH9434_PIN_MOSI          16
#define CH9434_PIN_MISO          15
#define CH9434_PIN_CS            18
```

---

## 三、SPI 通信协议

### 3.1 SPI 工作模式
- **模式**: SPI mode 0 (CPOL=0, CPHA=0)
- **位序**: MSB first
- **时钟频率**: 最大 15MHz，建议使用 10MHz 以保证通信稳定
- **片选**: 软件控制，低电平有效

### 3.2 寄存器映射

CH9434M 通过寄存器进行配置和控制，所有寄存器均通过 SPI 访问。

#### 3.2.1 寄存器地址
| 地址 | 名称 | 说明 | 读/写 |
|------|------|------|--------|
| 全局寄存器 | | | |
| 0x41 | CH9434_REG_TNOW_CTRL | TNOW 控制寄存器 | R/W |
| 0x42 | CH9434_REG_FIFO_CTRL | FIFO 控制寄存器（选择通道） | R/W |
| 0x43 | CH9434_REG_FIFO_CNT_L | FIFO 计数低字节 | R |
| 0x44 | CH9434_REG_FIFO_CNT_H | FIFO 计数高字节 | R |
| 0x48 | CH9434_REG_CLK_CTRL | 时钟控制寄存器 | R/W |
| 0x4A | CH9434_REG_SLEEP | 低功耗模式寄存器 | R/W |
| 0x50-0x53 | CH9434_REG_GPIO_FUNC_EN(0-3) | GPIO 功能使能 | R/W |
| 0x54-0x57 | CH9434_REG_GPIO_DIR(0-3) | GPIO 方向设置 | R/W |
| 0x58-0x5B | CH9434_REG_GPIO_PU(0-3) | GPIO 上拉设置 | R/W |
| 0x5C-0x5F | CH9434_REG_GPIO_PD(0-3) | GPIO 下拉设置 | R/W |
| 0x60-0x63 | CH9434_REG_GPIO_VAL(0-3) | GPIO 电平值 | R/W |
| UART 寄存器（每个通道 base+0x10*ch, ch=0-3） | | | |
| base+0x00 | CH9434_REG_RBR/THR | 接收/发送缓冲寄存器 | R/W |
| base+0x01 | CH9434_REG_IER | 中断使能寄存器 | R/W |
| base+0x02 | CH9434_REG_IIR/FCR | 中断识别/FIFO 控制 | R/W |
| base+0x03 | CH9434_REG_LCR | 线路控制寄存器 | R/W |
| base+0x04 | CH9434_REG_MCR | Modem 控制寄存器 | R/W |
| base+0x05 | CH9434_REG_LSR | 线路状态寄存器 | R |
| base+0x06 | CH9434_REG_MSR | Modem 状态寄存器 | R |
| base+0x07 | CH9434_REG_SCR | 用户自定义寄存器 | R/W |
| DLAB=1 时访问 | | | |
| base+0x00 | CH9434_REG_DLL | 除数锁存低字节 | R/W |
| base+0x01 | CH9434_REG_DLM | 除数锁存高字节 | R/W |

#### 3.2.2 全局控制寄存器 (0x01/CTR)
| Bit | 名称 | 说明 |
|-----|------|------|
| 7 | PLL_EN | PLL 倍频使能 |
| 6 | XT_EN | 外部晶振使能 |
| 5 | XT_POWER | 晶振电源控制 |
| 4-0 | DIV_NUM | 分频系数 |

#### 3.2.3 时钟控制说明
```
CH9434 芯片时钟架构：
- 外部晶振范围: 24MHz - 36MHz
- 默认内部时钟: 32MHz
- PLL 倍频系数: 15（固定）
- 串口基准时钟: 系统主频 / 8

时钟模式配置（通过 0x48 寄存器）:
| 模式 | 配置 | 系统频率 |
|------|------|----------|
| 内部 32M | PLL_EN=0, XT_EN=0 | 32MHz |
| 外部晶振直用 | PLL_EN=0, XT_EN=1 | osc_freq |
| 内部 32M + PLL | PLL_EN=1, XT_EN=0 | 480MHz/DIV |
| 外部晶振 + PLL | PLL_EN=1, XT_EN=1 | osc_freq*15/DIV |

当前配置：外部 32MHz 晶振 + PLL，分频 13
→ 系统主频 = 32MHz * 15 / 13 = 36.92MHz
→ 串口基准时钟 = 36.92MHz / 8 = 4.615MHz
→ 波特率分频系数 = 10 * 4.615MHz / 8 / baudrate = 921600/baudrate
```

#### 3.2.4 线路控制寄存器 LCR (每个通道, base+0x03)
| Bit | 名称 | 说明 |
|-----|------|------|
| 7 | DLAB | 除数锁存访问位 |
| 6 | BRK | 中止位设置 |
| 5-4 | SP | 奇偶校验类型 |
| 3 | PEN | 奇偶校验使能 |
| 2 | STOP | 停止位，0=1位，1=2位 |
| 1-0 | WLS | 字长，00=5位，01=6位，10=7位，11=8位 |

#### 3.2.5 FIFO 控制寄存器 FCR (每个通道, base+0x02)
| Bit | 名称 | 说明 |
|-----|------|------|
| 7-6 | RT | 接收触发点，00=1字节，01=4字节，10=8字节，11=14字节 |
| 5-4 | TFT | 发送 FIFO 阈值 |
| 3 | RESERVED | 保留 |
| 2 | TFR | 发送 FIFO 复位 |
| 1 | RFR | 接收 FIFO 复位 |
| 0 | FEN | FIFO 使能 |

#### 3.2.6 TNOW 控制寄存器 (0x41)
| Bit | 名称 | 说明 |
|-----|------|------|
| 7-4 | TNOW_POLAR | 每通道极性设置 (bit[4+n]=n 通道极性) |
| 3-0 | TNOW_EN | 每通道 TNOW 使能 (bit[n]=n 通道使能) |

#### 3.2.7 FIFO 计数寄存器
- 0x42: 写入通道选择 (bit[3:0]=通道号, bit[4]=1 发送/0 接收)
- 0x43: FIFO 计数低字节
- 0x44: FIFO 计数高字节

#### 3.2.8 线路状态寄存器 LSR (每个通道, base+0x05)
| Bit | 名称 | 说明 |
|-----|------|------|
| 7 | ERRF | 错误标志 |
| 6 | TEMT | 发送空 |
| 5 | THRE | 发送保持寄存器空 |
| 4 | BI | 中止中断 |
| 3 | FE | 帧错误 |
| 2 | PE | 奇偶校验错误 |
| 1 | OE | 溢出错误 |
| 0 | DR | 数据就绪 |

#### 3.2.9 波特率寄存器 (DLL/DLM)
- 除数锁存器（DLL/DLM）通过 LCR 的 DLAB 位访问
- 波特率计算: `DIV = 10 * sys_clk / 8 / baudrate`，取整
- **系统时钟**（32MHz 晶振 + PLL）: 约 36.92MHz
- **串口基准**: sys_clk / 8 ≈ 4.615MHz
- **DIV 计算**: `DIV = 921600 / baudrate`

**常用波特率对照表（32MHz 晶振）**:
| 波特率 | DIV 值 | BRR (hex) |
|--------|--------|-----------|
| 9600 | 96 | 0x0060 |
| 19200 | 48 | 0x0030 |
| 38400 | 24 | 0x0018 |
| 57600 | 16 | 0x0010 |
| 115200 | 8 | 0x0008 |
| 230400 | 4 | 0x0004 |
| 460800 | 2 | 0x0002 |
| 921600 | 1 | 0x0001 |

### 3.3 SPI 传输格式

#### 标准 SPI 传输（单字节操作）
```
TX: [命令字节] [数据字节] ...
     |<---- 1 byte ---->|
     |<---- 1 byte ---->|
RX: [响应字节] [响应字节] ...
```

命令字节格式: `D7=0, A6-A0=寄存器地址`

#### SPI 写操作
```
TX: 0x80 | (addr & 0x7F), data
```
- 最高位为 1 表示写操作
- 低 7 位为寄存器地址
- 下一字节为写入数据

#### SPI 读操作
```
TX: 0x00 | (addr & 0x7F)
RX: [响应数据]
```
- 最高位为 0 表示读操作
- 低 7 位为寄存器地址
- 响应数据在下一个字节返回

#### 连续读写操作
```
TX: CMD, DATA0, DATA1, DATA2, ...
RX: -,   RESP0, RESP1, RESP2, ...
```
- 读操作: 命令后每个字节返回对应寄存器的值
- 写操作: 命令后每个字节写入对应寄存器

### 3.4 通信检测（心跳检测）
```c
// 读取版本寄存器判断芯片是否在线
uint8_t version = ch9434_read_reg(CH9434_CH0, CH9434_REG_VER);
// CH9434M 版本号应为 0x34 或其他有效值
// 若读取失败（返回 0xFF 或 0x00），认为通信异常
```

---

## 四、功能需求

### 4.1 多设备支持
- 支持同时使用多片 CH9434M（通过不同 CS 引脚）
- 设备管理器模式，支持设备注册/注销
- 最大设备数: `CH9434_MAX_DEVICES` (建议 2)

### 4.2 四路 UART 控制
每路 UART 需支持以下功能:

#### 4.2.1 基础参数配置
| 参数 | 可选值 | 说明 |
|------|--------|------|
| 波特率 | 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600 | bps |
| 数据位 | 5, 6, 7, 8 | 位 |
| 停止位 | 1, 2 | 位 |
| 校验位 | NONE, ODD, EVEN | 无/奇/偶 |

#### 4.2.2 数据收发
- 发送: 写入 THR 寄存器，数据进入发送 FIFO 并通过 UART 发出
- 接收: 读取 RBR 寄存器，获取接收 FIFO 中的数据
- 非阻塞模式: 提供读取可用数据量的接口

#### 4.2.3 状态查询
- 接收 FIFO 数据量 (RFC)
- 发送 FIFO 空位数 (TFC)
- 线路状态 (LSR): 数据就绪、溢出错误、奇偶错误、帧错误、中止

### 4.3 通信检测
- 启动时检测芯片是否在线
- 读取版本寄存器验证通信
- 连续 N 次通信失败后报告异常

---

## 五、软件架构设计

### 5.1 文件结构
```
app/drivers/extern_device/ch9434/
├── ch9434.h                  # 驱动头文件，定义 API 接口
├── ch9434.c                  # 核心驱动实现
├── ch9434_priv.h             # 私有定义（寄存器、宏）
├── ch9434_spi.c              # SPI 底层通信
├── ch9434_uart.c             # UART 通道操作
├── ch9434_test.c             # 自测代码
├── ch9434_shell.h            # Shell 命令头文件
├── ch9434_shell.c            # Shell 命令实现
├── ch9434_demand.md          # 本需求文档
├── CH9434DS1.PDF             # 数据手册
└── CMakeLists.txt            # 组件配置
```

### 5.2 核心数据结构

#### 5.2.1 设备配置结构
```c
typedef struct {
    spi_host_device_t spi_host;   // SPI 主机编号 (SPI2_HOST)
    int sck_gpio;                 // SCK 引脚
    int mosi_gpio;                // MOSI 引脚
    int miso_gpio;                // MISO 引脚
    int cs_gpio;                  // CS 引脚
    uint32_t spi_freq;            // SPI 时钟频率 (Hz)
    uint8_t spi_mode;             // SPI 模式 (0-3)
} ch9434_spi_config_t;
```

#### 5.2.2 UART 通道配置结构
```c
typedef struct {
    uint32_t baudrate;            // 波特率
    uint8_t data_bits;            // 数据位 (5-8)
    uint8_t stop_bits;            // 停止位 (1-2)
    uint8_t parity;               // 校验位 (0=NONE, 1=ODD, 2=EVEN)
} ch9434_uart_config_t;
```

#### 5.2.3 UART 通道数据结构
```c
typedef struct {
    uint8_t ch;                   // 通道号 (0-3)
    ch9434_uart_config_t config;  // 当前配置
    os_mutex_t lock;              // 通道锁
} ch9434_uart_t;
```

#### 5.2.4 设备实例结构
```c
typedef struct ch9434_device_s {
    uint8_t device_id;                       // 设备 ID
    bool is_initialized;                      // 初始化标志
    bool is_comm_ok;                          // 通信正常标志

    spi_device_handle_t spi_hdl;              // SPI 句柄

    ch9434_spi_config_t spi_config;           // SPI 配置
    ch9434_uart_t uart[CH9434_UART_CHANNELS]; // 四路 UART

    /* 统计信息 */
    uint32_t tx_count;                        // 发送字节数
    uint32_t rx_count;                        // 接收字节数
    uint32_t error_count;                     // 错误计数

    void *internal_data;                     // 内部数据指针
} ch9434_device_t;
```

### 5.3 API 接口定义

#### 5.3.1 设备管理
```c
/**
 * @brief 初始化 CH9434M 设备
 * @param device 设备实例指针
 * @param spi_config SPI 配置
 * @return 0=成功, <0=失败
 */
int ch9434_init(ch9434_device_t *device, const ch9434_spi_config_t *spi_config);

/**
 * @brief 反初始化设备
 * @param device 设备实例指针
 */
void ch9434_deinit(ch9434_device_t *device);

/**
 * @brief 检查设备通信是否正常
 * @param device 设备实例指针
 * @return true=正常, false=异常
 */
bool ch9434_is_comm_ok(ch9434_device_t *device);
```

#### 5.3.2 SPI 操作
```c
/**
 * @brief 读取寄存器
 * @param device 设备实例指针
 * @param ch UART 通道 (0-3)
 * @param addr 寄存器地址
 * @return 读取的数据
 */
uint8_t ch9434_read_reg(ch9434_device_t *device, uint8_t ch, uint8_t addr);

/**
 * @brief 写入寄存器
 * @param device 设备实例指针
 * @param ch UART 通道 (0-3)
 * @param addr 寄存器地址
 * @param data 写入的数据
 */
void ch9434_write_reg(ch9434_device_t *device, uint8_t ch, uint8_t addr, uint8_t data);

/**
 * @brief 读取连续寄存器
 * @param device 设备实例指针
 * @param ch UART 通道 (0-3)
 * @param addr 起始寄存器地址
 * @param buf 数据缓冲区
 * @param len 读取长度
 */
void ch9434_read_reg_n(ch9434_device_t *device, uint8_t ch, uint8_t addr,
                       uint8_t *buf, uint8_t len);

/**
 * @brief 写入连续寄存器
 * @param device 设备实例指针
 * @param ch UART 通道 (0-3)
 * @param addr 起始寄存器地址
 * @param data 数据指针
 * @param len 写入长度
 */
void ch9434_write_reg_n(ch9434_device_t *device, uint8_t ch, uint8_t addr,
                        const uint8_t *data, uint8_t len);
```

#### 5.3.3 UART 控制
```c
/**
 * @brief 配置 UART 通道
 * @param device 设备实例指针
 * @param ch UART 通道 (0-3)
 * @param config UART 配置
 * @return 0=成功, <0=失败
 */
int ch9434_uart_config(ch9434_device_t *device, uint8_t ch,
                       const ch9434_uart_config_t *config);

/**
 * @brief 使能 UART 通道
 * @param device 设备实例指针
 * @param ch UART 通道 (0-3)
 * @param enable true=使能, false=禁用
 */
void ch9434_uart_enable(ch9434_device_t *device, uint8_t ch, bool enable);

/**
 * @brief 发送数据
 * @param device 设备实例指针
 * @param ch UART 通道 (0-3)
 * @param data 数据指针
 * @param len 数据长度
 * @return 实际发送的字节数, <0=失败
 */
int ch9434_uart_write(ch9434_device_t *device, uint8_t ch,
                      const uint8_t *data, uint16_t len);

/**
 * @brief 接收数据
 * @param device 设备实例指针
 * @param ch UART 通道 (0-3)
 * @param buf 数据缓冲区
 * @param buf_size 缓冲区大小
 * @param timeout_ms 超时时间 (ms), 0=非阻塞
 * @return 实际接收的字节数, <0=失败
 */
int ch9434_uart_read(ch9434_device_t *device, uint8_t ch,
                     uint8_t *buf, uint16_t buf_size, uint16_t timeout_ms);

/**
 * @brief 获取接收缓冲区中的数据量
 * @param device 设备实例指针
 * @param ch UART 通道 (0-3)
 * @return 可读字节数
 */
uint16_t ch9434_uart_available(ch9434_device_t *device, uint8_t ch);

/**
 * @brief 清空接收缓冲区
 * @param device 设备实例指针
 * @param ch UART 通道 (0-3)
 */
void ch9434_uart_flush(ch9434_device_t *device, uint8_t ch);
```

#### 5.3.4 状态查询
```c
/**
 * @brief 获取线路状态
 * @param device 设备实例指针
 * @param ch UART 通道 (0-3)
 * @return LSR 寄存器值
 */
uint8_t ch9434_uart_get_lsr(ch9434_device_t *device, uint8_t ch);

/**
 * @brief 检查发送 FIFO 是否为空
 * @param device 设备实例指针
 * @param ch UART 通道 (0-3)
 * @return true=空, false=非空
 */
bool ch9434_uart_tx_empty(ch9434_device_t *device, uint8_t ch);

/**
 * @brief 获取设备统计信息
 * @param device 设备实例指针
 * @param stats 输出统计信息结构
 */
void ch9434_get_stats(ch9434_device_t *device, ch9434_stats_t *stats);
```

---

## 六、设备管理器

### 6.1 管理器接口
```c
#define CH9434_MAX_DEVICES       2       // 最大支持设备数量

/**
 * @brief 初始化设备管理器
 */
void ch9434_manager_init(void);

/**
 * @brief 注册设备
 * @param spi_config SPI 配置
 * @return 设备 ID, <0=失败
 */
int ch9434_manager_register(const ch9434_spi_config_t *spi_config);

/**
 * @brief 注销设备
 * @param device_id 设备 ID
 * @return 0=成功, <0=失败
 */
int ch9434_manager_unregister(uint8_t device_id);

/**
 * @brief 获取设备实例
 * @param device_id 设备 ID
 * @return 设备指针, NULL=未找到
 */
ch9434_device_t* ch9434_manager_get_device(uint8_t device_id);
```

---

## 七、通信检测机制

### 7.1 启动检测
```c
int ch9434_probe(ch9434_device_t *device)
{
    // 读取版本寄存器
    uint8_t version = ch9434_read_reg(device, 0, CH9434_REG_VER);

    // CH9434M 版本号应为 0x34 (可能因型号不同而异)
    if (version == 0xFF || version == 0x00) {
        SYS_LOG_ERR("CH9434M not found or communication error");
        device->is_comm_ok = false;
        return CH9434_ERR_NOT_FOUND;
    }

    device->is_comm_ok = true;
    SYS_LOG_INF("CH9434M found, version: 0x%02X", version);
    return CH9434_OK;
}
```

### 7.2 运行时检测
- 每次 SPI 操作后检查返回值
- 连续 3 次通信失败标记 `is_comm_ok = false`
- 提供 `ch9434_check_comm()` 函数供外部查询

### 7.3 自恢复机制
- 通信异常后自动尝试重新初始化 SPI 总线
- 最多重试 3 次
- 重试失败后报告错误

---

## 七、参考实现（CH9434EVT STM32 工程 API 对照）

以下 API 来自沁恒官方 STM32 例程，ESP32 驱动应保持接口兼容性：

### 7.1 时钟初始化
```c
/**
 * @brief 设置外部晶振频率
 * @param x_freq 晶振频率 (Hz)
 * @note 默认值: 32000000 (32MHz)
 */
void CH9434OscXtFreqSet(uint32_t x_freq);

/**
 * @brief 初始化芯片时钟模式
 * @param xt_en 外部晶振使能
 * @param freq_mul_en PLL 倍频使能
 * @param div_num 分频系数
 * @note 推荐: xt_en=1, freq_mul_en=1, div_num=13
 */
void CH9434InitClkMode(uint8_t xt_en, uint8_t freq_mul_en, uint8_t div_num);
```

### 7.2 UART 参数配置
```c
/**
 * @brief 设置 UART 参数
 * @param uart_idx 串口号 (0-3)
 * @param bps 波特率
 * @param data_bits 数据位 (5-8)
 * @param stop_bits 停止位 (1-2)
 * @param veri_bits 校验位 (0=无, 1=奇, 2=偶)
 */
void CH9434UARTxParaSet(uint8_t uart_idx, uint32_t bps,
                        uint8_t data_bits, uint8_t stop_bits, uint8_t veri_bits);

/**
 * @brief 设置 FIFO
 * @param uart_idx 串口号 (0-3)
 * @param fifo_en FIFO 使能
 * @param fifo_level 触发等级 (0=1字节, 1=4字节, 2=8字节, 3=14字节)
 */
void CH9434UARTxFIFOSet(uint8_t uart_idx, uint8_t fifo_en, uint8_t fifo_level);

/**
 * @brief 设置中断
 * @param uart_idx 串口号 (0-3)
 * @param modem MODEM 信号中断
 * @param line 线路状态中断
 * @param tx 发送中断
 * @param rx 接收中断
 */
void CH9434UARTxIrqSet(uint8_t uart_idx, uint8_t modem, uint8_t line,
                       uint8_t tx, uint8_t rx);

/**
 * @brief 开启串口中断请求
 */
void CH9434UARTxIrqOpen(uint8_t uart_idx);

/**
 * @brief 设置 RTS/DTR 引脚
 */
void CH9434UARTxRtsDtrPin(uint8_t uart_idx, uint8_t rts_val, uint8_t dtr_val);

/**
 * @brief 串口软复位
 */
void CH9434UARTxSoftReset(uint8_t uart_idx);
```

### 7.3 数据收发
```c
/**
 * @brief 获取接收 FIFO 长度
 * @param uart_idx 串口号 (0-3)
 * @return 接收数据字节数
 */
uint16_t CH9434UARTxGetRxFIFOLen(uint8_t uart_idx);

/**
 * @brief 读取接收 FIFO 数据
 * @param uart_idx 串口号 (0-3)
 * @param p_data 数据存储指针
 * @param read_len 读取长度
 * @return 0=成功
 */
uint8_t CH9434UARTxGetRxFIFOData(uint8_t uart_idx, uint8_t *p_data, uint16_t read_len);

/**
 * @brief 获取发送 FIFO 长度
 * @param uart_idx 串口号 (0-3)
 * @return 发送 FIFO 剩余空间
 */
uint16_t CH9434UARTxGetTxFIFOLen(uint8_t uart_idx);

/**
 * @brief 写入发送 FIFO 数据
 * @param uart_idx 串口号 (0-3)
 * @param p_data 发送数据指针
 * @param send_len 发送长度
 * @return 0=成功
 */
uint8_t CH9434UARTxSetTxFIFOData(uint8_t uart_idx, uint8_t *p_data, uint16_t send_len);
```

### 7.4 状态读取
```c
/**
 * @brief 读取 IIR 寄存器（中断识别）
 */
uint8_t CH9434UARTxReadIIR(uint8_t uart_idx);

/**
 * @brief 读取 LSR 寄存器（线路状态）
 */
uint8_t CH9434UARTxReadLSR(uint8_t uart_idx);

/**
 * @brief 读取 MSR 寄存器（Modem 状态）
 */
uint8_t CH9434UARTxReadMSR(uint8_t uart_idx);

/**
 * @brief 读取 LCR 寄存器（线路控制）
 */
uint8_t CH9434UARTxReadLCR(uint8_t uart_idx);

/**
 * @brief 读取 SCR 寄存器（用户自定义）
 */
uint8_t CH9434UARTxReadSCR(uint8_t uart_idx);
```

### 7.5 GPIO 操作
```c
/**
 * @brief GPIO 功能设置
 * @param gpio_idx GPIO 序号 (0-24)
 * @param en 使能状态
 * @param dir 方向 (0=输入, 1=输出)
 * @param pu 上拉 (0=禁用, 1=使能)
 * @param pd 下拉 (0=禁用, 1=使能)
 */
void CH9434GPIOFuncSet(uint8_t gpio_idx, uint8_t en, uint8_t dir, uint8_t pu, uint8_t pd);

/**
 * @brief GPIO 输出电平设置
 * @param gpio_idx GPIO 序号 (0-24)
 * @param out_val 输出电平 (0=低, 1=高)
 */
void CH9434GPIOPinOut(uint8_t gpio_idx, uint8_t out_val);

/**
 * @brief GPIO 电平读取
 * @param gpio_idx GPIO 序号 (0-24)
 * @return 电平状态 (0=低, 1=高)
 */
uint8_t CH9434GPIOPinVal(uint8_t gpio_idx);
```

### 7.6 485 TNOW 控制
```c
/**
 * @brief 485 方向控制引脚设置
 * @param uart_idx 串口号 (0-3)
 * @param tnow_en TNOW 使能
 * @param polar 极性 (0=正常, 1=反向)
 */
void CH9434UARTxTnowSet(uint8_t uart_idx, uint8_t tnow_en, uint8_t polar);
```

### 7.7 低功耗
```c
/**
 * @brief 设置低功耗模式
 * @param mode 模式 (0=无效, 1=IDLE, 2=STOP, 3=SLEEP)
 */
void CH9434LowerPowerModeSet(uint8_t mode);

/**
 * @brief 唤醒芯片
 */
void CH9434WakeUp(void);
```

---

## 八、Shell 命令设计

### 8.1 命令结构
```
ch9434 <sub-command> [arguments...]
```

### 8.2 子命令列表
| 命令 | 参数 | 说明 |
|------|------|------|
| 设备管理 | | |
| `init` | - | 初始化 CH9434M 设备 |
| `deinit` | - | 反初始化设备 |
| `probe` | - | 检测芯片是否在线 |
| 寄存器操作 | | |
| `reg-r` | `<ch> <addr>` | 读取寄存器 |
| `reg-w` | `<ch> <addr> <data>` | 写入寄存器 |
| `status` | - | 显示设备状态 |
| UART 操作 | | |
| `uart-init` | `<ch> <baud>` | 初始化 UART 通道 |
| `uart-write` | `<ch> <hex-data>` | 发送数据 |
| `uart-read` | `<ch> [len]` | 读取数据 |
| `uart-avail` | `<ch>` | 查询可用数据量 |
| `uart-flush` | `<ch>` | 清空缓冲区 |
| 测试命令 | | |
| `loopback` | `<ch>` | 开启回环测试 (TX→RX) |
| `test` | `<ch>` | 运行自检测试 |
| sb_data_port 端口测试 | | |
| `port-bind` | `<ch> <baud> [buffer_size] [frame_ms]` | 绑定端口到 sb_data_port |
| `port-unbind` | - | 解绑端口 |
| `port-start` | - | 启动端口 |
| `port-stop` | - | 停止端口 |
| `port-write` | `<hex-data>` | 通过端口发送数据 |
| `port-read` | `[len]` | 通过端口读取数据 |
| `port-status` | - | 显示端口状态 |

### 8.3 使用示例
```bash
# 初始化 CH9434M
ch9434 init

# 检测芯片通信
ch9434 probe

# 配置 UART0 为 115200 8N1
ch9434 uart-init 0 115200

# 发送数据
ch9434 uart-write 0 48656C6C6F0A

# 读取数据 (最多 16 字节)
ch9434 uart-read 0 16

# 查询接收缓冲区数据量
ch9434 uart-available 0

# 清空接收缓冲区
ch9434 uart-flush 0

# 读取版本寄存器
ch9434 reg r 0 0

# 写入波特率寄存器 (ch0, 9600 baud)
ch9434 reg w 0 0x50 0x0C

# 开启回环测试
ch9434 loopback 0

# 运行自检
ch9434 test 0

# sb_data_port 端口测试流程
ch9434 init                         # 初始化设备
ch9434 port-bind 0 115200 1024 0    # 绑定 UART0 (115200, 1KB buffer, 流模式)
ch9434 port-start                  # 启动端口
ch9434 port-write 48656C6C6F0A      # 通过端口发送数据
ch9434 port-read 16                # 通过端口读取数据 (最多16字节)
ch9434 port-status                  # 查看端口状态
ch9434 port-stop                   # 停止端口
ch9434 port-unbind                  # 解绑端口
```

---

## 九、错误码定义

```c
#define CH9434_OK                0        // 成功
#define CH9434_ERR_INVALID_ARG  -1        // 无效参数
#define CH9434_ERR_NO_DEVICE    -2        // 无可用设备
#define CH9434_ERR_NOT_INIT     -3        // 未初始化
#define CH9434_ERR_INIT_FAILED  -4        // 初始化失败
#define CH9434_ERR_NOT_FOUND    -5        // 芯片未找到
#define CH9434_ERR_COMM         -6        // 通信错误
#define CH9434_ERR_TIMEOUT      -7        // 操作超时
#define CH9434_ERR_NO_MEM       -8        // 内存不足
#define CH9434_ERR_MAX_DEVICES  -9        // 达到最大设备数
```

---

## 十、SPI 初始化参考

参考 `/home/zjh/ESP32/source/ELRS/app/drivers/sx128xlt/sx1280-hal.c` 中的 SPI 初始化实现:

```c
#include "driver/spi_master.h"
#include "driver/gpio.h"

static spi_device_handle_t s_spi_hdl;

void ch9434_spi_init(const ch9434_spi_config_t *config)
{
    esp_err_t ret;

    // 配置 SPI 总线
    spi_bus_config_t buscfg = {
        .miso_io_num = config->miso_gpio,
        .mosi_io_num = config->mosi_gpio,
        .sclk_io_num = config->sck_gpio,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 256,
    };

    ret = spi_bus_initialize(config->spi_host, &buscfg, SPI_DMA_CH_AUTO);
    ESP_ERROR_CHECK(ret);

    // 配置 SPI 设备
    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = config->spi_freq,     // 15MHz
        .mode = config->spi_mode,              // SPI mode 0
        .spics_io_num = config->cs_gpio,       // CS 引脚
        .queue_size = 7,
    };

    ret = spi_bus_add_device(config->spi_host, &devcfg, &s_spi_hdl);
    ESP_ERROR_CHECK(ret);
}
```

---

## 十一、关键寄存器操作

### 11.1 波特率计算（32MHz 晶振）
```
DIV = 921600 / BaudRate
BRR = DIV (16 位, 高字节在前)

常用波特率:
- 9600:   DIV = 96,   BRR = 0x0060
- 115200: DIV = 8,    BRR = 0x0008
- 921600: DIV = 1,    BRR = 0x0001
```

> **注意**: 如果芯片使用默认 1.8432MHz 晶振，则使用 `DIV = 115200 / BaudRate`。

### 11.2 初始化序列（基于 STM32 例程）

参考 `CH9434EVT/MAIN.C` 中的初始化流程：

```c
// 1. 时钟初始化（使用外部 32MHz + PLL，分频 13）
CH9434InitClkMode(CH9434_ENABLE, CH9434_ENABLE, 13);  // xt_en=1, pll_en=1, div=13
os_thread_sleep(50);  // 等待时钟稳定

// 2. 设置 UART 参数（波特率、数据位、停止位、校验）
CH9434UARTxParaSet(CH9434_UART_IDX_0, 115200,
                   CH9434_UART_8_BITS_PER_CHAR,
                   CH9434_UART_ONE_STOP_BIT,
                   CH9434_UART_NO_PARITY);

// 3. 设置 FIFO（FIFO 使能 + 触发等级）
CH9434UARTxFIFOSet(CH9434_UART_IDX_0, CH9434_ENABLE, CH9434_UART_FIFO_MODE_256);

// 4. 设置中断（启用接收中断）
CH9434UARTxIrqSet(CH9434_UART_IDX_0,
                  CH9434_DISABLE,  // modem
                  CH9434_ENABLE,   // line
                  CH9434_DISABLE,  // tx
                  CH9434_ENABLE);  // rx

// 5. 开启中断请求
CH9434UARTxIrqOpen(CH9434_UART_IDX_0);

// 6. 设置 RTS/DTR 引脚（高电平）
CH9434UARTxRtsDtrPin(CH9434_UART_IDX_0, CH9434_ENABLE, CH9434_ENABLE);
```

### 11.3 波特率计算详细说明

根据 STM32 例程中的公式：
```c
// 系统频率 = 32MHz * 15 / 13 ≈ 36.92MHz
// 串口基准 = sys_freq / 8 ≈ 4.615MHz
// DIV = 10 * sys_freq / 8 / baudrate = 921600 / baudrate
uint32_t x = 10 * sys_frequency / 8 / bps;
x = (x + 5) / 10;  // 四舍五入
```

**DLL/DLM 写入步骤**：
1. 读取当前 LCR，保存
2. LCR |= 0x80 (DLAB=1)
3. 写入 DLL (DLAB 地址)
4. 写入 DLM (DLAB 地址)
5. 恢复 LCR (DLAB=0)
```

---

## 十二、编译配置
    ***(详细模块代码实现参考CH9434EVT)
### 12.1 CMakeLists.txt
```cmake
idf_component_register(
    SRCS
        ch9434.c
        ch9434_spi.c
        ch9434_uart.c
        ch9434_test.c
        ch9434_shell.c
    INCLUDE_DIRS .
    REQUIRES
        driver
        sal
        system
        esp_rom
)
```

### 12.2 编译验证
```bash
idf.py build
```

### 12.3 验证清单
- [ ] 编译无警告
- [ ] 编译无错误
- [ ] Shell 命令注册成功
- [ ] `ch9434 init` 成功
- [ ] `ch9434 probe` 返回版本号
- [ ] `ch9434 uart-init` 成功
- [ ] UART 数据透传正常
- [ ] 通信异常能正确检测

---

## 十四、sb_data_port 接口适配

### 14.1 概述
在 `app/drivers/data_port/ch9434/` 目录下实现 `sb_data_port.c` 接口适配，使 CH9434 UART 通道可以无缝接入系统的统一数据端口框架。

参考 `app/drivers/data_port/uart/uart_port.c` 的实现模式。

### 14.2 文件结构
```
app/drivers/data_port/
├── ch9434/
│   ├── ch9434_port.h           # 端口头文件
│   └── ch9434_port.c           # 端口实现
└── ...

各子目录 CMakeLists.txt 需添加:
    ch9434_port.c
```

### 14.3 接口定义

#### 14.3.1 端口配置结构
```c
typedef struct {
    ch9434_device_t *device;      // CH9434 设备指针
    uint8_t uart_ch;             // UART 通道号 (0-3)
    uint32_t baudrate;           // 波特率
    uint8_t data_bits;           // 数据位
    uint8_t stop_bits;           // 停止位
    uint8_t parity;              // 校验位
    uint16_t buffer_size;        // 接收缓冲区大小
    uint8_t frame_ms;            // 帧超时 (0=流模式)
    os_work_t *rx_resume_work;  // 接收唤醒工作项
} ch9434_port_config_t;
```

#### 14.3.2 端口数据结构
```c
typedef struct {
    /* 基础端口 */
    sb_data_port_t port;

    /* CH9434 相关 */
    ch9434_device_t *device;    // CH9434 设备指针
    uint8_t uart_ch;             // UART 通道号

    /* 配置 */
    ch9434_port_config_t config;

    /* 接收相关 */
    os_thread_t rx_thread;      // 接收线程
    bool rx_thread_running;     // 线程运行标志
    union {
        os_pipe_t rx_pipe;       // 流模式管道
        os_fifo_t rx_fifo;      // 帧模式 FIFO
    };
    uint16_t buffer_size;
    uint16_t buffer_used;
    uint8_t frame_ms;

    /* 同步 */
    os_work_t *rx_resume_work;  // 接收唤醒工作项
} ch9434_port_data_t;
```

### 14.4 vtable 接口实现

参考 `uart_port.c` 实现以下接口:

#### 14.4.1 start - 启动端口
```c
static int _ch9434_port_start(sb_data_port_t *port)
{
    ch9434_port_data_t *port_data = port->data;

    // 1. 初始化 CH9434 设备（如未初始化）
    if (!ch9434_is_initialized(port_data->device)) {
        // 初始化 SPI 总线和设备
    }

    // 2. 配置 UART 参数
    ch9434_uart_config(port_data->device, port_data->uart_ch,
                       &port_data->config.uart_config);

    // 3. 创建接收缓冲区
    if (port_data->frame_ms == 0) {
        os_pipe_create(&port_data->rx_pipe, port_data->buffer_size);
        os_pipe_regist(&port_data->rx_pipe, port_data->rx_resume_work, 0);
    } else {
        os_fifo_q_create(&port_data->rx_fifo);
        os_fifo_q_regist(&port_data->rx_fifo, port_data->rx_resume_work, 0);
    }

    // 4. 启动接收线程
    os_thread_create(&port_data->rx_thread, "ch9434_rx",
                     _ch9434_rx_thread, port, 4096, OS_PRIORITY_NORMAL);

    return 0;
}
```

#### 14.4.2 stop - 停止端口
```c
static int _ch9434_port_stop(sb_data_port_t *port)
{
    ch9434_port_data_t *port_data = port->data;

    // 1. 停止接收线程
    if (os_thread_is_valid(&port_data->rx_thread)) {
        port_data->rx_thread_running = false;
        os_thread_delete(&port_data->rx_thread);
    }

    // 2. 释放接收缓冲区
    if (port_data->frame_ms == 0) {
        os_pipe_delete(&port_data->rx_pipe);
    } else {
        os_fifo_q_delete(&port_data->rx_fifo);
    }

    // 3. 禁用 UART 通道
    ch9434_uart_enable(port_data->device, port_data->uart_ch, false);

    return 0;
}
```

#### 14.4.3 write - 发送数据
```c
static int _ch9434_port_write(sb_data_port_t *port, const void *data, uint32_t size)
{
    ch9434_port_data_t *port_data = port->data;

    // 调用 CH9434 UART 发送接口
    return ch9434_uart_write(port_data->device, port_data->uart_ch,
                              (const uint8_t *)data, size);
}
```

#### 14.4.4 read - 接收数据
```c
static int _ch9434_port_read(sb_data_port_t *port, void *buffer, uint32_t length)
{
    ch9434_port_data_t *port_data = port->data;

    if (port_data->frame_ms == 0) {
        // 流模式：从管道读取
        return os_pipe_fifo_read(&port_data->rx_pipe, buffer, length);
    } else {
        // 帧模式：从 FIFO 取出一帧
        __fifo_data_t *fifo_data = os_fifo_take(&port_data->rx_fifo, 0);
        if (fifo_data) {
            uint32_t copy_len = length < fifo_data->size ? length : fifo_data->size;
            memcpy(buffer, fifo_data->data, copy_len);
            os_fifo_free(fifo_data);

            os_scheduler_suspend();
            port_data->buffer_used -= (copy_len + sizeof(__fifo_data_t->size));
            os_scheduler_resume();

            return copy_len;
        }
        return 0;
    }
}
```

#### 14.4.5 is_started - 检查端口状态
```c
static bool _ch9434_port_is_start(sb_data_port_t *port)
{
    ch9434_port_data_t *port_data = port->data;

    if (port_data->frame_ms == 0) {
        return os_pipe_is_valid(&port_data->rx_pipe);
    } else {
        return os_fifo_q_is_valid(&port_data->rx_fifo);
    }
}
```

#### 14.4.6 get_rx_length - 获取接收长度
```c
static uint32_t _ch9434_port_get_rx_length(sb_data_port_t *port)
{
    ch9434_port_data_t *port_data = port->data;

    if (port_data->frame_ms == 0) {
        return os_pipe_get_valid_size(&port_data->rx_pipe);
    } else {
        __fifo_data_t *fifo_data = os_fifo_peek_head(&port_data->rx_fifo);
        if (fifo_data) {
            return fifo_data->size;
        }
        return 0;
    }
}
```

### 14.5 接收线程实现

```c
static void _ch9434_rx_thread(void *params)
{
    sb_data_port_t *port = (sb_data_port_t *)params;
    ch9434_port_data_t *port_data = port->data;

    uint8_t tmp_buffer[256];
    uint16_t recv_total = 0;
    os_time_t rx_time = 0;

    while (port_data->rx_thread_running) {
        // 1. 查询接收 FIFO 长度
        uint16_t rx_len = ch9434_uart_get_rx_fifo_len(
            port_data->device, port_data->uart_ch);

        if (rx_len > 0) {
            // 2. 读取数据
            uint16_t to_read = rx_len > sizeof(tmp_buffer) ?
                               sizeof(tmp_buffer) : rx_len;

            int ret = ch9434_uart_get_rx_fifo_data(
                port_data->device, port_data->uart_ch,
                tmp_buffer, to_read);

            if (ret == 0 && to_read > 0) {
                if (port_data->frame_ms == 0) {
                    // 流模式：写入管道
                    os_pipe_fifo_fill(&port_data->rx_pipe, tmp_buffer, to_read);
                } else {
                    // 帧模式：累积到临时缓冲区
                    memcpy(&tmp_buffer[recv_total], tmp_buffer, to_read);
                    recv_total += to_read;
                    rx_time = os_get_sys_time();
                }
            }
        }

        // 3. 帧模式超时检测
        if (port_data->frame_ms > 0 && recv_total > 0) {
            if (os_get_sys_time() - rx_time >= port_data->frame_ms) {
                // 封装一帧并放入 FIFO
                __fifo_data_t *fifo_data = os_fifo_alloc(
                    sizeof(__fifo_data_t) + recv_total);
                if (fifo_data) {
                    fifo_data->size = recv_total;
                    memcpy(fifo_data->data, tmp_buffer, recv_total);
                    os_fifo_put(&port_data->rx_fifo, fifo_data);

                    os_scheduler_suspend();
                    port_data->buffer_used +=
                        recv_total + sizeof(__fifo_data_t->size);
                    os_scheduler_resume();
                }
                recv_total = 0;
            }
        }

        os_thread_sleep(1);
    }
}
```

### 14.6 绑定/解绑接口

```c
/**
 * @brief 绑定 CH9434 端口到 sb_data_port
 * @param device CH9434 设备指针
 * @param uart_ch UART 通道号 (0-3)
 * @param baudrate 波特率
 * @param buffer_size 接收缓冲区大小
 * @param frame_ms 帧超时 (0=流模式)
 * @param rx_resume_work 接收唤醒工作项
 * @return sb_data_port_t 指针
 */
sb_data_port_t* sb_ch9434_port_bind(ch9434_device_t *device,
                                     uint8_t uart_ch,
                                     uint32_t baudrate,
                                     uint16_t buffer_size,
                                     uint8_t frame_ms,
                                     os_work_t *rx_resume_work);

/**
 * @brief 解绑 CH9434 端口
 * @param port sb_data_port 指针
 */
void sb_ch9434_port_unbind(sb_data_port_t *port);
```

### 14.7 使用示例

```c
// 1. 初始化 CH9434
ch9434_device_t *device = ch9434_manager_get_device(0);
ch9434_init(device, &spi_config);
ch9434_probe(device);

// 2. 绑定 UART0 到 sb_data_port
sb_data_port_t *port = sb_ch9434_port_bind(device, 0, 115200,
                                            1024, 0, NULL);

// 3. 启动端口
sb_data_port_start(port);

// 4. 使用统一接口发送/接收
sb_data_port_write(port, data, size, 100);
sb_data_port_read(port, buffer, sizeof(buffer), 100);

// 5. 停止并解绑
sb_data_port_stop(port);
sb_ch9434_port_unbind(port);
```

### 14.8 vtable 定义

```c
static sb_data_port_vtable_t const s_ch9434_port_vtable = {
    .start = _ch9434_port_start,
    .stop = _ch9434_port_stop,
    .write = _ch9434_port_write,
    .read = _ch9434_port_read,
    .is_started = _ch9434_port_is_start,
    .get_rx_length = _ch9434_port_get_rx_length,
};
```

### 14.9 与 UART 端口的对比

| 功能 | UART 端口 | CH9434 端口 |
|------|-----------|-------------|
| 底层驱动 | ESP32 UART 硬件 | CH9434 SPI+UART |
| 设备发现 | 自动安装驱动 | ch9434_probe() |
| 数据获取 | UART 中断 | 轮询接收 FIFO |
| 配置方式 | uart_port_initialize() | ch9434_uart_config() |
| 端口数 | 3 | 每设备 4 路（多设备可扩展）|

---

## 十三、文件清单

| 文件名 | 说明 |
|--------|------|
| `ch9434.h` | 主头文件，API 定义 |
| `ch9434.c` | 核心驱动实现 |
| `ch9434_priv.h` | 私有定义（寄存器地址、宏） |
| `ch9434_spi.c` | SPI 底层通信 |
| `ch9434_uart.c` | UART 通道操作 |
| `ch9434_test.c` | 自测代码 |
| `ch9434_shell.c` | Shell 命令实现 |
| `ch9434_shell.h` | Shell 命令头文件 |
| `ch9434_demand.md` | 本需求文档 |
| `CH9434DS1.PDF` | 数据手册 |
| `CMakeLists.txt` | 组件配置 |

**sb_data_port 适配层** (位于 `app/drivers/data_port/ch9434/`):
| 文件名 | 说明 |
|--------|------|
| `ch9434_port.h` | 端口头文件 |
| `ch9434_port.c` | 端口实现（实现 sb_data_port 接口） |

---

## 十五、版本历史

| 版本 | 日期 | 作者 | 说明 |
|------|------|------|------|
| v1.0 | 2026-05-14 | - | 初始版本 (V1.0 代码已完成: ch9434.h/c/priv.h/spi.c/uart.c/test.c/shell.c/shell.h) |
| v1.1 | 2026-05-14 | - | 添加 sb_data_port 接口适配 (V1.1 代码已完成: ch9434_port.h/c) |

### V1.0 代码完成清单
- [x] `ch9434.h` - 主头文件，API 定义
- [x] `ch9434.c` - 核心驱动实现 (设备管理器、寄存器读写、时钟初始化、统计信息)
- [x] `ch9434_priv.h` - 私有定义 (寄存器地址、宏)
- [x] `ch9434_spi.c` - SPI 底层通信
- [x] `ch9434_uart.c` - UART 通道操作
- [x] `ch9434_test.c` - 自测代码
- [x] `ch9434_shell.c` - Shell 命令实现
- [x] `ch9434_shell.h` - Shell 命令头文件
- [x] `CMakeLists.txt` - 组件配置

### V1.1 代码完成清单
- [x] `ch9434_port.h` - 端口头文件
- [x] `ch9434_port.c` - 端口实现 (实现 sb_data_port vtable 接口)