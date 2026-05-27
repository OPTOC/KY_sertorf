# 工厂测试模块 (WOTEST) 需求文档 v2.0

## 一、产品概述

### 1.1 模块功能
WOTEST (Workplace Test) 是飞控电源板测试工装模块，用于自动化检测电源板的各项电气参数。

### 1.2 测试项目分类
| 测试类型 | 说明 | 测量项目 |
|----------|------|----------|
| **静态测试** | 未开启负载时的电气参数 | 6项（飞控电压/电流、舵机电压/电流、总电压/总电流） |
| **动态测试** | 分阶段开启负载后的电气参数 | 6项（阶段1: 总电压/电流；阶段2: 飞控电压/电流、舵机电压/电流） |

### 1.3 测量设备对应表
| 测试项 | 测量设备 | 测量参数 |
|--------|----------|----------|
| 舵机供电 | FZ235 #2 (CH9434 UART2) | 电压、电流 |
| 飞控供电 | FZ235 #3 (CH9434 UART3) | 电压、电流 |
| 总供电 | ADS1115 | 电压、电流 |

**负载控制设备**：

| 设备 | 接口 | 用途 |
|------|------|------|
| ESC 负载 | FZ235 #1 (CH9434 UART1) | 动态测试阶段1：控制负载电流并检测总电流/总电压 |
| 飞控负载 | FZ235 #3 | 动态测试阶段2：控制负载电流并检测飞控电压/电流 |
| 舵机负载 | FZ235 #2 | 动态测试阶段2：控制负载电流并检测舵机电压/电流 |

### 1.4 判定逻辑
- 每项参数在参考值±容差范围内 → 该项**通过**
- **静态测试6项全通过** → 静态测试状态通过
- **动态测试6项全通过**（阶段1: 2项 + 阶段2: 4项）→ 动态测试状态通过
- **静态+动态都通过** → **总测试状态通过**

---

## 二、工厂测试流程

### 2.1 测试流程图
```
                    ┌─────────────────┐
                    │  等待触发命令   │
                    └────────┬────────┘
                             │ 触发
                             ▼
                    ┌─────────────────┐
                    │  清除缓存/复位  │
                    └────────┬────────┘
                             │
                    ┌────────▼────────┐
                    │  静态测试阶段   │
                    │  (负载关闭)     │
                    └────────┬────────┘
                             │
              ┌──────────────┼──────────────┐
              │ 6个测试项，每项对比2秒       │
              └──────────────┼──────────────┘
                             │
                    ┌────────▼────────┐
                    │  静态全部通过？  │
                    └────┬───────┬────┘
                    No  │        │ Yes
            ┌───────────┘        └──────────┐
            │ 发送静态失败码               │
            │ 测试结束           ┌────────▼────────────┐
            └─────────────────────│  动态测试阶段       │
                                  └────────┬───────────┘
                                           │
                         ┌─────────────────┴─────────────────┐
                         │  动态阶段1：仅开启 ESC 负载          │
                         │  检测总电流、总电压                  │
                         └────────┬───────────────────────────┘
                                  │ 通过
                         ┌────────▼────────────┐
                         │  动态阶段2：开启 FC   │
                         │  和 SER 负载         │
                         │  检测各通道电压电流   │
                         └────────┬────────────┘
                                  │ 通过
                         ┌────────▼────────────┐
                         │  发送测试通过码        │
                         │  关闭所有负载          │
                         └───────────────────────┘

动态测试失败时 → 发送对应失败码 → 关闭所有负载 → 测试结束
```

### 2.2 测试详细说明

#### 2.2.1 触发条件
- **触发方式**：串口屏幕发送启动命令（见协议章节）
- **触发响应**：
  - 清除上一次测试的所有缓存数据
  - 复位所有测试状态
  - 进入静态测试阶段

#### 2.2.2 静态测试阶段
1. **前提条件**：所有负载处于关闭状态（ESC 用于控制动态测试负载，非测量对象）
2. **测试流程**：
   - 按顺序测试6个项目（飞控电压、飞控电流、舵机电压、舵机电流、总电压、总电流）
   - 每个项目持续对比 **2秒**
   - 每 100ms 采样一次（10Hz），共20次采样
   - 计算容差范围内的通过率
