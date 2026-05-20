# Corewing 激活器私有串口协议（嵌入式对接文档）

> 版本：v1.0　|　最后更新：2026-05-20
> 适用范围：上位机（Corewing QC 测试客户端） ↔ 激活器（嵌入式设备）

激活器（嵌入式 MCU）通过 USB-CDC / TTL 串口与上位机连接，向上位机推送
**激活数据帧**；上位机收到后调用质量平台 `POST /api/activations/upload`
将数据落库，再向激活器回 ACK。本协议规定串口层的帧格式、报文集与状态机。

---

## 1. 物理层 / 串口参数

| 项 | 值 |
|---|---|
| 波特率 | **115200** |
| 数据位 | 8 |
| 校验位 | None |
| 停止位 | 1 |
| 流控 | None |
| 编码 | UTF-8（涉及字符串字段） |
| 字节序 | 多字节整数一律**小端**（little-endian） |

驱动建议：USB-CDC（最稳，免驱动；上位机以普通 COM 口枚举）。

---

## 2. 帧格式

```
偏移  0     1     2       3       4       5       6 .. (6 + N - 3)    最后 2 字节
     +-----+-----+-------+-------+-------+-------+-------------------+-----------+
     | AA  | 55  | LEN_L | LEN_H | OPCODE| SEQ   |   PAYLOAD ...     | CRC16 LE  |
     +-----+-----+-------+-------+-------+-------+-------------------+-----------+
```

- `SOF` = `0xAA 0x55`：帧起始定界符。
- `LEN`（u16 LE）= `OPCODE + SEQ + PAYLOAD` 的总字节数；最小 2，最大 `2 + 1024 = 1026`。
- `OPCODE`（u8）：见 §3 报文清单。
- `SEQ`（u8）：发送方自己的发送序号；每发出一帧 `+1`，wrap 自动回绕到 0。
- `PAYLOAD`：可空，最大 1024 字节。
- `CRC16`（u16 LE）：**CRC-16/CCITT-FALSE**
  - poly = `0x1021`，init = `0xFFFF`，无 reflect-in / reflect-out，xor-out = `0x0000`
  - 覆盖范围：从 `LEN_L` 到 `PAYLOAD` 最后一个字节（即 `LEN` + `OPCODE` + `SEQ` + `PAYLOAD`）。

整帧总长 = `6 + LEN` 字节。

### 2.1 CRC 参考实现（C）

```c
uint16_t crc16_ccitt_false(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= ((uint16_t)data[i]) << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}
```

测试向量：
| 输入 | CRC16 |
|------|-------|
| 空数据 | `0xFFFF` |
| `"123456789"` | `0x29B1` |

### 2.2 接收端容错

- 滑动查找 `0xAA 0x55`；中间任何"不是 0xAA 的字节"或"0xAA 后面不是 0x55"都直接丢弃。
- `LEN` > 1026 → 丢弃当前 `0xAA`，从下一个字节继续找 SOF（不要等"长帧"读完）。
- CRC 不通过 → 丢弃当前 `0xAA`，重新找 SOF。**不要**回 NACK；CRC 错的帧上对端 SEQ 也不可信。
- 不认识的 `OPCODE` → 回 `0x7F NACK`，reason = `0x02 UNKNOWN_OP`。
- payload 字段非法（JSON 解不出、长度不对等）→ 回 `0x7F NACK`，reason = `0x03 BAD_PAYLOAD`。

---

## 3. 报文清单（OPCODE）

方向：H→D = 上位机发到设备，D→H = 设备发到上位机。

