# CH9434 SPI转4路UART驱动需求文档

> 详情参考 CH9434DS1.PDF 技术文档

## 1. 概述

CH9434 是一款 SPI 转 4 路 UART 的硬件 IC，内置 4 个独立的标准 16550 兼容 UART。ESP32 作为 SPI 主机，通过寄存器访问方式与 CH9434 通信。

## 2. 功能范围

### 2.1 驱动层（必须实现）
- SPI 主机初始化（SPI2）
- SPI 寄存器读写操作
- 芯片通讯正常检测（读写一致性验证）
- 每路 UART 参数配置（波特率、数据位、停止位、校验位、FIFO）
- 每路 UART 数据收发（FIFO 轮询读写）
- 可选：GPIO 操作、TNOW 控制、低功耗模式

### 2.2 应用层（本次不实现）
- 4 路 UART 与数据端口（sb_data_port）集成
- 中断处理
- 多线程安全

## 3. 硬件连接

| 信号 | ESP32 GPIO | 方向 | 备注 |
|------|-----------|------|------|
| SCK  | GPIO17    | ESP32 -> CH9434 | |
| SCS  | GPIO18    | ESP32 -> CH9434 (软件控制) | |
| MOSI | GPIO15    | ESP32 -> CH9434 (SDA) | |
| MISO | GPIO16    | CH9434 -> ESP32 (SDA) | **需要外部上拉电阻 (4.7kΩ)** |

| 晶振 | 32MHz     | 外接晶振，提供精确时钟基准 |

> **注意：MISO (SDO) 需要外部上拉。** CH9434 的 SDO 引脚实际表现为开漏输出而非数据手册标注的推挽输出。ESP32 内部上拉 (~45kΩ) 太弱，无法有效拉高。必须在 MISO 与 ESP32 之间串联 **4.7kΩ 外部上拉电阻** 至 3.3V。

> INT# 引脚本次不使用，采用轮询方式。

## 4. SPI 参数

| 参数 | 值 | 说明 |
|------|----|------|
| Host | SPI2 | ESP32 HSPI |
| Mode | 0 (CPOL=0, CPHA=1Edge) | 空闲低电平，第一个边沿采样 |
| Clock | 1 MHz | 初版，后续可调（建议不超过芯片限制） |
| Bit Order | MSB First | 高位先传 |
| CS | 软件控制 (GPIO18) | 每次传输前拉低，结束后拉高 |
| Data Width | 8 bit | 单字节传输 |

**SPI 传输格式（单字节操作）：**

```
Byte: [A6 A5 A4 A3 A2 A1 A0 R/W]
       寄存器地址(7位)    + 操作位
```

- R/W = 1: 读操作（发完地址字节后，从机通过 SDA 回传数据）
- R/W = 0: 写操作

**多字节连续操作：**
首字节为 `寄存器地址 | 操作位`，后续字节自动递增访问相邻寄存器地址（地址溢出时回绕到0x00）。

**CS 时序要求：** 每次 SPI 传输开始时 CS 拉低，传输结束后拉高。连续操作多字节时 CS 保持低电平。

## 5. 代码结构

```
app/drivers/extern_device/ch9434/
├── ch9434.h              # 寄存器定义、接口函数声明
├── ch9434.c              # 基础SPI读写、寄存器操作实现
├── ch9434_spi.c          # SPI初始化与传输封装
├── ch9434_uart.c         # 4路UART配置与数据收发
├── ch9434_test.c         # 通讯检测与回环测试
└── CMakeLists.txt        # 构建配置
```

## 6. 寄存器映射

### 6.1 全局寄存器（地址 0x40-0x7F）

#### CLK_CTRL_CFG (0x48) — 时钟控制
| Bit | 名称 | 说明 |
|-----|------|------|
| [7:6] | MOD | 时钟源选择：00=内置振荡器，01=外接晶振(XTAL)，10/11=外部时钟(EXTCLK) |
| 5 | XT_EN | 外部晶振使能（0=关闭，1=使能） |
| [4:0] | DIV | 分频系数 |

> **本模块配置：** MOD=01（外接晶振），XT_EN=1，DIV=0（不分频）。时钟频率 = 32MHz / (DIV+1) = 32MHz。

#### TNOW_CTRL_CFG (0x41) — TNOW 输出控制
| Bit | 名称 | 说明 |
|-----|------|------|
| [7:4] | POLAR | 各路 TNOW 极性：0=正常输出，1=反向输出 |
| [3:0] | EN | 各路 TNOW 使能：0=禁用，1=使能 |

#### FIFO_CTRL (0x42) — FIFO 控制
| Bit | 名称 | 说明 |
|-----|------|------|
| 4 | TR | 方向：0=读FIFO，1=写FIFO |
| [3:0] | UART_IDX | 串口号 (0-3) |