3. **判定规则**：2秒内所有采样点都在容差范围内 → 该项通过
4. **标志位**：每通过一项，静态标志位+1
5. **失败处理**：任一项不通过 → 立即停止 → 发送静态失败码 → 测试结束

#### 2.2.3 动态测试阶段
1. **前提条件**：静态测试全部通过
2. **动态阶段1：ESC 负载测试**
   - 启动动作：仅开启 ESC 负载（FZ235 #1）
   - 测试项目：总电压、总电流（共2项）
   - 每项持续对比 **2秒**，每 100ms 采样一次
   - 判定规则：2秒内所有采样点都在容差范围内 → 该项通过
   - 失败处理：任一项不通过 → 发送动态阶段1失败码 → 关闭负载 → 测试结束

3. **动态阶段2：FC/SER 负载测试**
   - 启动动作：开启 FC 负载（FZ235 #3）和 SER 负载（FZ235 #2），保持 ESC 负载开启
   - 测试项目：飞控电压、飞控电流、舵机电压、舵机电流（共4项）
   - 每项持续对比 **2秒**，每 100ms 采样一次
   - 判定规则：同阶段1
   - 失败处理：任一项不通过 → 发送动态阶段2失败码 → 关闭所有负载 → 测试结束

4. **标志位**：
   - 阶段1通过：动态标志位+2（总电压、总电流）
   - 阶段2通过：动态标志位+4（飞控电压/电流、舵机电压/电流）

#### 2.2.4 测试完成
- **全部通过**：动态阶段1+阶段2全部通过 → 发送测试通过码 → 关闭所有负载
- **任一失败**：发送对应错误码 → 关闭所有负载

---

## 三、串口屏幕协议扩展

### 3.1 帧结构（不变）
```
+------+------+------+------+------+--------+
| HEAD | CMD  | LEN  | DATA | CRC  | TAIL  |
+------+------+------+------+------+--------+
| 0x5A | 1B   | 1B   | N B  | 1B   | 0xA5  |
+------+------+------+------+------+--------+
```

### 3.2 新增命令定义

#### 屏幕 → MCU 新增命令

| CMD | 名称 | 说明 | DATA格式 | 总长度 |
|-----|------|------|----------|--------|
| 0x30 | **FACTORY_TEST_START** | 启动工厂测试 | 无 | 4 |
| 0x31 | **SET_DYNAMIC_REF** | 设置动态参考值 | uint16_t[6] | 16 |
| 0x32 | **GET_TEST_STATUS** | 获取测试状态 | 无 | 4 |
| 0x33 | **SET_STATIC_REF** | 设置静态参考值 | uint16_t[6] | 16 |
| 0x36 | **FACTORY_TEST_START_KEY** | 按键触发启动工厂测试（等效按键按下启动） | 无 | 4 |
| 0x37 | **SET_STATIC_TOL** | 设置静态容差值 | uint16_t[6] (×100) | 16 |
| 0x38 | **SET_DYNAMIC_TOL** | 设置动态容差值 | uint16_t[6] (×100) | 16 |
| 0x39 | **GET_STATIC_TOL** | 获取静态容差值 | 无 | 4 |
| 0x3A | **GET_DYNAMIC_TOL** | 获取动态容差值 | 无 | 4 |

#### MCU → 屏幕 新增命令

| CMD | 名称 | 说明 | DATA格式 | 总长度 |
|-----|------|------|----------|--------|
| 0x50 | **TEST_STATUS** | 测试状态上报 | 详见下文 | 可变 |
| 0x51 | **TEST_RESULT** | 测试结果上报 | uint8_t | 5 |
| 0x52 | **KEY_TRIGGER_MODE** | 按键触发工厂测试模式状态通知 | uint8_t (0=关闭, 1=开启) | 5 |
| 0x53 | **KEY_RELEASE** | 按键松开通知 | 无 | 4 |
| 0x39 | **STATIC_TOL** | 静态容差值上报 | uint16_t[6] (×100) | 16 |
| 0x3A | **DYNAMIC_TOL** | 动态容差值上报 | uint16_t[6] (×100) | 16 |

