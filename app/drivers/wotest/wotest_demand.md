# 工厂测试模块 (WOTEST) 需求文档

## 一、产品概述

### 1.1 模块功能
WOTEST (Workplace Test) 是飞控电源板测试工装模块，用于自动化检测电源板的各项电气参数。

### 1.2 测试项目
| 测试项 | 测量设备 | 测量参数 |
|--------|----------|----------|
| 舵机供电 | FZ235 #0 | 电压、电流 |
| 飞控供电 | FZ235 #1 | 电压、电流 |
| 总供电 | ADS1115 | 电压、电流 |

### 1.3 判定逻辑
- 每项参数在参考值±容差范围内 → 该项**通过**
- 六项全部通过 → **总状态通过**

---

## 二、硬件连接

### 2.1 引脚定义

| 设备 | 接口 | TX | RX | 其他 |
|------|------|-----|-----|------|
| 舵机供电 FZ235 | UART0 | GPIO9 | GPIO10 | - |
| 飞控供电 FZ235 | UART1 | GPIO11 | GPIO12 | - |
| 总供电 ADS1115 | I2C0 | SDA=GPIO6 | SCL=GPIO7 | - |
| 串口屏幕 | UART2 | GPIO13 | GPIO14 | - |

### 2.2 ADS1115 通道配置
| 通道 | MUX | 测量项 | 说明 |
|------|-----|--------|------|
| A0 | ADS1115_MUX_0_GND | 总电压 | 经分压电路 |
| A1 | ADS1115_MUX_1_GND | 总电流 | 经分流器/电流传感器 |

### 2.3 ADS1115 工作模式
| 配置项 | 值 | 说明 |
|--------|-----|------|
| 转换模式 | 连续转换 | continuous_mode = true |
| 数据速率 | 128 SPS | ADS1115_DR_128SPS |
| 轮询频率 | 50 Hz | 专用线程定时读取 |

---

## 三、依赖模块（已实现）

### 3.1 FZ235 电子负载驱动
**头文件**：`app/drivers/extern_device/fz235/fz235.h`

**核心API**：
```c
// 设备管理器
void fz235_manager_init(void);
int fz235_manager_register_device(const fz235_config_t *config);
fz235_device_t* fz235_manager_get_device(uint8_t device_id);

// 控制
int fz235_init(fz235_device_t *device, const fz235_config_t *config);
int fz235_start(fz235_device_t *device);           // 开启数据上传
int fz235_stop(fz235_device_t *device);
int fz235_load_on(fz235_device_t *device);         // 开启负载
int fz235_load_off(fz235_device_t *device);

// 参数设置
int fz235_set_current(fz235_device_t *device, float current);

// 数据获取
const fz235_realtime_data_t* fz235_get_realtime_data(fz235_device_t *device);

// 回调
void fz235_set_callback(fz235_device_t *device,
                        fz235_data_callback_t callback, void *user_data);
```

**数据结构**：
```c
typedef struct {
    float voltage;          // 电压 (V)
    float current;          // 电流 (A)
    float capacity;         // 容量 (Ah)
    float power;            // 功率 (W)
    bool is_valid;          // 数据是否有效
} fz235_realtime_data_t;
```

### 3.2 ADS1115 ADC 驱动
**头文件**：`app/drivers/extern_device/ads/ads1115.h`

**核心API**：
```c
// 设备管理器
void ads1115_manager_init(void);
int ads1115_manager_register_device(const ads1115_config_t *config);
ads1115_device_t* ads1115_manager_get_device(uint8_t device_id);

// 读取
int ads1115_read_voltage(ads1115_device_t *device, float *voltage);
int ads1115_read_raw(ads1115_device_t *device, int16_t *value);

// 通道切换
int ads1115_set_mux(ads1115_device_t *device, ads1115_mux_t mux);
```

### 3.3 滤波器模块
**头文件**：`app/utils/filter/filter.h`

```c
// 二阶巴特沃斯低通滤波器
typedef struct {
    float b0, b1, b2;         // 前向系数
    float a1, a2;             // 反馈系数
    float x1, x2;             // 输入历史
    float y1, y2;             // 输出历史
} lpf_2nd_t;

void lpf_2nd_init(lpf_2nd_t *lpf, float cutoff_freq, float sample_rate);
float lpf_2nd_update(lpf_2nd_t *lpf, float input);
```

