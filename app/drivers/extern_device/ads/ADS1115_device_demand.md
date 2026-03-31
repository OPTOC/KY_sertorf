# ADS1115 ADC 驱动需求文档

## 一、芯片概述

ADS1115 是一款 16 位精度、超低功耗、基于 I2C 接口的模数转换器。

### 主要特性
- **分辨率**: 16 位 ADC
- **通道**: 4 个单端输入 或 2 个差分输入
- **接口**: I2C (支持 400kHz 快速模式)
- **地址**: 通过 ADDR 引脚配置 (0x48/0x49/0x4A/0x4B)
- **PGA 增益**: ±6.144V, ±4.096V, ±2.048V, ±1.024V, ±0.512V, ±0.256V
- **采样率**: 8/16/32/64/128/250/475/860 SPS
- **工作模式**: 单次转换 / 连续转换
- **电源**: 2.0V - 5.5V

### 寄存器映射
| 地址 | 寄存器名称 | 说明 |
|------|-----------|------|
| 0x00 | 转换寄存器 | 存储最新的转换结果 |
| 0x01 | 配置寄存器 | 控制 ADC 行为 |
| 0x02 | 阈值低 | 比较器低阈值 |
| 0x03 | 阈值高 | 比较器高阈值 |

---

## 二、功能需求

### 2.1 多设备支持
- 支持多个 ADS1115 设备同时注册 (通过不同 I2C 地址)
- 设备管理器模式，支持设备注册/注销
- 最大设备数: `ADS1115_MAX_DEVICES` (建议 4)

### 2.2 输入通道配置

#### 单端输入模式 (4 通道)
| MUX 值 | 输入配置 | 说明 |
|--------|----------|------|
| 0x4 | AIN0 | 通道 0 |
| 0x5 | AIN1 | 通道 1 |
| 0x6 | AIN2 | 通道 2 |
| 0x7 | AIN3 | 通道 3 |

#### 差分输入模式 (2 通道)
| MUX 值 | 输入配置 | 说明 |
|--------|----------|------|
| 0x0 | AIN0 - AIN1 | 差分通道 0 |
| 0x1 | AIN3 - AIN2 | 差分通道 1 |
| 0x2 | AIN1 - AIN3 | 差分通道 2 (专用) |
| 0x3 | AIN0 - AIN3 | 差分通道 3 (专用) |

### 2.3 PGA 增益配置
| PGA 值 | FSR (满量程) | LSB 大小 |
|--------|--------------|----------|
| 0x0 | ±6.144V | 3mV |
| 0x1 | ±4.096V | 2mV |
| 0x2 | ±2.048V | 1mV |
| 0x3 | ±1.024V | 0.5mV |
| 0x4 | ±0.512V | 0.25mV |
| 0x5 | ±0.256V | 0.125mV |

### 2.4 采样率配置
| DR 值 | 采样率 |
|-------|--------|
| 0x0 | 8 SPS |
| 0x1 | 16 SPS |
| 0x2 | 32 SPS |
| 0x3 | 64 SPS |
| 0x4 | 128 SPS |
| 0x5 | 250 SPS |
| 0x6 | 475 SPS |
| 0x7 | 860 SPS |

### 2.5 工作模式
- **单次转换**: 触发一次转换后进入低功耗
- **连续转换**: 持续采样，可配置数据速率

---

## 三、API 设计

### 3.1 配置结构
```c
typedef enum {
    ADS1115_MUX_0_GND       = 0x4,   // AIN0
    ADS1115_MUX_1_GND       = 0x5,   // AIN1
    ADS1115_MUX_2_GND       = 0x6,   // AIN2
    ADS1115_MUX_3_GND       = 0x7,   // AIN3
    ADS1115_MUX_0_1         = 0x0,   // AIN0 - AIN1
    ADS1115_MUX_0_3         = 0x1,   // AIN0 - AIN3
    ADS1115_MUX_1_3         = 0x2,   // AIN1 - AIN3
    ADS1115_MUX_2_3         = 0x3,   // AIN2 - AIN3
} ads1115_mux_t;

typedef enum {
    ADS1115_PGA_6_144V      = 0x0,   // ±6.144V
    ADS1115_PGA_4_096V      = 0x1,   // ±4.096V
    ADS1115_PGA_2_048V      = 0x2,   // ±2.048V
    ADS1115_PGA_1_024V      = 0x3,   // ±1.024V
    ADS1115_PGA_0_512V      = 0x4,   // ±0.512V
    ADS1115_PGA_0_256V      = 0x5,   // ±0.256V
} ads1115_pga_t;

typedef enum {
    ADS1115_DR_8SPS         = 0x0,
    ADS1115_DR_16SPS        = 0x1,
    ADS1115_DR_32SPS        = 0x2,
    ADS1115_DR_64SPS        = 0x3,
    ADS1115_DR_128SPS       = 0x4,
    ADS1115_DR_250SPS       = 0x5,
    ADS1115_DR_475SPS       = 0x6,
    ADS1115_DR_860SPS       = 0x7,
} ads1115_dr_t;

typedef struct {
    i2c_port_t i2c_num;         // I2C 端口号
    uint8_t dev_addr;           // 设备地址 (0x48-0x4B)
    ads1115_mux_t mux;          // 输入通道配置
    ads1115_pga_t pga;          // PGA 增益
    ads1115_dr_t dr;            // 数据速率
    bool continuous_mode;       // true=连续转换, false=单次转换
} ads1115_config_t;
```