### 3.3 测试状态帧格式（CMD=0x50）

```c
/**
 * @brief 测试状态结构（MCU → 屏幕）
 */
typedef struct {
    uint8_t test_phase;        // 测试阶段：0=空闲, 1=静态测试, 2=动态阶段1(ESC), 3=动态阶段2(FC/SER), 4=完成
    uint8_t static_passed;     // 静态已通过项数 (0-6)
    uint8_t dynamic_passed;    // 动态已通过项数 (0-6: 阶段1×2 + 阶段2×4)
    uint8_t current_item;      // 当前测试项 (0-5, 255=无)
    uint16_t send_count;       // 发送计数器（累计）
} __attribute__((packed)) wotest_test_status_t;
```

**帧结构**：`[HEAD][0x50][LEN=7][phase][static_pass][dynamic_pass][current_item][count_hi][count_lo][CRC][TAIL]`

```c
/**
 * @brief 测试结果码（MCU → 屏幕）
 */
typedef enum {
    TEST_RESULT_IDLE            = 0x00,   // 空闲/无测试
    TEST_RESULT_STATIC_PASS     = 0x01,   // 静态测试通过
    TEST_RESULT_DYN1_PASS       = 0x02,   // 动态阶段1（ESC）通过
    TEST_RESULT_DYN2_PASS       = 0x03,   // 动态阶段2（FC/SER）通过
    TEST_RESULT_ALL_PASS        = 0x04,   // 全部通过
    TEST_RESULT_STATIC_FAIL     = 0x10,   // 静态测试失败
    TEST_RESULT_DYN1_FAIL        = 0x20,   // 动态阶段1（ESC）失败
    TEST_RESULT_DYN2_FAIL        = 0x30,   // 动态阶段2（FC/SER）失败
} wotest_test_result_t;
```

**失败码详细定义**：

| 错误码 | 含义 |
|--------|------|
| 0x10~0x17 | 静态测试失败（详见下表） |
| 0x20 | 动态阶段1-总电压不通过 |
| 0x21 | 动态阶段1-总电流不通过 |
| 0x30 | 动态阶段2-飞控电压不通过 |
| 0x31 | 动态阶段2-飞控电流不通过 |
| 0x32 | 动态阶段2-舵机电压不通过 |
| 0x33 | 动态阶段2-舵机电流不通过 |

**静态测试失败码**：

| 错误码 | 含义 |
|--------|------|
| 0x10 | 静态测试-飞控电压不通过 |
| 0x11 | 静态测试-飞控电流不通过 |
| 0x12 | 静态测试-舵机电压不通过 |
| 0x13 | 静态测试-舵机电流不通过 |
| 0x14 | 静态测试-总电压不通过 |
| 0x15 | 静态测试-总电流不通过 |

### 3.5 保留的原有命令

| CMD | 说明 | 状态 |
|-----|------|------|
| 0x01 | 上报6个测量值 | 保留 |
| 0x02 | 上报6项状态 | 保留 |
| 0x03 | 上报总状态 | 保留 |
| 0x04 | 发送对比数据 | 保留 |
| 0x10 | 设置参考值（保留兼容，推荐使用0x33） | 保留 |
| 0x11 | 设置负载电流 | 保留 |
| 0x12 | 负载开关控制 | 保留 |
| 0x12+DATA | 负载开关子命令: 0x00=启动FC/SERVO, 0x01=停止, 0x02=开启, 0x03=关闭, 0x04=开启ESC, 0x05=关闭ESC | 保留 |
| 0x20 | 请求测量数据 | 保留 |
| 0x21 | 请求对比数据 | 保留 |

---

## 四、NVS 参数扩展

### 4.1 新增参数项