---

## 四、代码架构

### 4.1 文件结构
```
app/drivers/wotest/
├── wotest.h                  # 模块头文件
├── wotest.c                  # 模块实现
├── wotest_shell.h            # Shell命令（可选）
├── wotest_shell.c
├── uart_screen/              # 串口屏幕驱动
│   ├── uart_screen.h
│   └── uart_screen.c
├── image/                    # 界面设计图
│   ├── 1.png
│   └── 2.png
└── wotest_demand.md          # 本文档
```

### 4.2 初始化流程
```c
int wotest_init(void)
{
    // 1. 初始化FZ235管理器
    fz235_manager_init();

    // 2. 注册舵机供电FZ235 (UART0, TX=9, RX=10)
    fz235_config_t servo_config = {
        .uart_num = 0,
        .baudrate = 9600,
        .tx_pin = 9,
        .rx_pin = 10,
    };
    fz235_manager_register_device(&servo_config);

    // 3. 注册飞控供电FZ235 (UART1, TX=11, RX=12)
    fz235_config_t fc_config = {
        .uart_num = 1,
        .baudrate = 9600,
        .tx_pin = 11,
        .rx_pin = 12,
    };
    fz235_manager_register_device(&fc_config);

    // 4. 初始化ADS1115管理器
    ads1115_manager_init();

    // 5. 注册ADS1115 (I2C0, ADDR=0x48, SDA=6, SCL=7)
    ads1115_config_t ads_config = {
        .i2c_num = 0,
        .dev_addr = 0x48,
        .sda_gpio = 6,
        .scl_gpio = 7,
        .mux = ADS1115_MUX_0_GND,    // 默认A0通道
        .pga = ADS1115_PGA_4_096V,
        .dr = ADS1115_DR_860SPS,     // 最高采样率
        .continuous_mode = true,     // 连续转换模式
    };
    ads1115_manager_register_device(&ads_config);

    // 5.1 启动ADS1115轮询线程（50Hz）
    os_thread_create(&s_ads_thread, "ads_poll",
                     ads1115_poll_thread, NULL,
                     4096, OS_PRIORITY_NORMAL);
    g_ads_poll_running = true;

    // 6. 初始化滤波器
    lpf_2nd_init(&s_voltage_filter, 10.0f, 1.0f);    // fc=10Hz, fs=1Hz
    lpf_2nd_init(&s_current_filter, 10.0f, 1.0f);

    // 7. 初始化串口屏幕
    uart_screen_init();

    // 8. 启动FZ235数据上传（1Hz）
    fz235_start(fz235_manager_get_device(0));  // 舵机
    fz235_start(fz235_manager_get_device(1));  // 飞控

    return 0;
}
```

---

## 五、电压/电流转换

### 5.1 转换函数（实测校准）
**文件**：`app/drivers/wotest/wotest_utils.c`

```c
/**
 * @brief ADS1115原始值转换为实际电压（考虑分压）
 * @param raw ADC原始值
 * @return 实际电压值 (V)
 * @note 需要通过实测校准 VOLTAGE_DIVIDER_RATIO
 */
float ads1115_convert_to_voltage(int16_t raw)
{
    // 默认值：分压比 10:1（待实测校准）
    // 校准方法：输入已知电压Vin，测量ADC值Vadc，计算 Ratio = Vin / Vadc
    float adc_voltage = (float)raw * ADS1115_LSB_4_096V;
    return adc_voltage * VOLTAGE_DIVIDER_RATIO;
}

/**
 * @brief ADS1115原始值转换为实际电流（考虑分流器/电流传感器）
 * @param raw ADC原始值
 * @return 实际电流值 (A)
 * @note 需要通过实测校准 CURRENT_SENSE_GAIN
 */
float ads1115_convert_to_current(int16_t raw)
{
    // 默认值：100mV/A 传感器（待实测校准）
    // 校准方法：输入已知电流Iin，测量ADC值Vadc，计算 Gain = Iin / Vadc
    float adc_voltage = (float)raw * ADS1115_LSB_4_096V;
    return adc_voltage * CURRENT_SENSE_GAIN;
}
```

