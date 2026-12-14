# ERTCS V3（ERTCS-V3-MQTT）

V3 在 V2 的基础上把「ESP8266 + TCP 4999 + Flask HTTP 轮询」改成「ESP8266 + MQTT Broker + SSE 推送」，
并新增 LM393 模块的双引脚电阻式土壤湿度传感器。V3 固件目录自包含（Libraries / USER / Project），
可与 V1、V2 并存，互不引用。

## 1. 系统架构

```text
STM32F103C6 (ERTCS V3)
 ├─ USART1 PA9/PA10  19200 本地 JSON 控制/上报（串口助手、web_control）
 ├─ USART2 PA2/PA3  115200 ESP8266 AT 指令（TCP 透传到 MQTT Broker）
 │      └─ ESP8266 ── TCP :1883 ──▶ Mosquitto（云服务器）
 │                                         │
 │                                   linux_MQTT（Python）
 │                                    ├─ 订阅 telemetry / link
 │                                    ├─ 发布 cmd
 │                                    └─ SSE 推送浏览器
 ├─ PB0 电压 / PB3 DHT11 / PB6-PB7 GY-30 / PA4-PA5 IMU
 ├─ PA6 / PB1 LM393 土壤湿度（AO / DO）
 ├─ PB12-PB15 蜂鸣器 / 风扇 / LED
 └─ PB5/PB8/PB9/PB10/PB11 ST7735 TFT
```

**设备仍是 Client，主动连接公网 Broker，不需要端口映射。**
MQTT 采用 3.1.1，QoS 0 遥测、QoS 1 命令订阅；设备在 `CONNECT` 中设置遗嘱消息
`ertcs/v3/link = "offline"`（retained），收到 `SUBACK` 后发布 `ertcs/v3/link = "online"`（retained），
Broker 由此维护设备在线状态。

## 2. 相对 V2 的改动

| 模块 | 文件 | 改动 |
|---|---|---|
| MQTT 客户端 | `USER/SRC/user_mqtt.c`、`USER/INC/user_mqtt.h`（新增） | 手写最小 MQTT 3.1.1：CONNECT/CONNACK、SUBSCRIBE/SUBACK、PUBLISH(含解析)、PINGREQ/PINGRESP、LWT；20 s 心跳，超时断开重连 |
| ESP8266 传输 | `USER/SRC/user_esp8266.c`、`USER/INC/user_esp8266.h` | 目标从 `YOUR_SERVER_IP:4999` 改为 `MQTT_BROKER_HOST:1883`；`+IPD` 改为 1024 字节环形缓冲供 MQTT 解析；AT 日志默认关闭（二进制流量）；增加 `ESP8266_SendRaw/GetNetBytes/CloseLink` |
| 本地串口 | `USER/SRC/user_usart.c` | `USART1_SendByte` 不再直接镜像到 TCP；改为捕获以 `{` 开头的完整 JSON 行进入 MQTT 遥测队列（`MQTT_TelemetryByte`），`JS0/JS1` 仍只影响本地打印 |
| 土壤湿度 | `USER/SRC/user_soil.c`、`USER/INC/user_soil.h`（新增） | LM393 AO 接 PA6（ADC1_IN6），DO 接 PB1（上拉输入）；每秒采样并上报 `soil` JSON |
| ADC | `USER/SRC/user_adc.c`、`USER/INC/user_adc.h` | 新增 `ADC_ReadChannel()`：按需临时切换通道采样（8 点平均），期间暂停 EOC 中断，采样后恢复 PB0 连续采样 |
| 主循环 | `USER/SRC/main.c` | MQTT 初始化/轮询/1 s tick；保留 ESP 断线 5 s 重连、PA1 STOP 睡眠、DHT11/GY-30/IMU；每秒增加土壤采样与上报 |
| 显示 | `USER/SRC/user_display.c`、`USER/INC/user_display.h` | 标题改 `ERTCS V3`；日期+时间合并为一行，腾出一行显示土壤 `S:56% D:0` |
| RTC 启动信息 | `USER/SRC/user_rtc.c` | 版本号 `ERTCS-V2-ESP` → `ERTCS-V3-MQTT` |
| Keil 工程 | `Project/Pro/ERTCS.uvprojx` | USER 组加入 `user_mqtt.c`、`user_soil.c` |

其余模块（LCD/字库、IMU、DHT11、GY-30、板载输出、PWR、IWDG、JSON 控制解析）沿用 V2 行为：
`Json_CommandProcess()` 仍是本地与远程共用的唯一控制入口，收到命令后回显完整 `led/fan/buz`。

## 3. 串口与引脚规划

### 3.1 串口