```c
/**
 * @brief WOTEST 参考值配置（6项测试 + ESC负载控制）
 */
typedef struct {
    /* 静态参考值（6项） */
    float reference[6];         // 静态测试参考值

    /* 动态参考值（6项） */
    float dynamic_reference[6]; // 动态测试参考值

    /* 负载电流配置 */
    float servo_load_current;    // 舵机负载电流
    float fc_load_current;      // 飞控负载电流
    float esc_load_current;      // ESC 负载电流
} wotest_reference_config_t;
```

### 4.2 参数索引映射

| 索引 | 测试项 | 静态参考值 | 动态参考值 |
|------|--------|-----------|-----------|
| 0 | 飞控电压 | reference[0] | dynamic_reference[0] |
| 1 | 飞控电流 | reference[1] | dynamic_reference[1] |
| 2 | 舵机电压 | reference[2] | dynamic_reference[2] |
| 3 | 舵机电流 | reference[3] | dynamic_reference[3] |
| 4 | 总电压 | reference[4] | dynamic_reference[4] |
| 5 | 总电流 | reference[5] | dynamic_reference[5] |

### 4.3 默认值定义

```c
// 静态测试默认参考值
#define WOTEST_DEFAULT_STATIC_FC_VOLTAGE_REF      5.0f
#define WOTEST_DEFAULT_STATIC_FC_CURRENT_REF      0.5f
#define WOTEST_DEFAULT_STATIC_SERVO_VOLTAGE_REF   12.0f
#define WOTEST_DEFAULT_STATIC_SERVO_CURRENT_REF   1.0f
#define WOTEST_DEFAULT_STATIC_TOTAL_VOLTAGE_REF   12.0f
#define WOTEST_DEFAULT_STATIC_TOTAL_CURRENT_REF   2.0f

// 动态测试默认参考值（通常会比静态值略低，因为有负载压降）
#define WOTEST_DEFAULT_DYNAMIC_FC_VOLTAGE_REF     4.8f
#define WOTEST_DEFAULT_DYNAMIC_FC_CURRENT_REF     0.5f
#define WOTEST_DEFAULT_DYNAMIC_SERVO_VOLTAGE_REF  11.5f
#define WOTEST_DEFAULT_DYNAMIC_SERVO_CURRENT_REF  1.0f
#define WOTEST_DEFAULT_DYNAMIC_TOTAL_VOLTAGE_REF  11.5f
#define WOTEST_DEFAULT_DYNAMIC_TOTAL_CURRENT_REF  2.0f
```

---

## 五、工厂测试状态机设计

### 5.1 状态机定义

```c
/**
 * @brief 工厂测试状态
 */
typedef enum {
    WOTEST_STATE_IDLE = 0,           // 空闲状态
    WOTEST_STATE_STATIC_TEST,        // 静态测试中
    WOTEST_STATE_DYNAMIC_TEST_1,     // 动态测试阶段1（ESC负载）
    WOTEST_STATE_DYNAMIC_TEST_2,     // 动态测试阶段2（FC/SER负载）
    WOTEST_STATE_COMPLETED,          // 测试完成
    WOTEST_STATE_ERROR,              // 测试失败
} wotest_factory_state_t;

/**
 * @brief 工厂测试上下文
 */
typedef struct {
    wotest_factory_state_t state;    // 当前状态
    uint8_t static_pass_count;       // 静态通过计数 (0-6)
    uint8_t dynamic_pass_count;      // 动态通过计数 (0-6: 阶段1×2 + 阶段2×4)
    uint8_t current_item;            // 当前测试项
    uint32_t item_start_time;        // 当前项开始时间
    uint16_t send_count;             // 发送计数
    bool esc_load_was_enabled;       // ESC 负载原始状态
    bool fc_load_was_enabled;        // FC 负载原始状态
    bool ser_load_was_enabled;       // SER 负载原始状态
    uint8_t last_error_code;         // 最后错误码
} wotest_factory_context_t;
```

### 5.2 状态转换表