| OPCODE | 名称 | 方向 | 用途 |
|--------|------|------|------|
| `0x01` | HELLO | H→D | 上位机进入激活页时主动握手，请求设备状态 |
| `0x81` | HELLO_ACK | D→H | 返回激活器固件 / 硬件 / UID |
| `0x02` | START | H→D | 开始监听：附带本会话配额 |
| `0x82` | START_ACK | D→H | 设备已接受 START；可附带状态码 |
| `0x03` | STOP | H→D | 主动停止本会话（用户点"停止"或离开页面） |
| `0x83` | STOP_ACK | D→H | 设备已停止；附本会话累计激活数 |
| `0x04` | HEARTBEAT | D→H | 设备每 2s 推送一次心跳（含已激活数、剩余配额） |
| `0x10` | ACTIVATION | D→H | **核心**：设备完成一台激活后推送数据帧 |
| `0x11` | ACTIVATION_SUCCESS | D→H | 设备侧 slave 激活确认完成后，通知上位机激活成功 |
| `0x90` | ACTIVATION_ACK | H→D | 上位机对一条 ACTIVATION 帧的最终判决 |
| `0x7F` | NACK | 双向 | 错帧 / 不认识的 op / payload 异常 |

---

## 4. 各报文 payload 详解

### 4.1 `0x01 HELLO`（H→D）
- payload：空（`LEN = 2`）。
- 设备应在 200 ms 内回 `0x81 HELLO_ACK`。

### 4.2 `0x81 HELLO_ACK`（D→H）

| 偏移 | 字段 | 长度 | 说明 |
|-----|------|------|------|
| 0 | `proto_ver` | u8 | 协议版本，本文档为 `0x01` |
| 1 | `hw_major` | u8 | 硬件主版本 |
| 2 | `hw_minor` | u8 | 硬件次版本 |
| 3 | `hw_patch` | u8 | 硬件 patch |
| 4 | `activator_uid` | 6B | 激活器自身 efuse MAC 地址 |
| 10 | `firmware` | N+1 | UTF-8 固件版本字符串，**null-terminated** |

最小总长 = `4 + 6 + 1 = 11` 字节。

### 4.3 `0x02 START`（H→D）

| 偏移 | 字段 | 长度 | 说明 |
|-----|------|------|------|
| 0 | `quota` | u32 LE | 本会话允许激活的台数，`> 0` |

设备规则：
- 接到 START 即进入 `READY` 状态，开始接收按键 / 触发激活动作。
- 设备应自己维护 `activated_count`，到达 `quota` 后自动进入 `IDLE`（并主动发 STOP_ACK，或等 ACTIVATION_ACK 的 QUOTA_REACHED）。
- START 的 SEQ 必须被设备记住并在 START_ACK 中回填到 payload[0]。

### 4.4 `0x82 START_ACK`（D→H）

| 偏移 | 字段 | 长度 | 说明 |
|-----|------|------|------|
| 0 | `ack_seq` | u8 | 被 ACK 的 START 帧 SEQ |
| 1 | `status` | u8 | `0 = OK`，`1 = BUSY（已经在 READY）`，`2 = INVALID_QUOTA` |

### 4.5 `0x03 STOP`（H→D）
- payload：空。

### 4.6 `0x83 STOP_ACK`（D→H）

| 偏移 | 字段 | 长度 | 说明 |
|-----|------|------|------|
| 0 | `ack_seq` | u8 | 被 ACK 的 STOP 帧 SEQ |
| 1 | `session_count` | u32 LE | 本会话累计成功激活数 |

### 4.7 `0x04 HEARTBEAT`（D→H）

设备进入 `READY` 后每 2 秒推送一次（建议 ±200 ms 抖动）。`IDLE` 状态不发心跳。

| 偏移 | 字段 | 长度 | 说明 |
|-----|------|------|------|
| 0 | `activated_count` | u32 LE | 本会话已成功激活数（仅成功 ACCEPTED 的） |
| 4 | `quota_remaining` | u32 LE | 配额剩余数 = `quota - activated_count` |

> 上位机收到心跳即认为激活器在线；连续 3 个心跳周期（6s）未收到 → 上位机自行降级提示。

### 4.8 `0x10 ACTIVATION`（D→H）— **本协议的核心数据帧**

payload 是 UTF-8 编码的 JSON 字符串（不带 BOM、单行紧凑）：

```json
{"deviceId":"F4-12-FA-44-7C-C8","firmwareVersion":"SERTRF","region":"SERTRF"}
```