### 5.2 校准系数
```c
// 硬件转换系数（需实测校准）
#define VOLTAGE_DIVIDER_RATIO_DEFAULT   10.0f   // 默认分压比 10:1
#define CURRENT_SENSE_GAIN_DEFAULT      10.0f   // 默认 100mV/A -> 10A/V

// 校准后的系数（可通过Shell命令修改并临时生效）
static float s_voltage_divider_ratio = VOLTAGE_DIVIDER_RATIO_DEFAULT;
static float s_current_sense_gain = CURRENT_SENSE_GAIN_DEFAULT;
```

### 5.3 校准命令（Shell）
```c
// 设置分压比校准值
wotest calibrate voltage <ratio>

// 设置电流增益校准值
wotest calibrate current <gain>

// 查看当前校准值
wotest calibrate show
```

---

## 六、测试状态管理

### 6.1 数据结构
```c
typedef enum {
    TEST_ITEM_SERVO_VOLTAGE = 0,    // 舵机电压
    TEST_ITEM_SERVO_CURRENT,        // 舵机电流
    TEST_ITEM_FC_VOLTAGE,           // 飞控电压
    TEST_ITEM_FC_CURRENT,           // 飞控电流
    TEST_ITEM_TOTAL_VOLTAGE,        // 总电压
    TEST_ITEM_TOTAL_CURRENT,        // 总电流
    TEST_ITEM_COUNT
} test_item_t;

typedef struct {
    float reference;        // 参考值
    float measured;         // 实测值（滤波后）
    float tolerance;        // 容差
    bool passed;            // 是否通过
} test_item_state_t;

typedef struct {
    test_item_state_t items[TEST_ITEM_COUNT];
    bool all_passed;        // 总状态
    bool load_enabled;      // 负载开关状态
} wotest_state_t;
```

### 6.2 判定逻辑
```c
void wotest_update_status(void)
{
    bool all_passed = true;

    for (int i = 0; i < TEST_ITEM_COUNT; i++) {
        float diff = fabs(s_state.items[i].measured - s_state.items[i].reference);
        s_state.items[i].passed = (diff <= s_state.items[i].tolerance);
        if (!s_state.items[i].passed) {
            all_passed = false;
        }
    }

    s_state.all_passed = all_passed;
}
```

---

## 七、串口屏幕协议

### 7.1 通信参数
- **接口**：UART2
- **波特率**：115200
- **数据位**：8
- **停止位**：1
- **校验位**：无

### 7.2 数据格式
所有数据使用 `uint16_t` 传输，浮点数转换公式：
```
发送值 = round(实际值 × 100)
例如：24.1435V → 2414
```

### 7.3 协议定义（固定长度帧）

#### 帧结构
```
+------+------+------+------+------+--------+
| HEAD | CMD  | LEN  | DATA | CRC  | TAIL  |
+------+------+------+------+------+--------+
| 0x5A | 1B   | 1B   | N B  | 1B   | 0xA5  |
+------+------+------+------+------+--------+
```

- **HEAD**: 帧头 `0x5A`
- **CMD**: 命令字节
- **LEN**: 数据长度（不包括HEAD、CMD、LEN、CRC、TAIL）
- **DATA**: 数据内容
- **CRC**: 校验和（CMD+LEN+DATA所有字节之和的低8位）
- **TAIL**: 帧尾 `0xA5`

#### MCU → 屏幕 命令
| CMD | 说明 | DATA格式 | 总长度 |
|-----|------|----------|--------|
| 0x01 | 上报6个测量值 | uint16_t[6] | 16 |
| 0x02 | 上报6项状态 | uint8_t[6] | 10 |
| 0x03 | 上报总状态 | uint8_t | 5 |

**测量值格式（CMD=0x01）**：
```c
uint16_t data[6] = {
    (uint16_t)(servo_voltage * 100),    // 舵机电压 (24.14V -> 2414)
    (uint16_t)(servo_current * 100),    // 舵机电流 (1.50A -> 150)
    (uint16_t)(fc_voltage * 100),       // 飞控电压
    (uint16_t)(fc_current * 100),       // 飞控电流
    (uint16_t)(total_voltage * 100),    // 总电压
    (uint16_t)(total_current * 100),    // 总电流
};
```

