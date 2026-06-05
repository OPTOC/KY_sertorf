# 激活链路需求文档

> **⚠️ 重要：本文档已过时**
>
> 实际代码已从「UART 二进制帧（0xFA/0xFB）」迁移到 **cJSON + 0xAA55 帧头的 ACTIVATOR 协议**。
> 当前实现请参考：
> - 协议规范：[ACTIVATOR_PROTOCOL.md](./ACTIVATOR_PROTOCOL.md)
> - 实现代码：[activator_proto.c](./activator_proto.c) / [activator_proto.h](./activator_proto.h)
>
> 本文件仅保留**原始设计背景**与**加密/密钥流向图**（这些概念仍然有效），
> 不要再依据第 2 节的帧格式 / 第 4 节的 APP 命令字实现新功能。

## 1. 整体流程架构

```
Slave (ESP-NOW) --esp_now--> Master (ESP-NOW) --uart--> APP
Slave (ESP-NOW) <--esp_now-- Master (ESP-NOW) <--uart-- APP
Slave (ESP-NOW) --esp_now--> Master (ESP-NOW) --uart--> APP
```

**链路说明：**
- `Slave -> Master`：Slave通过ESP-NOW广播加密后的MAC地址（使用internal_key加密）
- `Master -> APP`：Master解密后通过UART转发真实MAC地址+状态给APP
- `APP -> Master`：APP通过UART发送激活命令（真实MAC地址+product_id）
- `Master -> Slave`：Master收到APP批准后，将MAC用internal_key再external_key双重加密后发给slave
- `Slave -> Master`：Slave激活成功后广播激活状态给Master

---

## 2. 消息帧格式

### 2.1 ESP-NOW广播帧（Slave -> Master）

| 字段       | 字节数 | 说明                          |
|-----------|--------|------------------------------|
| mac       | 6      | 使用internal_key加密后的本机MAC |
| product_id| 1      | 产品ID                       |
| state     | 1      | 激活状态：0=未激活, 1=已激活    |

### 2.2 UART上报帧（Master -> APP）

帧头：`0xFA`

| 字段       | 字节数 | 说明                          |
|-----------|--------|------------------------------|
| header    | 1      | 0xFA                         |
| mac       | 6      | 解密后的真实MAC               |
| product_id| 1      | 产品ID                       |
| state     | 1      | 激活状态：0=未激活, 1=已激活, 2=激活中 |
| crc       | 2      | CRC16（对mac+product_id+state）|

### 2.3 激活命令帧（APP -> Master）

帧头：`0xFB`

| 字段       | 字节数 | 说明                          |
|-----------|--------|------------------------------|
| header    | 1      | 0xFB                         |
| mac       | 6      | 要激活的slave真实MAC          |
| product_id| 1      | 产品ID                       |
| crc       | 2      | CRC16（对mac+product_id）    |

### 2.4 激活许可帧（Master -> Slave）

| 字段       | 字节数 | 说明                          |
|-----------|--------|------------------------------|
| mac       | 6      | 双重加密后的目标MAC（先internal_key再external_key）|
| product_id| 1      | 产品ID                       |
| state     | 1      | 0x00 作为激活许可标记         |

---

## 3. 加密与解密

使用AES-CTR加密，Slave广播和Master返回使用不同的密钥：

| 密钥类型      | 用途                        | 使用方向                |
|-------------|---------------------------|----------------------|
| internal_key| Slave加密本机MAC / Master解密 / Master发激活许可时第一层加密 | Slave -> Master / Master侧 |
| external_key| Master返回时第二层加密 / Slave收到后解密比对 | Master侧 / Slave侧   |

**加密流程：**
- `Slave广播`：efuse_mac → internal_key加密 → enc_int_mac → 广播出去
- `Master解密`：enc_int_mac → internal_key解密 → 真实MAC
- `Master返回激活许可`：真实MAC → internal_key加密 → enc_int_mac → external_key加密 → enc_ext_mac → 发给slave
- `Slave收到激活许可解密`：enc_ext_mac → external_key解密 → enc_int_mac → 与本机广播出去的那个enc_int_mac比对