| 字段 | 必填 | 长度限制 | 说明 |
|------|------|----------|------|
| `deviceId` | ✅ | ≤128 | 被激活产品的硬件 UID；格式为 MAC 地址十六进制字符串（如 `F4-12-FA-44-7C-C8`），与服务端 `activations.device_id` 同源 |
| `firmwareVersion` | ❌ | ≤64 | 产品系列标识（产品 Key，如 `SERTRF`） |
| `region` | ❌ | ≤64 | 区域 / 工位号 |
| `sn` | ❌ | ≤64 | 产品 SN；传了上位机会按 SN 反查 product / batch |
| `activatedAt` | ❌ | 19 字符 | `yyyy-MM-dd HH:mm:ss`，激活器本地时钟；不传时上位机用收到时刻兜底 |
| `remark` | ❌ | ≤500 | 备注 |

约束：
- payload 单帧 ≤ 1024 字节，**强烈建议字段精简**，不要塞额外业务字段（上位机会忽略）。
- 字段不可包含裸 NUL（`0x00`）字符——服务端会拒。
- 每条 ACTIVATION 的 `SEQ` 必须**单调递增**（wrap 后从 0 开始），用于帧序号追踪。

### 4.9 `0x90 ACTIVATION_ACK`（H→D）

上位机对每条 ACTIVATION 都会回**一次**最终判决（不会再补回）。
通过 MAC 地址精确定位目标设备，替代旧版使用 SEQ 的方式。

| 偏移 | 字段 | 长度 | 说明 |
|-----|------|------|------|
| 0 | `mac` | 6B | 被激活设备的 MAC 地址，用于精确匹配目标设备 |
| 6 | `status` | u8 | 判决码，见下表 |
| 7 | `reason` | N+1 | UTF-8 字符串 + null 终止，可能为空（直接 `0x00`） |

最小总长 = `7 + 1 = 8` 字节。

#### `status` 取值

| 值 | 名称 | 设备应做的事 |
|----|------|--------------|
| `0x00` | `ACCEPTED` | 已落库 / 计入计数；播放成功提示音；`activated_count++` |
| `0x01` | `DUPLICATE` | 该 deviceId 已激活过；**不计入计数**；播放提示音，让操作员处理 |
| `0x02` | `QUOTA_REACHED` | 配额已用尽；设备必须立即转 `IDLE` 状态，不再触发激活动作 |
| `0x03` | `SERVER_ERROR` | 上位机网络 / 服务端 5xx；**已加入上位机重试队列**；设备可继续工作（这台数据不丢） |
| `0x04` | `INVALID` | payload 字段非法（如 deviceId 为空）；设备应阻塞并提示运维 |

设备收到 `QUOTA_REACHED` 后应停止主循环的"触发激活动作"逻辑；之后是否继续发心跳由设备决定（建议发到收到 STOP / 重新 HELLO）。

### 4.10 `0x7F NACK`（双向）

| 偏移 | 字段 | 长度 | 说明 |
|-----|------|------|------|
| 0 | `ack_seq` | u8 | 被 NACK 的帧 SEQ（CRC 错则填 `0xFF`） |
| 1 | `reason` | u8 | 原因码 |

#### 原因码

| 值 | 名称 | 含义 |
|----|------|------|
| `0x01` | `BAD_CRC` | CRC 校验失败（通常不发 NACK，参见 §2.2） |
| `0x02` | `UNKNOWN_OP` | 不认识的 OPCODE |
| `0x03` | `BAD_PAYLOAD` | payload 字段非法 |
| `0x04` | `NOT_READY` | 设备未处于 READY 状态却收到了 ACTIVATION_ACK |
| `0x05` | `FRAME_TOO_LONG` | LEN 超过 1026 |

### 4.11 `0x11 ACTIVATION_SUCCESS`（D→H）

设备侧 slave（被激活的从设备）激活确认完成后，通过 ESP-NOW 通知 master，再由 master 通过 UART 通知上位机。
表示该台激活已从设备侧得到最终确认，数据已固化。

payload 同样是 UTF-8 JSON：