| 串口 | 引脚 | 参数 | V3 用途 | 说明 |
|---|---|---|---|---|
| USART1 | PA9 TX / PA10 RX | 19200 8N1 | 本地 JSON 上报/控制、`JS0/JS1`、`AT0/AT1` | 与 V2 相同，`web_control` 仍可直接用 |
| USART2 | PA2 TX / PA3 RX | 115200 8N1 | ESP8266 AT 指令（`CIPSEND`/`+IPD`） | V3 只连 MQTT Broker 的 1883 |
| USART3 | PB10 TX / PB11 RX（默认引脚） | —— | **预留，未启用** | PB10/PB11 已被 TFT 的 RST/RS 占用；STM32F103C6（LQFP48）没有 PC10/PC11，无法重映射。若以后要用 USART3，必须先把 TFT 的 RST/RS 改到其它空闲脚（PA0/PA8/PB4 等） |

> 结论：V3 不新增第三路串口；LM393 是模拟量 + 数字量传感器，不走串口。
> 「规划串口」按上表固化：本地调试 1 路、无线链路 1 路、第 3 路预留并标注冲突原因。

### 3.2 新增 LM393 土壤湿度模块

| LM393 模块 | STM32 | 说明 |
|---|---|---|
| `VCC` | 3.3V | **建议用 3.3V 供电**，保证 AO 不超过 3.3V |
| `GND` | GND | 与 STM32 共地 |
| `AO`（模拟输出） | `PA6`（ADC1_IN6） | 12 位 ADC，8 次采样平均 |
| `DO`（数字输出） | `PB1`（上拉输入） | LM393 比较器输出，模块电位器调阈值 |
| 探针两脚 | LM393 模块的探针接口 | 双引脚电阻式土壤湿度探针 |

- **双引脚电阻式探针**：两根探针之间电阻随含水率升高而下降，LM393 模块把它转成 AO/DO。
- **AO 量程**：PA6 只能输入 0~3.3V；若模块用 5V 供电导致 AO 超过 3.3V，必须改为 3.3V 供电或加分压，禁止直接接入。
- **DO 极性**：`do` 上报的是 PB1 的实际电平（1 高 / 0 低）。常见模块湿度超过阈值时 DO 拉低（0），以你的模块 LED/说明书为准。
- **标定**（`user_soil.c` 顶部宏）：
  - `SOIL_RAW_DRY = 2800`：空气中（干燥）AO 的 12 位 ADC 读数；
  - `SOIL_RAW_WET = 1200`：插入水中（湿润）时的 ADC 读数；
  - `pct = (DRY - raw) * 100 / (DRY - WET)`，钳位 0~100；现场实测后改这两个宏重新编译即可。
  - 若模块 AO 极性相反（越湿电压越高），交换两个宏的数值即可。

### 3.3 其他新增/保留引脚

| 功能 | 引脚 | 备注 |
|---|---|---|
| 土壤 AO / DO | PA6 / PB1 | V3 新增，均未被 V2 占用 |
| 电压 / DHT11 / GY-30 / IMU | PB0 / PB3 / PB6-PB7 / PA4-PA5 | 沿用 V2 |
| TFT | PB5/PB8/PB9/PB10/PB11 | 沿用 V2 |
| 输出 | PB15 LED / PB14-PB13 风扇 / PB12 蜂鸣器 | 沿用 V2 |

## 4. 报文协议

V3 与 linux_MQTT 的线上报文保持一行 JSON 的语义，只是把「一行」变成一条 MQTT PUBLISH 载荷：

```json
{"boot":{"version":"ERTCS-V3-MQTT","rtc_ok":1,"lse":1,"secie":1,"nvic":1,"stage":"08"}}
{"rtc":{"yea":2026,"mon":12,"day":14,"hou":20,"min":40,"sec":12}}
{"adc":{"mv":3291,"temp":26,"humi":20,"dht":1,"lux":249,"gy30":1}}
{"soil":{"raw":1650,"pct":62,"do":1,"ok":1}}
{"imu":{"ok":1,"roll":1.25,"pitch":-3.40,"yaw":128.6,"qw":0.98,"qx":0.01,"qy":-0.03,"qz":0.19}}
{"led":"1","fan":"2","buz":"0"}
```

- **1 Hz**：`rtc`、`adc`、`soil`；**5 Hz**：`imu`；控制回显 `led/fan/buz` 由命令触发。
- 本地 USART1 仍打印同样的 JSON（每秒/每 200 ms），`JS0` 只关闭本地显示，不影响 MQTT 上报。
- MQTT 主题（`user_mqtt.h`，与 `linux_MQTT` 默认一致）：