#### 其他全局寄存器
| 地址 | 名称 | 说明 |
|------|------|------|
| 0x43 | FIFO_CTRL_L | FIFO 数据低字节 |
| 0x44 | FIFO_CTRL_H | FIFO 数据高字节 |
| 0x7F | TEST_REG | 预留测试寄存器（可用于通讯检测） |

### 6.2 UART 寄存器（4路完全独立，基地址不同）

| 偏移 | 寄存器 | 读写 | 说明 |
|------|--------|------|------|
| 0x00 | RBR / THR / DLL | R/W | 接收缓冲(R) / 发送缓冲(W) / 除数低8位(DLAB=1) |
| 0x01 | IER / DLM | R/W | 中断使能(R) / 除数高8位(DLAB=1) |
| 0x02 | IIR / FCR | R/W | 中断标识(只读) / FIFO控制(只写) |
| 0x03 | LCR | W | 线控制寄存器 |
| 0x04 | MCR | W | 调制解调器控制 |
| 0x05 | LSR | R | 线状态寄存器 |
| 0x06 | MSR | R | 调制解调器状态 |
| 0x07 | SCR | R/W | 暂存寄存器（可用于通讯检测） |

#### LCR (0x03) — 线控制寄存器
| Bit | 名称 | 说明 |
|-----|------|------|
| 7 | DLAB | 除数寄存器访问锁：1=访问DLL/DLM，0=访问RBR/THR/IER |
| 6 | BRK | 发送break：1=强制TX保持0（断开），0=正常 |
| 5 | PS1 | 校验选择位1（与PS0组合） |
| 4 | PS0 | 校验选择位0：00=保留，01=奇校验，10=偶校验，11=强制0(MARK) |
| 3 | PEN | 校验使能：1=使能校验，0=无校验 |
| 2 | STB | 停止位：1=2位停止位，0=1位停止位 |
| [1:0] | DLS | 数据长度：00=5位，01=6位，10=7位，11=8位 |

> **注意：** 需求文档初版将 STB 和 PEN 位偏移写反了。实际 LCR 寄存器布局为：
> bit5:4=PS(校验选择), bit3=PEN(校验使能), bit2=STB(停止位)。这与标准 16550 兼容。

#### LSR (0x05) — 线状态寄存器
| Bit | 名称 | 说明 |
|-----|------|------|
| 7 | ERRF | FIFO错误标志 |
| 6 | TEMT | 发送移位寄存器空：1=空，可写THR |
| 5 | THRE | 发送保持寄存器空：1=可写新数据 |
| 4 | BI | break中断：1=检测到break信号 |
| 3 | FE | 帧错误：1=停止位错误 |
| 2 | PE | 校验错误：1=校验位错误 |
| 1 | OE | 覆盖错误：1=新数据覆盖了未读数据 |
| 0 | DR | 数据就绪：1=FIFO中有数据可读 |

#### FCR (0x02 只写) — FIFO 控制寄存器
| Bit | 名称 | 说明 |
|-----|------|------|
| [7:6] | RT | 接收触发等级：00=1字节，01=16字节，10=32字节，11=56字节 |
| [5:3] | Reserved | 保留 |
| 2 | TLR | 发送触发等级（部分型号支持） |
| 1 | TFR | 发送FIFO复位：1=清空发送FIFO |
| 0 | RFR | 接收FIFO复位：1=清空接收FIFO |

**4路 UART 基地址：**
- UART0: 0x00
- UART1: 0x10
- UART2: 0x20
- UART3: 0x30

> **寄存器访问注意：** `ch9434_reg_write(基地址 + 偏移, val)` 可直接访问任意寄存器，无需关心基地址。

## 7. API 设计

### 7.1 初始化
```c
/**
 * @brief 初始化 CH9434 驱动
 * @param spi_freq SPI 时钟频率，默认 1MHz
 * @return 0=成功，负值=失败
 *
 * 初始化流程：
 * 1. 初始化 SPI2 主机（软件 CS，GPIO18）
 * 2. 配置时钟模式（MOD=01 外接晶振 32MHz）
 * 3. 等待芯片稳定（约 10ms）
 * 4. 执行通讯检测（SCR 读写验证）
 */
int ch9434_init(uint32_t spi_freq);

/**
 * @brief 检测 CH9434 是否通讯正常
 * @return true=正常，false=异常
 */
bool ch9434_is_ready(void);

/**
 * @brief 读取指定寄存器的值
 * @param addr 寄存器地址
 * @return 读取到的值
 */
uint8_t ch9434_reg_read(uint8_t addr);

/**
 * @brief 写入指定寄存器
 * @param addr 寄存器地址
 * @param val 要写入的值
 */
void ch9434_reg_write(uint8_t addr, uint8_t val);
```