每个产品有独立的一对密钥，详见 `activate.c` 中的 `g_product_key_dict` 映射表。

---

## 4. 完整流程详解

### 第一阶段：Slave广播未激活状态

```
1. Slave上电，读取efuse MAC
2. 用internal_key加密efuse_mac → enc_int_mac
3. Slave广播：{ enc_int_mac, product_id, state=NOT_ACTIVATED }
```

### 第二阶段：Master接收并上报APP

```
4. Master收到slave广播的enc_int_mac
5. Master用internal_key解密 → 真实MAC
6. Master将slave状态加入缓存队列（FIFO，最多5条）
7. Master通过UART发送：{ 真实MAC, product_id, state } 给APP（帧头0xFA）
   注意：Master不再主动发回数据给slave，让APP决定是否激活
```

### 第三阶段：APP判断并发送激活命令

```
8. APP收到slave的真实MAC+product_id+state，判断是否需要激活
9. 若需要激活，APP通过UART发送激活命令（帧头0xFB）：{ 真实MAC, product_id }
```

### 第四阶段：Master查找缓存并发送激活许可

```
10. Master从UART收到APP的激活命令（0xFB帧）
11. Master验证帧头和CRC，校验通过后在缓存中查找对应MAC+product_id
12. 若找到缓存条目：
    - 更新状态为ACTIVATING
    - 用internal_key加密真实MAC → enc_int_mac
    - 用external_key再加密enc_int_mac → enc_ext_mac
    - 构造激活许可帧：{ enc_ext_mac, product_id, state=NOT_ACTIVATED }
    - 通过ESP-NOW发送回slave
13. 若未找到缓存（slave不在范围内）：
    - Master发送错误码给APP：{ mac, product_id, state=0xFF }
```

### 第五阶段：Slave验证并激活

```
14. Slave收到Master发回的ESP-NOW数据（{ enc_ext_mac, product_id }）
15. Slave用external_key解密 → enc_int_mac
16. Slave比较：解密后的enc_int_mac == 本机广播出去的那个enc_int_mac？
17. 若MAC匹配：
    - 设置factory_activation标志位（存入flash的是enc_int_mac）
    - 更新广播状态为ACTIVATED，广播一次激活成功
    - 关闭ESP-NOW，激活流程结束
```

### 第六阶段：Slave已激活状态恢复

```
18. Slave启动时检查flash中的factory_activation标志
19. 若已激活，设置broadcast_data.state=ACTIVATED
20. 广播一次激活状态后退出激活流程
```

---

## 5. 缓存队列机制

- **容量**：5个条目（宏定义`ACTIVATE_CACHE_SIZE`，可调整）
- **存储内容**：解密后的真实MAC + product_id + 状态 + 时间戳
- **行为**：
  - 新slave到来时添加到队列尾部
  - 同一MAC+product_id已存在时更新状态
  - 队列满时覆盖最老的条目（FIFO）
  - 使用spinlock保护并发访问
- **查找**：根据真实MAC + product_id进行匹配

---

## 6. 状态定义

| 状态值 | 含义                    | 使用场景                      |
|-------|----------------------|-----------------------------|
| 0x00  | 未激活                 | Slave初始广播，Master发激活许可的标记 |
| 0x01  | 已激活                 | Slave激活成功后的广播，Master通知APP |
| 0x02  | 激活中（APP已允许）      | Master缓存中标记             |
| 0xFF  | 错误码                 | Master向APP报告找不到目标slave  |

---

## 7. 错误处理