| 宏 | 主题 | 方向 |
|---|---|---|
| `MQTT_TOPIC_TELEMETRY` | `ertcs/v3/telemetry` | 设备 → 云 |
| `MQTT_TOPIC_CMD` | `ertcs/v3/cmd` | 云 → 设备 |
| `MQTT_TOPIC_LINK` | `ertcs/v3/link` | 遗嘱/在线状态（retained） |

命令示例：`{"led":"1"}` / `{"fan":"2"}` / `{"buz":"0"}`；`fan` 0 停 / 1 正转 / 2 反转。

## 5. MQTT 实现要点（user_mqtt.c）

1. `MQTT_SendConnect()`：Clean Session + Will Flag + Will Retain（0x26），Client ID `ertcs-v3-01`，Keepalive 60 s；遗嘱主题 `ertcs/v3/link`、内容 `offline`。
2. `MQTT_Poll()`：读取 ESP8266 `+IPD` 原始字节 → 解 MQTT 剩余长度（变长编码）→ 按包类型处理：
   - CONNACK（成功）→ 发 SUBSCRIBE `ertcs/v3/cmd`；
   - SUBACK → 进入 READY，发布 retained `online`，开始发布遥测队列；
   - PUBLISH（cmd）→ 取载荷 JSON 交给 `Json_CommandProcess()`，回显行进入遥测队列；
   - PINGRESP → 清除心跳等待。
3. 遥测队列最多 6 帧 × 256 字节；`USART1_SendByte` 捕获以 `{` 开头的完整行，超过缓冲或非 JSON 行丢弃。
4. `MQTT_Tick1s()` 在主循环的 RTC 秒事件中调用：
   - 20 s 发 PINGREQ，10 s 未收到 PINGRESP 则 `ESP8266_CloseLink()` 并回到 IDLE 重连；
   - CONNECT/SUBSCRIBE 阶段 10 s 超时后重试（3 s 退避）。
5. ESP8266 断线由主循环每 5 s 调 `ESP8266_EnsureConnected()`，重连后 MQTT 从 IDLE 重新走 CONNECT。
6. 分配的缓冲区均静态：`s_rx[640]`、`s_tx[420]`、ESP 网络环形缓冲 1024 字节；V3 编译后 RAM 占用约 7.6 KB（STM32F103C6 为 10 KB）。

## 6. 构建

使用 Keil MDK 打开：

```text
RVMDK/V3/Project/Pro/ERTCS.uvprojx
```

命令行构建（本机已验证）：

```powershell
& '<Keil安装目录>\UV4\UV4.exe' -b 'RVMDK\V3\Project\Pro\ERTCS.uvprojx' -o 'RVMDK\V3\Project\Pro\build_v3.log' -j0
```

实测结果（ARMCC V5.06 update 6）：

```text
Program Size: Code=25614 RO-data=2994 RW-data=120 ZI-data=7640
".\Objects\ERTCS.axf" - 0 Error(s), 0 Warning(s).
```

> 本次仅进行编译验证与逻辑走查，**不烧录**到单片机。V2 基线同样编译通过
> （Code=22438 RO-data=2994 RW-data=104 ZI-data=4264，0 Error / 0 Warning）。

## 7. WiFi / 服务器配置

`user_esp8266.c`：

```c
#define ESP_WIFI_SSID "YOUR_WIFI_SSID"          /* 改成你的 WiFi */
#define ESP_WIFI_PASS "YOUR_WIFI_PASSWORD"
```

`user_mqtt.h`：

```c
#define MQTT_BROKER_HOST     "YOUR_SERVER_IP"  /* 改成云服务器公网 IP */
#define MQTT_BROKER_PORT_STR "1883"
```

ESP8266 的 `EN/RST` 仍接高电平（PB6/PB7 留给 GY-30），USART2 交叉接线：ESP TX→PA3，ESP RX→PA2。

## 8. 注意与限制

- 固件当前 **未带 MQTT 用户名/密码**（匿名连接，与 V2 无鉴权水平一致）；如 Broker 开启认证，需要在 `MQTT_SendConnect()` 中扩展 flags 与用户名/密码字段。
- 命令载荷缓冲 192 字节、单帧遥测行 256 字节；正常控制/遥测帧约 40~200 字节。
- `APP_ENABLE_IWDG` 仍为 0（保留 V2 的 PA1 STOP 睡眠能力，STOP 下 IWDG 会复位）；需要看门狗时改为 1 并停用 STOP 睡眠。
- 土壤传感器标定值 2800/1200 是经验值，实际使用前必须按现场干燥/湿润读数重新标定。
- 显示仍为 128×160 ST7735（软件 SPI），只使用顶部 0~103 行，日期+时间合并后 8 行布局不变。