### 3.2 核心接口

#### 设备管理
```c
// 初始化设备管理器
int ads1115_manager_init(void);

// 注册设备
int ads1115_manager_register_device(const ads1115_config_t *config);

// 注销设备
int ads1115_manager_unregister_device(uint8_t device_id);

// 获取设备
ads1115_device_t* ads1115_manager_get_device(uint8_t device_id);
```

#### 数据采集
```c
// 读取 ADC 原始值 (16位有符号)
int ads1115_read_raw(ads1115_device_t *device, int16_t *value);

// 读取电压值 (已转换)
int ads1115_read_voltage(ads1115_device_t *device, float *voltage);

// 转换原始值为电压
float ads1115_raw_to_voltage(int16_t raw, ads1115_pga_t pga);
```

#### 配置控制
```c
// 设置输入通道
int ads1115_set_mux(ads1115_device_t *device, ads1115_mux_t mux);

// 设置 PGA 增益
int ads1115_set_pga(ads1115_device_t *device, ads1115_pga_t pga);

// 设置采样率
int ads1115_set_rate(ads1115_device_t *device, ads1115_dr_t dr);

// 触发单次转换
int ads1115_trigger_conversion(ads1115_device_t *device);

// 等待转换完成
int ads1115_wait_for_conversion(ads1115_device_t *device, uint32_t timeout_ms);

// 检查转换是否完成
bool ads1115_is_conversion_ready(ads1115_device_t *device);
```

---

## 四、Shell 命令设计

参考 `fz235_shell.c` 实现单元测试命令。

### 命令结构
```
ads1115 <sub-command> [arguments...]
```

### 子命令列表
| 命令 | 格式 | 说明 |
|------|------|------|
| `init` | `init <i2c> <addr>` | 初始化设备 |
| `deinit` | `deinit <id>` | 注销设备 |
| `read` | `read <id>` | 读取电压值 |
| `read-raw` | `read-raw <id>` | 读取原始 ADC 值 |
| `set-mux` | `set-mux <id> <mux>` | 设置输入通道 |
| `set-pga` | `set-pga <id> <pga>` | 设置 PGA 增益 |
| `set-rate` | `set-rate <id> <rate>` | 设置采样率 |
| `status` | `status <id>` | 显示设备状态 |
| `list` | `list` | 列出所有设备 |

### 使用示例
```bash
# 初始化设备 (I2C0, 地址 0x48)
ads1115 init 0 0x48

# 读取电压值
ads1115 read 0

# 读取原始值
ads1115 read-raw 0

# 设置为差分模式 AIN0-AIN1
ads1115 set-mux 0 0

# 设置 PGA 为 ±2.048V
ads1115 set-pga 0 2

# 设置采样率为 128 SPS
ads1115 set-rate 0 4

# 显示设备状态
ads1115 status 0

# 列出所有设备
ads1115 list
```

---

## 五、错误码定义

```c
#define ADS1115_OK              0
#define ADS1115_ERR_INVALID_ARG -1
#define ADS1115_ERR_I2C         -2
#define ADS1115_ERR_TIMEOUT     -3
#define ADS1115_ERR_NO_DEVICE   -4
#define ADS1115_ERR_MAX_DEVICES -5
#define ADS1115_ERR_NOT_INIT    -6
```

---

## 六、电压转换公式

根据手册，电压转换公式为：

```
Voltage = (RawADC / 32768.0) × FSR

其中:
- RawADC: 16位有符号值 (-32768 ~ +32767)
- FSR: 根据PGA设置的满量程范围
```

预定义的 LSB 大小：
| PGA | LSB 大小 (V) |
|-----|--------------|
| ±6.144V | 6.144 / 32768 = 0.0001875 |
| ±4.096V | 4.096 / 32768 = 0.000125 |
| ±2.048V | 2.048 / 32768 = 0.0000625 |
| ±1.024V | 1.024 / 32768 = 0.00003125 |
| ±0.512V | 0.512 / 32768 = 0.000015625 |
| ±0.256V | 0.256 / 32768 = 0.0000078125 |

---

## 七、文件结构

```
app/drivers/extern_device/ads/
├── ads1115.h                 # 主头文件 (API 定义)
├── ads1115.c                 # 核心驱动实现
├── ads1115_priv.h            # 私有定义 (寄存器、结构)
├── ads1115_shell.h           # Shell 命令头文件
├── ads1115_shell.c           # Shell 命令实现
├── ads1115_device_demand.md  # 本文档
└── ads1115.pdf               # 数据手册
```

---

## 八、参考文件

- 数据手册: `ads1115.pdf`
- Shell 参考: `app/drivers/extern_device/fz235/fz235_shell.c`