```json
{"deviceId":"F4-12-FA-44-7C-C8","firmwareVersion":"SERTRF","region":"SERTRF"}
```

| 字段 | 必填 | 说明 |
|------|------|------|
| `deviceId` | ✅ | 被激活设备的 MAC 地址十六进制字符串 |
| `firmwareVersion` | ❌ | 产品系列标识 |
| `region` | ❌ | 区域 / 工位号 |
| `sn` | ❌ | 产品 SN |
| `activatedAt` | ❌ | 激活时间 |
| `remark` | ❌ | 备注 |

> 上位机收到此帧视为激活流程完成闭环（区别于 ACTIVATION_ACK 的服务端落库成功）。

---

## 5. 状态机

### 5.1 设备侧

```
                +-----------+
                |           |
                |   IDLE    |<------+ STOP / quota reached
                |           |       |
                +-----------+       |
                  |     ^           |
              HELLO|     |HELLO_ACK |
                  |     |           |
                  v     |           |
            (just respond HELLO_ACK and stay IDLE)
                  |
                  | START(quota)
                  | + START_ACK
                  v
                +-----------+
                |   READY   |---+ ACTIVATION ───────────────────────────────────┐
                +-----------+   |                                             (via ESP-NOW)
                  |   |        |--- ACTIVATION_ACK(DUPLICATE/SERVER_ERROR)        |
                  |   |        |                                                  |
                  |   +--------+ ACTIVATION_ACK(QUOTA_REACHED) → IDLE              |
                  |                                                                |
                  +-- HEARTBEAT every 2s (only in READY)                           |
                  |                                                                |
                  +-- ACTIVATION_SUCCESS ──→ activated_count++ ◄── 设备侧 slave 确认完成
```

状态说明：
- **ACTIVATION**（D→H）：设备检测到 slave 触发激活动作，推送激活数据帧。
- **ACTIVATION_ACK**（H→D）：上位机判决。ACCEPTED 表示服务端已落库，设备此时通过 ESP-NOW 向 slave 发送激活许可。
- **ACTIVATION_SUCCESS**（D→H）：slave 激活确认完成后，设备通知上位机闭环。`activated_count++` 在此帧发出时才算真正成功。
- **ACTIVATION_ACK(DUPLICATE/SERVER_ERROR)**：不入计数，设备继续等待下一台。
- **ACTIVATION_ACK(QUOTA_REACHED)**：设备立即转入 IDLE，不再触发新激活动作。

### 5.2 上位机侧（仅参考）

```
choose-port --pick port--> idle --[enter quota]+[click start]--> listening
listening --[stop button | leave page | quota reached]--> stopped
stopped   --[click start again]--> listening
```

---

## 6. 时序示例

### 6.1 正常一台激活

```
T0  H -> D : HELLO (seq=0)
T0  D -> H : HELLO_ACK
T1  H -> D : START (quota=100, seq=1)
T1  D -> H : START_ACK (ack_seq=1, status=0)
T2  D -> H : HEARTBEAT (count=0, remaining=100)        # 每 2s
T3  D -> H : ACTIVATION (seq=0, payload={"deviceId":"F4-12-FA-44-7C-C8",...})
T3  H -> D : ACTIVATION_ACK (mac=F4-12-FA-44-7C-C8, status=0=ACCEPTED)
T4  D -> H : ACTIVATION_SUCCESS (payload={"deviceId":"F4-12-FA-44-7C-C8",...})  # slave 确认完成
T5  D -> H : HEARTBEAT (count=1, remaining=99)
...
```

### 6.2 配额打满

```
... 100 台累计成功 ...
H -> D : ACTIVATION_ACK (mac=..., status=0)   # 第 100 台 ACCEPTED
H 主动停监听 → 不再处理 ACTIVATION
设备侧收到 ACCEPTED 后看到 activated_count==quota → 自行转 IDLE
（上位机可在此时再 STOP 一次保底）
H -> D : STOP (seq=k)
D -> H : STOP_ACK (ack_seq=k, session_count=100)
```

### 6.3 重复激活