| 当前状态 | 事件 | 下一状态 | 动作 |
|----------|------|----------|------|
| IDLE | 收到START命令 | STATIC_TEST | 清除缓存，复位计数器 |
| STATIC_TEST | 当前项通过(2s) | STATIC_TEST (下一项) | 计数器+1 |
| STATIC_TEST | 当前项失败 | ERROR | 发送静态失败码，结束 |
| STATIC_TEST | 全部6项通过 | DYNAMIC_TEST_1 | 仅开启 ESC 负载 |
| DYNAMIC_TEST_1 | 当前项通过(2s) | DYNAMIC_TEST_1 (下一项) | 计数器+1 |
| DYNAMIC_TEST_1 | 当前项失败 | ERROR | 发送动态阶段1失败码，关闭负载 |
| DYNAMIC_TEST_1 | 2项全部通过 | DYNAMIC_TEST_2 | 开启 FC 和 SER 负载 |
| DYNAMIC_TEST_2 | 当前项通过(2s) | DYNAMIC_TEST_2 (下一项) | 计数器+1 |
| DYNAMIC_TEST_2 | 当前项失败 | ERROR | 发送动态阶段2失败码，关闭负载 |
| DYNAMIC_TEST_2 | 4项全部通过 | COMPLETED | 发送通过码，关闭所有负载 |
| ERROR/COMPLETED | 收到START命令 | STATIC_TEST | 重新开始 |

---

## 六、硬件连接

### 6.1 引脚定义

**ESP32-S3 与 CH9434 SPI 连接**：

| ESP32-S3 | CH9434M | 说明 |
|----------|---------|------|
| GPIO17 | SPI_SCK (引脚3) | SPI 时钟 |
| GPIO18 | SPI_CS (引脚6) | SPI 片选 |
| GPIO16 | SPI_MOSI (引脚4) | SPI 主输出从输入 |
| GPIO15 | SPI_MISO (引脚5) | SPI 主输入从输出 |

**CH9434 UART 通道与 FZ235 连接**：

| CH9434 UART 通道 | FZ235 设备 | 用途 |
|-----------------|-----------|------|
| UART1 | FZ235 #1 | ESC 负载测试 |
| UART2 | FZ235 #2 | 舵机供电（预留） |
| UART3 | FZ235 #3 | 飞控供电（预留） |

**其他外设**：

| 设备 | 接口 | 说明 |
|------|------|------|
| 串口屏幕 | UART0 (GPIO9/10) | 测试状态显示 |
| 总供电 ADS1115 | I2C0 (GPIO6/7) | 总电压/电流测量 |

### 6.2 ADS1115 通道配置
| 通道 | MUX | 测量项 | 说明 |
|------|-----|--------|------|
| A0 | ADS1115_MUX_0_GND | 总电压 | 经分压电路 |
| A1 | ADS1115_MUX_1_GND | 总电流 | 经分流器/电流传感器 |

---

## 七、API 接口扩展

### 7.1 工厂测试相关 API

```c
/**
 * @brief 启动工厂测试
 * @return 0=成功启动, <0=失败
 */
int wotest_factory_start(void);

/**
 * @brief 停止工厂测试
 * @param close_load 是否关闭负载
 */
void wotest_factory_stop(bool close_load);

/**
 * @brief 获取工厂测试状态
 * @return 工厂测试上下文指针
 */
const wotest_factory_context_t* wotest_factory_get_status(void);

/**
 * @brief 设置静态参考值
 * @param item 测试项
 * @param value 参考值
 */
int wotest_set_static_reference(wotest_item_t item, float value);

/**
 * @brief 设置动态参考值
 * @param item 测试项
 * @param value 参考值
 */
int wotest_set_dynamic_reference(wotest_item_t item, float value);

/**
 * @brief 批量设置静态参考值
 * @param values 6个参考值数组
 */
int wotest_set_static_references(const float values[6]);

/**
 * @brief 批量设置动态参考值
 * @param values 6个参考值数组
 */
int wotest_set_dynamic_references(const float values[6]);

/**
 * @brief 保存参考值到 NVS
 * @param save_static 是否保存静态参考值
 * @param save_dynamic 是否保存动态参考值
 */
int wotest_save_references(bool save_static, bool save_dynamic);
```

### 7.2 原有 API（保留兼容）

