# 工厂测试模块 (WOTEST) 需求文档 v2.0

## 一、产品概述

### 1.1 模块功能
WOTEST (Workplace Test) 是飞控电源板测试工装模块，用于自动化检测电源板的各项电气参数。

### 1.2 测试项目分类
| 测试类型 | 说明 | 测量项目 |
|----------|------|----------|
| **静态测试** | 未开启负载时的电气参数 | 6项（电压×3、电流×3） |
| **动态测试** | 开启负载后的电气参数 | 6项（电压×3、电流×3） |

### 1.3 测量设备对应表
| 测试项 | 测量设备 | 测量参数 |
|--------|----------|----------|
| 舵机供电 | FZ235 #0 | 电压、电流 |
| 飞控供电 | FZ235 #1 | 电压、电流 |
| 总供电 | ADS1115 | 电压、电流 |

### 1.4 判定逻辑
- 每项参数在参考值±容差范围内 → 该项**通过**
- **静态测试6项全通过** → 静态测试状态通过
- **动态测试6项全通过** → 动态测试状态通过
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
            │ 测试结束           ┌────────▼────────┐
            └────────────────────│  开启负载       │
                                 └────────┬────────┘
                                          │
                                 ┌────────▼────────┐
                                 │  动态测试阶段   │
                                 │  (负载开启)     │
                                 └────────┬────────┘
                                          │
                       ┌──────────────────┼──────────────────┐
                       │ 6个测试项，每项对比2秒                 │
                       └──────────────────┼──────────────────┘
                                          │
                                 ┌────────▼────────┐
                                 │  动态全部通过？  │
                                 └────┬───────┬────┘
                             No   │        │ Yes
                     ┌─────────────┘        └──────────┐
                     │ 发送动态失败码                 │
                     │ 测试结束          ┌────────────▼─────────┐
                     └───────────────────│  发送测试通过码       │
                                         │  关闭负载             │
                                         └──────────────────────┘
```

### 2.2 测试详细说明

#### 2.2.1 触发条件
- **触发方式**：串口屏幕发送启动命令（见协议章节）
- **触发响应**：
  - 清除上一次测试的所有缓存数据
  - 复位所有测试状态
  - 进入静态测试阶段

#### 2.2.2 静态测试阶段
1. **前提条件**：负载处于关闭状态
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
2. **启动动作**：开启 FZ235 负载
3. **测试流程**：
   - 按顺序测试6个项目（同静态）
   - 每个项目持续对比 **2秒**
   - 每 100ms 采样一次（10Hz），共20次采样
4. **判定规则**：同静态测试
5. **标志位**：每通过一项，动态标志位+1
6. **失败处理**：任一项不通过 → 立即停止 → 发送动态失败码 → 关闭负载 → 测试结束

#### 2.2.4 测试完成
- **全部通过**：发送测试通过码 → 关闭负载
- **任一失败**：发送对应错误码 → 关闭负载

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

#### MCU → 屏幕 新增命令

| CMD | 名称 | 说明 | DATA格式 | 总长度 |
|-----|------|------|----------|--------|
| 0x50 | **TEST_STATUS** | 测试状态上报 | 详见下文 | 可变 |
| 0x51 | **TEST_RESULT** | 测试结果上报 | uint8_t | 5 |

### 3.3 测试状态帧格式（CMD=0x50）

```c
/**
 * @brief 测试状态结构（MCU → 屏幕）
 */
typedef struct {
    uint8_t test_phase;        // 测试阶段：0=空闲, 1=静态测试, 2=动态测试, 3=完成
    uint8_t static_passed;     // 静态已通过项数 (0-6)
    uint8_t dynamic_passed;    // 动态已通过项数 (0-6)
    uint8_t current_item;      // 当前测试项 (0-5, 255=无)
    uint16_t send_count;       // 发送计数器（累计）
} __attribute__((packed)) wotest_test_status_t;
```

**帧结构**：`[HEAD][0x50][LEN=7][phase][static_pass][dynamic_pass][current_item][count_hi][count_lo][CRC][TAIL]`

### 3.4 测试结果帧格式（CMD=0x51）

```c
/**
 * @brief 测试结果码（MCU → 屏幕）
 */