### 7.2 UART 配置
```c
/**
 * @brief 配置单路 UART 参数
 * @param uart_idx 串口号 (0-3)
 * @param bps 波特率 (如 115200)
 * @param data_bits 数据位 (5-8)
 * @param stop_bits 停止位 (1=1位, 2=2位)
 * @param parity 校验位 (0=无, 1=奇, 2=偶)
 * @return 0=成功，负值=失败
 */
int ch9434_uart_config(uint8_t uart_idx, uint32_t bps,
                       uint8_t data_bits, uint8_t stop_bits, uint8_t parity);

/**
 * @brief 配置单路 UART 的 FIFO
 * @param uart_idx 串口号 (0-3)
 * @param enable 是否使能 FIFO (0=禁用, 1=使能)
 * @param rx_trig 接收触发等级 (0=1B, 1=16B, 2=32B, 3=56B)
 */
void ch9434_uart_fifo_config(uint8_t uart_idx, uint8_t enable, uint8_t rx_trig);
```

### 7.3 数据收发
```c
/**
 * @brief 读取接收 FIFO 中的数据
 * @param uart_idx 串口号 (0-3)
 * @param buf 数据缓存
 * @param len 最大读取长度
 * @return 实际读取的字节数
 */
int ch9434_uart_read(uint8_t uart_idx, uint8_t *buf, uint16_t len);

/**
 * @brief 写入发送 FIFO 数据
 * @param uart_idx 串口号 (0-3)
 * @param buf 数据缓存
 * @param len 数据长度
 * @return 实际写入的字节数
 */
int ch9434_uart_write(uint8_t uart_idx, const uint8_t *buf, uint16_t len);

/**
 * @brief 获取接收 FIFO 中的可读数据长度
 * @param uart_idx 串口号 (0-3)
 * @return 可读数据字节数
 */
uint16_t ch9434_uart_rx_len(uint8_t uart_idx);
```

### 7.4 错误码
```c
#define CH9434_OK           0
#define CH9434_ERR_SPI     -1   // SPI 初始化失败
#define CH9434_ERR_TIMEOUT -2   // 通讯检测超时
#define CH9434_ERR_VERIFY  -3   // 读写校验不一致
#define CH9434_ERR_PARAM   -4   // 参数错误
```

## 8. 波特率计算

**外部晶振 32MHz**。波特率公式：
```
divisor = 32000000 / (baud_rate * 16)
```

常用波特率配置：
| 波特率 | divisor (十进制) | DLL (hex) | DLM (hex) |
|--------|-----------------|-----------|-----------|
| 9600   | 208             | 0xD0      | 0x00      |
| 57600  | 34              | 0x22      | 0x00      |
| 115200 | 17              | 0x11      | 0x00      |
| 460800 | 4               | 0x04      | 0x00      |
| 921600 | 2               | 0x02      | 0x00      |

> divisor 必须为整数，实际波特率可能存在误差，可接受范围见 datasheet。

**配置步骤（需原子操作，CS 保持低电平）：**
1. 写 LCR，设置 DLAB=1（进入除数访问模式）
2. 写 DLL（除数低8位）
3. 写 DLM（除数高8位）
4. 写 LCR，恢复 DLAB=0（恢复正常寄存器访问）

> **重要：** 步骤1-4之间不得释放 CS，否则芯片可能处于不一致状态。

## 9. 通讯检测方案

利用 SCR (偏移0x07) 暂存寄存器进行读写一致性验证：

1. 读取 SCR 原始值并保存
2. 写入测试值 0x5A
3. 读取验证是否一致
4. 恢复原始值
5. 再写入 0xA5 重复验证
6. 3次均通过则认为芯片通讯正常

> 注意：SCR 属于 UART0 寄存器范围，访问地址为 0x00 + 0x07 = 0x07。

## 10. UART FIFO 说明

- 每路 UART 发送/接收 FIFO 各 1280 字节（CH9434 最大深度）
- 轮询方式读取时，读取 LSR 检查 DR 位，为1时从 RBR 读出数据
- 轮询方式发送时，检查 LSR 的 THRE 位，为1时向 THR 写入数据
- 通过 FCR 启用 FIFO 并设置触发等级（1B/16B/32B/56B）
- FCR 为只写寄存器，通过写 0x07 启用 FIFO + 16B 触发等级

## 11. 启动时序要求

1. 上电后等待 CH9434 稳定（约 10ms）
2. 初始化 ESP32 SPI2 主机
3. 配置时钟模式（CLK_CTRL_CFG = 0x51，即 MOD=01, XT_EN=1, DIV=0）
4. 等待时钟稳定（约 5ms）
5. 执行通讯检测
6. 配置各路 UART 参数