**状态格式（CMD=0x02）**：
```c
uint8_t data[6] = {
    servo_voltage_passed ? 1 : 0,
    servo_current_passed ? 1 : 0,
    fc_voltage_passed ? 1 : 0,
    fc_current_passed ? 1 : 0,
    total_voltage_passed ? 1 : 0,
    total_current_passed ? 1 : 0,
};
```

#### 屏幕 → MCU 命令
| CMD | 说明 | DATA格式 | 总长度 |
|-----|------|----------|--------|
| 0x10 | 设置参考值 | uint16_t[6] | 16 |
| 0x11 | 设置负载电流 | uint16_t[2] | 7 |
| 0x12 | 负载开关控制 | uint8_t | 5 |
| 0x20 | 请求测量数据 | 无 | 4 |

#### 数据大小端
- 多字节数据：**大端模式**（高字节在前）

#### 接收状态机
```c
typedef enum {
    RX_STATE_HEAD,
    RX_STATE_CMD,
    RX_STATE_LEN,
    RX_STATE_DATA,
    RX_STATE_CRC,
    RX_STATE_TAIL,
} rx_state_t;
```

---

## 八、配置参数（宏定义）

```c
// 默认参考值
#define WOTEST_DEFAULT_SERVO_VOLTAGE_REF   12.0f   // 舵机参考电压 (V)
#define WOTEST_DEFAULT_SERVO_CURRENT_REF   1.0f    // 舵机参考电流 (A)
#define WOTEST_DEFAULT_FC_VOLTAGE_REF      5.0f    // 飞控参考电压 (V)
#define WOTEST_DEFAULT_FC_CURRENT_REF      0.5f    // 飞控参考电流 (A)
#define WOTEST_DEFAULT_TOTAL_VOLTAGE_REF   12.0f   // 总参考电压 (V)
#define WOTEST_DEFAULT_TOTAL_CURRENT_REF   2.0f    // 总参考电流 (A)

// 默认负载电流
#define WOTEST_DEFAULT_SERVO_LOAD_CURRENT  1.0f    // 舵机负载电流 (A)
#define WOTEST_DEFAULT_FC_LOAD_CURRENT     0.5f    // 飞控负载电流 (A)

// 容差设置
#define WOTEST_VOLTAGE_TOLERANCE_ABS       0.5f    // 电压容差 ±0.5V
#define WOTEST_CURRENT_TOLERANCE_PCT       0.1f    // 电流容差 ±10%

// 滤波器参数
#define WOTEST_FILTER_CUTOFF_FREQ          10.0f   // 截止频率 (Hz)
#define WOTEST_FILTER_SAMPLE_RATE_IDLE     1.0f    // 空闲采样率 (Hz)
#define WOTEST_FILTER_SAMPLE_RATE_ACTIVE   10.0f   // 负载开启采样率 (Hz)

// 硬件转换系数（待实测确认）
#define VOLTAGE_DIVIDER_RATIO              10.0f   // 分压比
#define CURRENT_SENSE_RESISTOR             0.01f   // 分流器阻值 (Ω)
```

---

## 九、更新频率控制

| 数据源 | 更新频率 | 方式 |
|--------|----------|------|
| FZ235（舵机/飞控） | 1 Hz | 设备主动上传 |
| ADS1115（总供电） | 50 Hz | 轮询线程读取 |
| 串口屏幕更新 | 1-10 Hz | 根据负载状态调整 |

### 9.1 ADS1115 轮询线程
```c
/**
 * @brief ADS1115数据轮询线程（50Hz）
 */
static void ads1115_poll_thread(void *arg)
{
    ads1115_device_t *ads_dev = ads1115_manager_get_device(0);
    int16_t raw_voltage, raw_current;

    while (g_ads_poll_running) {
        // 切换到A0通道读取总电压
        ads1115_set_mux(ads_dev, ADS1115_MUX_0_GND);
        ads1115_read_raw(ads_dev, &raw_voltage);
        s_total_voltage = lpf_2nd_update(&s_voltage_filter,
                                         ads1115_convert_to_voltage(raw_voltage));

        // 切换到A1通道读取总电流
        ads1115_set_mux(ads_dev, ADS1115_MUX_1_GND);
        ads1115_read_raw(ads_dev, &raw_current);
        s_total_current = lpf_2nd_update(&s_current_filter,
                                         ads1115_convert_to_current(raw_current));

        // 20ms周期（50Hz）
        os_thread_sleep(20);
    }
}
```