```c
// 初始化/反初始化
int wotest_init(void);
void wotest_deinit(void);

// 负载控制
int wotest_load_on(void);
int wotest_load_off(void);
int wotest_set_servo_load_current(float current);
int wotest_set_fc_load_current(float current);

// 参数设置/获取（旧接口，操作静态参考值）
int wotest_set_reference(wotest_item_t item, float value);
const wotest_state_t* wotest_get_state(void);

// 数据更新
void wotest_update(void);
int wotest_start_auto_update(uint32_t interval_ms);
void wotest_stop_auto_update(void);

// 校准
void wotest_set_calibration(float voltage_ratio, float current_gain);
void wotest_get_calibration(wotest_calib_t *calib);
```

---

## 八、时序参数

| 参数 | 值 | 说明 |
|------|-----|------|
| 测试项采样周期 | 100ms | 10Hz |
| 单项测试持续时间 | 2000ms | 2秒，共20次采样 |
| 状态上报频率 | 10Hz | 与采样频率同步 |
| 测试切换延迟 | 500ms | 静态→动态，等待负载稳定 |

---

## 九、依赖模块

### 9.1 FZ235 电子负载驱动
**头文件**：`app/drivers/extern_device/fz235/fz235.h`

### 9.2 ADS1115 ADC 驱动
**头文件**：`app/drivers/extern_device/ads/ads1115.h`

### 9.3 FZ235 电子负载驱动
**头文件**：`app/drivers/extern_device/fz235/fz235.h`

### 9.4 CH9434 SPI 转 UART 驱动
**头文件**：`app/drivers/data_port/ch9434/ch9434_port.h`

### 9.4 滤波器模块
**头文件**：`app/utils/filter/filter.h`

---

## 十、文件结构

```
app/drivers/wotest/
├── wotest.h                  # 模块头文件
├── wotest.c                  # 模块实现
├── wotest_factory.h          # 工厂测试子模块头文件（新增）
├── wotest_factory.c          # 工厂测试子模块实现（新增）
├── wotest_shell.h            # Shell命令
├── wotest_shell.c
├── uart_screen/
│   ├── uart_screen.h
│   └── uart_screen.c
├── image/                    # 界面设计图
│   ├── 1.png
│   └── 2.png
└── wotest_demand.md          # 本文档
```

---

## 十一、更新日志

| 版本 | 日期 | 变更说明 |
|------|------|----------|
| 2.2 | 2026-05-14 | 新增 FZ235 #2 用于 ESC 负载控制测试，扩展静态/动态测试项 |
| 2.1 | 2026-05-14 | 新增第十二章 FZ235 ESC 负载控制功能说明 |
| 2.0 | 2026-04-09 | 添加静态/动态测试分离、工厂测试流程、错误码定义 |
| 1.0 | 2026-04-01 | 初始版本 |

---

## 十二、FZ235 ESC 负载控制

### 12.1 功能概述

FZ235 电子负载用于 ESC（Electronic Speed Controller）负载测试，支持通过 CH9434 SPI 转 UART 芯片扩展的 sb_data_port 接口控制电子负载设备。

**核心功能**：
- 负载控制：开启/关闭负载功能
- 参数设置：电流、电压保护阈值、过流保护、过功率保护
- 保护功能：欠压保护(LVP)、过压保护(OVP)、过流保护(OCP)、过功率保护(OPP)
- 容量限制：最大放电容量(OAH)、最大放电时间(OHP)
- 实时监控：定时上传电压、电流、容量等数据

### 12.2 硬件连接

**CH9434 SPI 转 UART 连接**：

| ESP32-S3 | CH9434M | 说明 |
|----------|---------|------|
| GPIO17 | SPI_SCK (引脚3) | SPI 时钟 |
| GPIO18 | SPI_CS (引脚6) | SPI 片选 |
| GPIO16 | SPI_MOSI (引脚4) | SPI 主输出从输入 |
| GPIO15 | SPI_MISO (引脚5) | SPI 主输入从输出 |

| CH9434M UART通道 | 连接目标 | 说明 |
|-----------------|----------|------|
| UART1 | FZ235 (ESC) | ESC 负载控制 |
| UART2 | FZ235 (SER) | 舵机负载控制（预留） |
| UART3 | FZ235 (FC) | 飞控负载控制（预留） |