## 12. 已知硬件问题

### 12.1 MISO (SDO) 需要外部上拉

**问题现象：** 使用 ESP-IDF spi_master API 时，所有 SPI 读操作返回 0xFF。

**诊断输出（确认该问题）：**
```
GPIO init OK (CS=18 MISO=16 pull-up)   # 内部上拉已配置
Global[0x48] = 0xFF                   # 所有全局寄存器读0xFF
Reg[SCR] = 0x00                        # UART寄存器读0x00(reset默认值)
SCR write/read: W=0x5A R=0x00 FAIL    # SCR写入后读回0x00(应为0x5A)
```

**根本原因：** CH9434 的 SDO 引脚实际表现为开漏输出（而非数据手册标注的推挽输出）。ESP32 内部上拉电阻 (~45kΩ) 太弱，无法有效将 MISO 拉到高电平，导致 ESP32 MISO 始终读到浮动低电平（经 SPI 控制器返回 0xFF）。

**解决方案：** 在 MISO (GPIO16) 与 CH9434 SDO 之间串联 **4.7kΩ 外部上拉电阻** 至 3.3V。**内部上拉不足以替代外部电阻**。

**诊断命令：**
- `ch9434 auto` — 运行完整自动测试，会输出清晰的错误提示
- `ch9434 diag` — 运行 SPI 诊断，检查寄存器读写状态

## 13. 参考资料

| 来源 | 文件 | 说明 |
|------|------|------|
| 原厂数据手册 | CH9434DS1.PDF | 完整技术规格、SPI时序、寄存器定义 |
| STM32参考驱动 | CH9434EVT/CH9434.H | 寄存器定义、接口声明 |
| STM32参考驱动 | CH9434EVT/CH9434.C | 寄存器操作实现 |
| STM32参考示例 | CH9434EVT/MAIN.C | 初始化流程与中断处理示例 |
| ESP32 SPI参考 | ELRS sx1280-hal.c | SPI初始化与传输模式 |

## 14. 代码改进记录

### 14.1 已修复的问题

| 日期 | 问题 | 修复内容 |
|------|------|---------|
| 2026-05-12 | ch9434_init() 重复调用 _wait_chip_ready() | 删除重复的等待调用 |
| 2026-05-12 | MISO 返回 0xFF 导致进入死循环 | 改用 SYS_LOG_WRN 输出错误信息；ch9434_test.c 中所有 SYS_LOG_ERR 替换为 SYS_LOG_WRN |
| 2026-05-12 | MISO 内部上拉不足 | 配置 GPIO16 内部上拉，但经验证不足以替代外部 4.7kΩ 电阻 |
| 2026-05-12 | LCR 校验位偏移错误 (需求文档初版位定义错误) | 修正 `_build_lcr()` 函数，bit5:4=PS, bit3=PEN, bit2=STB |
| 2026-05-12 | TNOW 控制寄存器清零 mask 错误 | 修正 `ch9434_uart_tnow_set()` 使用 `(1U << idx)` 正确清零 |

### 14.2 已验证的内容

- SPI Mode 0 (CPOL=0, CPHA=0) ✅ 与 CH9434 数据手册一致
- 波特率除数公式 divisor = 32000000 / (baud × 16) ✅
- Burst 写 LCR+DLL+DLM 原子操作 ✅
- FIFO_CTRL 全局寄存器轮询方式 ✅
- SCR 读写一致性检测方案 ✅
- MISO 内部上拉 (~45kΩ) 不足以替代外部 4.7kΩ ✅
- ESP32 SYS_LOG_ERR 会触发 CONS_ABORT() 死循环，必须使用 SYS_LOG_WRN ✅

### 14.3 待硬件验证

- [ ] 外接 4.7kΩ MISO 上拉电阻后 SCR 读写一致性验证
- [ ] UART0 TX/RX 短接回环测试
- [ ] 波特率精度示波器测量

## 15. 测试验证

1. 烧录固件后，通过 ESP32 的 log UART (`/dev/ttyACM0`) 打印检测结果 （get_idf & get_idf & idf.py -p /dev/ttyACM0 build flash monitor）
2. 输出格式：`[CH9434] SPI init: OK | Clock config: OK | Chip ready: OK | SCR verify: OK`
3. 如果检测失败，打印具体失败阶段和错误码
4. UART0 已将 TX/RX 短接，进行回环测试：
   - 配置 UART0 为 115200 8N1
   - 写入测试数据（如 0x00-0xFF）
   - 立即读取并对比，验证数据一致
5. 时钟验证：可用示波器测量 CH9434 某路 UART 的 TX 输出，验证波特率精度