typedef enum {
    TEST_RESULT_IDLE          = 0x00,   // 空闲/无测试
    TEST_RESULT_STATIC_PASS   = 0x01,   // 静态测试通过
    TEST_RESULT_DYNAMIC_PASS  = 0x02,   // 动态测试通过
    TEST_RESULT_ALL_PASS      = 0x03,   // 全部通过
    TEST_RESULT_STATIC_FAIL   = 0x10,   // 静态测试失败
    TEST_RESULT_DYNAMIC_FAIL  = 0x20,   // 动态测试失败
} wotest_test_result_t;
```

**失败码详细定义**：

| 错误码 | 含义 |
|--------|------|
| 0x10 | 静态测试-飞控电压不通过 |
| 0x11 | 静态测试-飞控电流不通过 |
| 0x12 | 静态测试-舵机电压不通过 |
| 0x13 | 静态测试-舵机电流不通过 |
| 0x14 | 静态测试-总电压不通过 |
| 0x15 | 静态测试-总电流不通过 |
| 0x20 | 动态测试-飞控电压不通过 |
| 0x21 | 动态测试-飞控电流不通过 |
| 0x22 | 动态测试-舵机电压不通过 |
| 0x23 | 动态测试-舵机电流不通过 |
| 0x24 | 动态测试-总电压不通过 |
| 0x25 | 动态测试-总电流不通过 |
| 0x03 | 测试全部通过 |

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
| 0x20 | 请求测量数据 | 保留 |
| 0x21 | 请求对比数据 | 保留 |

---

## 四、NVS 参数扩展

### 4.1 新增参数项

```c
/**
 * @brief WOTEST 参考值配置（扩展版）
 */
typedef struct {
    /* 静态参考值（原有） */
    float reference[6];         // 静态测试参考值

    /* 动态参考值（新增） */
    float dynamic_reference[6]; // 动态测试参考值

    /* 静态负载电流（原有） */
    float servo_load_current;
    float fc_load_current;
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
    WOTEST_STATE_DYNAMIC_TEST,       // 动态测试中
    WOTEST_STATE_COMPLETED,          // 测试完成
    WOTEST_STATE_ERROR,              // 测试失败
} wotest_factory_state_t;

/**
 * @brief 工厂测试上下文
 */
typedef struct {
    wotest_factory_state_t state;    // 当前状态
    uint8_t static_pass_count;       // 静态通过计数
    uint8_t dynamic_pass_count;      // 动态通过计数
    uint8_t current_item;            // 当前测试项
    uint32_t item_start_time;        // 当前项开始时间
    uint16_t send_count;             // 发送计数
    bool load_was_enabled;           // 负载原始状态（测试结束后恢复）
    uint8_t last_error_code;         // 最后错误码
} wotest_factory_context_t;
```

### 5.2 状态转换表

| 当前状态 | 事件 | 下一状态 | 动作 |
|----------|------|----------|------|
| IDLE | 收到START命令 | STATIC_TEST | 清除缓存，复位计数器 |
| STATIC_TEST | 当前项通过(2s) | STATIC_TEST (下一项) | 计数器+1 |
| STATIC_TEST | 当前项失败 | ERROR | 发送失败码，结束 |
| STATIC_TEST | 全部6项通过 | DYNAMIC_TEST | 开启负载 |
| DYNAMIC_TEST | 当前项通过(2s) | DYNAMIC_TEST (下一项) | 计数器+1 |
| DYNAMIC_TEST | 当前项失败 | ERROR | 发送失败码，关闭负载 |
| DYNAMIC_TEST | 全部6项通过 | COMPLETED | 发送通过码，关闭负载 |
| ERROR/COMPLETED | 收到START命令 | STATIC_TEST | 重新开始 |

---

## 六、硬件连接（原有关）

### 6.1 引脚定义

| 设备 | 接口 | TX | RX | 其他 |
|------|------|-----|-----|------|
| 舵机供电 FZ235 | UART0 | GPIO9 | GPIO10 | - |
| 飞控供电 FZ235 | UART1 | GPIO11 | GPIO12 | - |
| 总供电 ADS1115 | I2C0 | SDA=GPIO6 | SCL=GPIO7 | - |
| 串口屏幕 | UART2 | GPIO13 | GPIO14 | - |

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

### 9.3 滤波器模块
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
| 2.0 | 2026-04-09 | 添加静态/动态测试分离、工厂测试流程、错误码定义 |
| 1.0 | 2026-04-01 | 初始版本 |

---

## 十二、待确认事项

| 序号 | 确认项 | 设计方案 |
|------|--------|----------|
| 1 | 动态参考值默认值 | 按静态值的95%设置（考虑负载压降） |
| 2 | 测试失败后负载处理 | 立即关闭负载，确保安全 |
| 3 | NVS存储键值 | 扩展现有 `wotest_reference` 结构 |
| 4 | 测试中断恢复 | 支持重新触发，清除上次状态 |