### 12.3 通信协议

**物理层**：
- 接口类型：UART (经 CH9434 SPI 转 UART)
- CH9434 设备 ID：0（当前使用单芯片）
- UART 通道号：1（ESC）、2（SER）、3（FC）
- 波特率：9600 (默认，可配置)
- 数据位：8，停止位：1，校验位：无

**命令格式**：所有命令以字符串形式发送，**无需添加换行符**。

| 命令 | 格式 | 说明 |
|------|------|------|
| 开启上传 | `start` | 设备开始定时上传数据 |
| 关闭上传 | `stop` | 设备停止定时上传数据 |
| 开启负载 | `on` | 开启负载功能，设备开始工作 |
| 关闭负载 | `off` | 关闭负载功能，设备停止工作 |
| 设置电流 | `x.xxA` | 设置负载电流，单位：安培 |
| 欠压保护 | `LVP:xx.x` | 设置欠压保护阈值，单位：伏特 |
| 过压保护 | `OVP:xx.x` | 设置过压保护阈值，单位：伏特 |
| 过流保护 | `OCP:x.xx` | 设置过流保护阈值，单位：安培 |
| 过功率保护 | `OPP:xx.xx` | 设置过功率保护阈值，单位：瓦特 |
| 最大容量 | `OAH:x.xxx` | 设置最大放电容量，单位：Ah |
| 最大时间 | `OHP:xx:xx` | 设置最大放电时间，格式：时:分 |
| 读取参数 | `read` | 读取当前设备参数设置 |

**响应格式**：
- 成功：`success` (不区分大小写)
- 失败：`fail` (不区分大小写)

**实时数据格式**：`xx.xxV,x.xxA,x.xxxAh,xx.xxW`
示例：`12.50V,1.500A,0.500Ah,18.75W`

### 12.4 数据结构

```c
/**
 * @brief 实时数据结构
 */
typedef struct {
    float voltage;          /* 电压 (V) */
    float current;          /* 电流 (A) */
    float capacity;         /* 容量 (Ah) */
    float power;            /* 功率 (W) */
    bool is_valid;          /* 数据是否有效 */
} fz235_realtime_data_t;

/**
 * @brief 保护参数结构
 */
typedef struct {
    float lvp;              /* 欠压保护 (V) */
    float ovp;              /* 过压保护 (V) */
    float ocp;              /* 过流保护 (A) */
    float opp;              /* 过功率保护 (W) */
    float oah;              /* 最大容量 (Ah) */
    uint16_t ohp_hour;      /* 最大时间-小时 */
    uint16_t ohp_min;       /* 最大时间-分钟 */
} fz235_protection_t;

/**
 * @brief 设备配置结构
 */
typedef struct {
    uint8_t ch9434_device_id;       /* CH9434 设备 ID (0-1) */
    uint8_t uart_ch;                 /* CH9434 UART 通道号 (1=ESC, 2=SER, 3=FC) */
    uint32_t baudrate;               /* 波特率 (默认 9600) */
    uint16_t buffer_size;            /* 接收缓冲区大小 */
    uint8_t frame_timeout_ms;         /* 帧超时时间 (0=流模式) */
} fz235_config_t;
```

### 12.5 API 接口