```
D -> H : ACTIVATION (seq=23, payload={"deviceId":"F4-12-FA-44-7C-C8",...})
（上位机调 POST /api/activations/upload → 服务端 50202）
H -> D : ACTIVATION_ACK (mac=F4-12-FA-44-7C-C8, status=1=DUPLICATE, reason="already activated")
设备播放"重复"提示音，不计数；继续工作。
```

### 6.4 网络异常

```
D -> H : ACTIVATION (seq=24, payload={"deviceId":"AA-BB-CC-DD-EE-FF",...})
（上位机网络超时）
H -> D : ACTIVATION_ACK (mac=AA-BB-CC-DD-EE-FF, status=3=SERVER_ERROR, reason="timeout")
设备继续工作；这台数据已经在上位机重试队列里，**不需要**设备重发。
```

---

## 7. 关键约束（务必满足）

1. **SEQ 单调递增 + ACK 必回**：每条 ACTIVATION 帧设备只发**一次**，等上位机的 ACK。ACTIVATION_ACK 通过 MAC 定位目标设备，SEQ 仅用于帧序号追踪。上位机保证 5 秒内必回 ACK；如果设备 5s 内没收到 → 可在日志记一条"无 ACK"并继续，**不要重发同一帧**（避免上位机重复入库）。
2. **ACTIVATION_SUCCESS 闭环**：设备收到 ACTIVATION_ACK(ACCEPTED) 后，slave 激活确认完成会发 ACTIVATION_SUCCESS；上位机收到此帧视为激活流程完成闭环。两帧配合实现"服务端落库 + 设备侧确认"的双重保障。
2. **payload 必须是合法 UTF-8 JSON**：用 cJSON / json-c / Jansson 之一序列化，不要手拼字符串以免转义出错。`deviceId` 是必填项，**绝不允许空字符串**。
3. **配额责任双方都要做**：上位机收到帧后会按 `accepted >= quota` 拒绝；设备侧也应该按 ACK 里看到的 `QUOTA_REACHED` 主动停。两边都做是为了应对断网 / 重启场景的边界。
4. **断电 / 复位**：设备复位后默认进入 `IDLE`，等待上位机重新 HELLO + START。**不要**靠 NVRAM 保留"上次会话还剩多少配额"——上位机是配额唯一权威。
5. **不要发空 ACTIVATION**：`deviceId` 为空就别推；自查为先。
6. **`activatedAt` 时间**：如果设备没有 RTC、时间不可信，**就不要传这个字段**（让上位机用收到时刻兜底），不要随便填 `1970-01-01`。

---

## 8. 帧示例（hex dump）

### 8.1 HELLO（H→D, seq=0）

```
AA 55 02 00 01 00 71 5C
└──┘ └────┘ └──┘ └────┘
 SOF  LEN=2  OP+SEQ  CRC16(LE)
```

CRC over `[02 00 01 00]` = `0x5C71` → LE = `71 5C`。

### 8.2 ACTIVATION（D→H, seq=7, deviceId="F4-12-FA-44-7C-C8"）

```
AA 55 2E 00 10 07 7B 22 64 65 76 69 63 65 49 64 22 3A 22 46 34 2D 31 32 2D 46 41 2D 34 34 2D 37 43 2D 43 38 22 2C 22 66 69 72 6D 77 61 72 65 56 65 72 73 69 6F 6E 22 3A 22 53 45 52 54 52 46 22 2C 22 72 65 67 69 6F 6E 22 3A 22 53 45 52 54 52 46 22 7D B2 84
└──┘ └────┘ └──┘ └────┘ └────────────────────────────────────────────────────┘ └────┘
 SOF  LEN=46 OP=10 SEQ  {"deviceId":"F4-12-FA-44-7C-C8","firmwareVersion":"SERTRF","region":"SERTRF"} CRC16(LE)
```

### 8.3 ACTIVATION_ACK（H→D, ACCEPTED for F4-12-FA-44-7C-C8）