| 场景                        | 处理方式                                          |
|---------------------------|-------------------------------------------------|
| APP发送激活命令但缓存中无该MAC | Master发送错误码帧给APP（state=0xFF）              |
| APP命令帧CRC校验失败         | 丢弃该帧，继续监听                                 |
| APP命令帧头不对              | 丢弃该帧，清空端口缓存，继续监听                     |
| 收到长度不足的ESP-NOW数据    | 丢弃，不处理                                      |
| slave收到激活许可但MAC不匹配  | 忽略，继续广播未激活状态                            |
| 缓存队列满                   | 覆盖最老的条目                                    |

---

## 8. 数据流总结

```
[Slave广播] efuse_mac → internal_key → enc_int_mac
    -> [Master用internal_key解密] enc_int_mac → 真实MAC
    -> [Master上报APP] 真实MAC + product_id + state
    -> 注意：Master不再主动发回数据给slave

[APP判断激活，发送0xFB命令] 真实MAC + product_id
    -> [Master用internal_key加密] 真实MAC → enc_int_mac
    -> [Master用external_key再加密] enc_int_mac → enc_ext_mac
    -> [广播激活许可] enc_ext_mac + product_id + state=0x00

[Slave收到激活许可]
    -> [Slave用external_key解密] enc_ext_mac → enc_int_mac
    -> [Slave比对] enc_int_mac == 本机广播的enc_int_mac？
    -> [匹配成功，激活，存入flash] enc_int_mac
    -> [Slave广播] enc_int_mac + state=ACTIVATED
    -> [Master收到，确认激活，更新缓存，通知APP]
```

---

## 9. 密钥流向图

```
Slave                          Master                        APP
  |                               |                           |
  |  efuse_mac                   |                           |
  |    |                          |                           |
  |    v                          |                           |
  | [internal_key加密]            |                           |
  |    |                          |                           |
  |    v                          |                           |
  | enc_int_mac -----------------> |                           |
  |    |                          |                           |
  |    |                    [internal_key解密]              |
  |    |                          |                           |
  |    |                          v                           |
  |    |                     真实MAC ---------------------> |
  |    |                          |                           |
  |    |                          |                     [判断激活]
  |    |                          |                           |
  |    |                          | <------------------ 真实MAC
  |    |                          |                           |
  |    |                    [internal_key加密]              |
  |    |                          |                           |
  |    |                          v                           |
  |    |                     enc_int_mac                    |
  |    |                          |                           |
  |    |                    [external_key加密]             |
  |    |                          |                           |
  |    |                          v                           |
  |    | <-------------------- enc_ext_mac                   |
  |    |                          |                           |
  |    |                    [external_key解密]             |
  |    |                          |                           |
  |    v                          |                           |
  | enc_int_mac                   |                           |
  |    |                          |                           |
  | [比对本机广播]                 |                           |
  |    |                          |                           |
  |    v                          |                           |
  | 匹配则激活，存入flash          |                           |
```

---

## 10. 代码结构

```
activate.c
├── 全局变量
│   ├── activate_slave_t activate_slave
│   ├── activate_master_t activate_master
│   ├── g_product_key_dict[]       // 产品密钥映射表
│   ├── g_product_id_dict[]        // 产品ID字典表
│   └── s_cache_spinlock           // 缓存队列锁
├── Slave相关
│   ├── activate_slave_init()
│   ├── activate_slave_start()
│   ├── factory_slave_thread()     // 接收master激活许可并激活
│   └── Verify_mac_data()          // 验证本机是否已激活
├── Master相关
│   ├── activate_master_init()
│   ├── activate_master_start()
│   ├── activate_master_sotp()
│   ├── activate_master_deinit()
│   ├── factory_master_thread()     // 接收APP命令并发送激活许可
│   └── espnow_slave_data_cb()     // 接收slave广播并上报APP
└── 缓存管理
    ├── activate_cache_init()
    ├── activate_cache_find()
    ├── activate_cache_add()
    ├── activate_cache_remove()
    └── activate_cache_dump()
```