```c
// 初始化/反初始化
int fz235_init(fz235_device_t *device, const fz235_config_t *config);
void fz235_deinit(fz235_device_t *device);

// 负载控制
int fz235_load_on(fz235_device_t *device);
int fz235_load_off(fz235_device_t *device);

// 数据上传控制
int fz235_start(fz235_device_t *device);
int fz235_stop(fz235_device_t *device);

// 参数设置
int fz235_set_current(fz235_device_t *device, float current);
int fz235_set_lvp(fz235_device_t *device, float voltage);
int fz235_set_ovp(fz235_device_t *device, float voltage);
int fz235_set_ocp(fz235_device_t *device, float current);
int fz235_set_opp(fz235_device_t *device, float power);
int fz235_set_oah(fz235_device_t *device, float capacity);
int fz235_set_ohp(fz235_device_t *device, uint16_t hour, uint16_t minute);

// 数据获取
const fz235_realtime_data_t* fz235_get_realtime_data(fz235_device_t *device);
const fz235_protection_t* fz235_get_protection(fz235_device_t *device);

// 状态查询
bool fz235_is_initialized(fz235_device_t *device);
bool fz235_is_uploading(fz235_device_t *device);
bool fz235_is_loading(fz235_device_t *device);

// 设备管理器
void fz235_manager_init(void);
int fz235_manager_register_device(const fz235_config_t *config);
fz235_device_t* fz235_manager_get_device(uint8_t device_id);
int fz235_manager_unregister_device(uint8_t device_id);
uint8_t fz235_manager_get_device_count(void);
```

### 12.6 Shell 命令

```
fz235 <sub-command> [arguments...]

子命令：
  init <ch9434_id> <uart_ch> [baudrate]           初始化设备（ch9434_id: 0-1, uart_ch: 1=ESC, 2=SER, 3=FC）
  deinit <device_id>                               反初始化设备
  start <device_id>                                启动设备（开启上传）
  stop <device_id>                                 停止设备（关闭上传）
  on <device_id>                                   开启负载
  off <device_id>                                  关闭负载
  set-current <device_id> <A>                     设置负载电流
  set-lvp <device_id> <V>                          设置欠压保护
  set-ovp <device_id> <V>                          设置过压保护
  set-ocp <device_id> <A>                          设置过流保护
  set-opp <device_id> <W>                          设置过功率保护
  set-oah <device_id> <Ah>                          设置最大容量
  set-ohp <device_id> <hh:mm>                       设置最大放电时间
  read <device_id>                                 读取参数设置
  status <device_id>                               显示设备状态和实时数据
  list                                            列出所有设备

wotest <sub-command> [arguments...]

子命令：
  init                                        初始化 WOTEST 模块
  start                                       启动工厂测试
  stop                                        停止工厂测试
  status                                      显示测试状态
  ref <item> <value>                          设置静态参考值
  dyn-ref <item> <value>                      设置动态参考值
  load-on <device_id>                              开启指定负载（1=ESC, 2=SER, 3=FC）
  load-off <id>                               关闭指定负载
  esc-current <A>                             设置 ESC 负载电流
  esc-lvp <V>                                 设置 ESC 欠压保护
  esc-ovp <V>                                 设置 ESC 过压保护
  esc-ocp <A>                                 设置 ESC 过流保护
```

### 12.7 文件结构

```
app/drivers/extern_device/
└── fz235/
    ├── fz235.h                  # FZ235 驱动头文件
    ├── fz235.c                  # FZ235 驱动实现
    ├── fz235_shell.h            # Shell命令头文件
    └── fz235_shell.c            # Shell命令实现

app/drivers/data_port/
└── ch9434/
    ├── ch9434.h                 # CH9434 SPI 转 UART 驱动头文件
    ├── ch9434.c                 # CH9434 驱动实现
    ├── ch9434_spi.c             # SPI 接口实现
    └── ch9434_uart.c            # UART 通道实现
```

---

## 十三、待确认事项

| 序号 | 确认项 | 设计方案 |
|------|--------|----------|
| 1 | 动态参考值默认值 | 按静态值的95%设置（考虑负载压降） |
| 2 | 测试失败后负载处理 | 立即关闭所有负载，确保安全 |
| 3 | NVS存储键值 | 扩展现有 `wotest_reference` 结构至6项测试 + ESC负载 |
| 4 | 测试中断恢复 | 支持重新触发，清除上次状态 |
| 5 | CH9434 SPI 配置 | SPI mode 0, 频率 10MHz, GPIO15-18 |
| 6 | CH9434 UART 通道 | UART1=ESC, UART2=SER, UART3=FC |
| 7 | 数据上传周期 | 由 FZ235 设备内部控制，默认 1Hz |
| 8 | ESC 负载特殊参数 | 支持功率、容量保护（OAH、OHP） |