```
AA 55 08 00 90 00 F4 12 FA 44 7C C8 00 00 B2 84
└──┘ └────┘ └──┘ └────┘ └───────────────────┘ └────┘
 SOF  LEN=8  OP=90 SEQ  MAC(F4-12-FA-44-7C-C8) + status=0 + reason="" CRC16(LE)
```

---

## 9. 上位机已经实现的命令

`src-tauri/src/commands/activator.rs`（Tauri 命令）+ `src/tauri/activator.ts`（前端封装）。

| Tauri 命令 | 前端方法 | 说明 |
|------------|----------|------|
| `activator_open` | `openActivator(port)` | 打开串口、起读线程，事件 `activator_*` 推流 |
| `activator_close` | `closeActivator()` | 关串口 |
| `activator_hello` | `helloActivator()` | 发 `0x01 HELLO` |
| `activator_start(quota)` | `startActivator(quota)` | 发 `0x02 START` |
| `activator_stop` | `stopActivator()` | 发 `0x03 STOP` |
| `activator_ack(mac, status, reason)` | `ackActivation(...)` | 发 `0x90 ACTIVATION_ACK`（MAC 替代旧版 SEQ） |

事件：
| Tauri 事件 | 载荷 |
|------------|------|
| `activator_info` | HELLO_ACK 解析后的 `{ protoVer, hwVersion, activatorUid }` |
| `activator_heartbeat` | `{ activatedCount, quotaRemaining }` |
| `activator_frame` | 已解码的 ACTIVATION 帧（与 §4.8 字段对齐 + `seq`, `ts`） |
| `activator_error` | 设备异常 / NACK / 不认识的 op |
| `activator_disconnected` | 串口断开 |

---

## 10. FAQ

**Q：为什么不用 MAVLink？**
A：MAVLink 是飞控用的；本协议只有 5 类业务帧、单方向数据流，没必要套那么重的依赖。

**Q：为什么 payload 用 JSON 而不是 TLV？**
A：上位机是 Rust + serde_json，零成本；嵌入侧 cJSON 已经是事实标准。字段稍后会变（加 region / remark），TLV 改 schema 比 JSON 麻烦。

**Q：ACTIVATION_ACK 为什么改用 MAC 而不是 SEQ？**
A：使用 MAC 定位设备比 SEQ 更精确可靠。SEQ 依赖帧序号对齐，设备重发时 SEQ 不变可能导致 ACK 误匹配；MAC 直接对应被激活设备的硬件地址，上位机可以精确告知设备"哪台激活成功了"。

**Q：能不能批量推？比如一次 ACTIVATION 帧带 10 台？**
A：不允许。一帧一台，简化 ACK 对齐和错误处理。115200 下 1KB 的 JSON 单帧 ~90ms，对每分钟几十台的工艺节拍绰绰有余。

**Q：上位机如果死了/退出了，设备怎么办？**
A：设备收不到 ACK，单台数据不会落库。**设备不要本地存激活记录**——以上位机的"已激活 deviceId 列表"为唯一权威。可以在 UI 上提示运维"上位机离线，请检查后重试"。

**Q：上位机要不要校验设备的固件版本？**
A：当前不强制。`HELLO_ACK` 里的 `proto_ver` 只是给上位机做不兼容判断的位置；后续协议升级时会用到。

---

## 11. 联调清单

- [ ] 串口 8N1 115200 打通，能收到 `0xAA 0x55 ...` 帧
- [ ] CRC-16/CCITT-FALSE 自测：`"123456789"` → `0x29B1`
- [ ] HELLO 100ms 内有 HELLO_ACK
- [ ] START 后 200ms 内有 START_ACK，且能开始 HEARTBEAT
- [ ] ACTIVATION 帧 payload 是合法 JSON，且含非空 `deviceId`
- [ ] 上位机回 ACCEPTED / DUPLICATE / SERVER_ERROR / QUOTA_REACHED 各种情况设备表现正确
- [ ] ACTIVATION_ACK 使用 MAC 定位，设备收到后 `activated_count++`
- [ ] 设备复位后能重新走 HELLO → START → 工作流
- [ ] 串口物理拔出时上位机能感知（`activator_disconnected`），设备重插后能恢复