### 9.2 滤波器参数
```c
// 初始化滤波器（50Hz采样率）
lpf_2nd_init(&s_voltage_filter, 10.0f, 50.0f);    // fc=10Hz, fs=50Hz
lpf_2nd_init(&s_current_filter, 10.0f, 50.0f);
```

---

## 十、API 设计

```c
// 初始化/反初始化
int wotest_init(void);
void wotest_deinit(void);

// 负载控制
int wotest_load_on(void);
int wotest_load_off(void);
int wotest_set_servo_load_current(float current);
int wotest_set_fc_load_current(float current);

// 参数设置/获取
int wotest_set_reference(test_item_t item, float value);
const wotest_state_t* wotest_get_state(void);

// 数据更新
void wotest_update(void);
int wotest_start_auto_update(uint32_t interval_ms);
void wotest_stop_auto_update(void);
```

---

## 十一、设计确认事项

| 序号 | 确认项 | 设计方案 |
|------|--------|----------|
| 1 | 串口屏幕协议 | 固定长度帧：`[HEAD][CMD][LEN][DATA][CRC][TAIL]` |
| 2 | 分压/分流系数 | 默认值写入代码，预留Shell校准接口，后期实测调整 |
| 3 | 参考值存储 | 不使用NVS，每次上电使用宏定义默认值 |
| 4 | ADS1115读取 | 轮询模式，50Hz线程连续读取，不使用中断 |

### 11.1 全局变量定义
```c
// ADS1115轮询线程
static os_thread_t s_ads_thread;
static bool g_ads_poll_running = false;

// 滤波器实例
static lpf_2nd_t s_voltage_filter;
static lpf_2nd_t s_current_filter;

// 测量值（滤波后）
static float s_total_voltage = 0.0f;
static float s_total_current = 0.0f;
```

### 11.2 ADS1115 轮询线程实现
```c
/**
 * @brief ADS1115数据轮询线程（50Hz）
 * @note 连续转换模式，交替读取A0/A1通道
 */
static void ads1115_poll_thread(void *arg)
{
    ads1115_device_t *ads_dev = ads1115_manager_get_device(0);
    int16_t raw_value;
    float voltage, current;

    SYS_LOG_INF("ADS1115 poll thread started (50Hz)");

    while (g_ads_poll_running) {
        // 读取A0通道（总电压）
        ads1115_set_mux(ads_dev, ADS1115_MUX_0_GND);
        if (ads1115_read_raw(ads_dev, &raw_value) == ADS1115_OK) {
            voltage = ads1115_convert_to_voltage(raw_value);
            s_total_voltage = lpf_2nd_update(&s_voltage_filter, voltage);
        }

        // 读取A1通道（总电流）
        ads1115_set_mux(ads_dev, ADS1115_MUX_1_GND);
        if (ads1115_read_raw(ads_dev, &raw_value) == ADS1115_OK) {
            current = ads1115_convert_to_current(raw_value);
            s_total_current = lpf_2nd_update(&s_current_filter, current);
        }

        // 20ms周期（50Hz）
        os_thread_sleep(20);
    }

    SYS_LOG_INF("ADS1115 poll thread stopped");
}

/**
 * @brief 启动ADS1115轮询线程
 */
int wotest_start_ads_poll(void)
{
    if (g_ads_poll_running) {
        return 0;  // 已在运行
    }

    g_ads_poll_running = true;
    return os_thread_create(&s_ads_thread, "ads_poll",
                           ads1115_poll_thread, NULL,
                           4096, OS_PRIORITY_NORMAL);
}

/**
 * @brief 停止ADS1115轮询线程
 */
void wotest_stop_ads_poll(void)
{
    g_ads_poll_running = false;
    // 等待线程退出
    os_thread_sleep(50);
}
```

---

## 十二、参考文件

- `app/drivers/extern_device/fz235/fz235.h` - FZ235驱动API
- `app/drivers/extern_device/ads/ads1115.h` - ADS1115驱动API
- `app/utils/filter/filter.h` - 滤波器API
- `app/drivers/wotest/image/1.png` - 界面设计图1
- `app/drivers/wotest/image/2.png` - 界面设计图2
