# ERTCS — 环境监测与远程控制系统

ERTCS 是一个基于 **STM32F103 + ESP8266** 的环境监测与远程控制系统。设备端采集电源电压、温湿度、光照、IMU 姿态与土壤湿度，控制 LED、风扇和蜂鸣器；服务端支持本地串口、TCP/HTTP 与 MQTT/SSE 三种接入方式。

当前主线为 **V3（MQTT）**。仓库同时保留 V1 本地串口版和 V2 TCP/HTTP 版，用于对照系统演进。

## 功能概览

- **环境采集**：PB0 电压（ADC）、DHT11 温湿度、GY-30 光照（I2C）、六轴 IMU 姿态（软件 I2C）；V3 新增 LM393 土壤湿度（AO 模拟量 + DO 数字量）。
- **输出控制**：LED、风扇正反转、蜂鸣器；控制命令执行后返回完整状态，服务端通过回显确认结果。
- **本地交互**：USART1 JSON 控制与上报，ST7735 状态屏显示时间、环境数据、输出状态和链路状态。
- **远程接入**：
  - V1：USB 串口 Web 控制台（Flask + pyserial）；
  - V2：ESP8266 TCP 4999 + Flask HTTP 5050，网页轮询；
  - V3：ESP8266 + MQTT 3.1.1（Mosquitto）+ Flask HTTP/SSE 5051，网页实时推送。
- **离线联调**：V2/V3 均提供设备模拟器；V3 提供端到端测试脚本 `linux_MQTT/test_e2e.py` 与本地测试脚本 `run_test.sh`。

## 系统架构

V3 数据流：

```mermaid
flowchart LR
    subgraph DEV["设备端"]
        MCU["STM32F103<br/>采集 / 控制 / JSON"]
        ESP["ESP8266<br/>AT 透传"]
        SEN["电压 / DHT11 / GY-30<br/>IMU / LM393"] --> MCU
        MCU --> OUT["LED / 风扇 / 蜂鸣器"]
        MCU --> TFT["ST7735 状态屏"]
        MCU <-->|"USART2 · 115200"| ESP
    end
    subgraph SRV["云端"]
        MQ["Mosquitto MQTT Broker<br/>TCP 1883"] <-->|"ertcs/v3/*"| LS["linux_MQTT<br/>Flask + SSE"]
        LS <-->|"HTTP / SSE"| WEB["浏览器"]
    end
    ESP <-->|"TCP 1883"| MQ
    MCU <-->|"USART1 · 19200 · JSON"| LOCAL["串口工具 / web_control"]
```

- 设备作为 MQTT 客户端主动连接 Broker，不需要公网端口映射。
- 设备以 1 Hz 上报 `rtc / adc / soil`，以 5 Hz 上报 `imu`；控制命令后回显完整 `led / fan / buz`。
- 设备在 MQTT CONNECT 中设置遗嘱（LWT）：主题 `ertcs/v3/link`，内容 `offline`（retained）；连接成功后发布 `online`（retained），由 Broker 维护设备在线状态。
- `linux_MQTT` 订阅遥测、缓存最新状态，并通过 SSE 推送给浏览器；命令通过 `ertcs/v3/cmd` 下发，服务端等待回显并比对状态。

## 版本与接入方式

| 版本 | 固件目录 | 服务端 / 工具 | 链路 | 主要特点 |
| --- | --- | --- | --- | --- |
| V1 | `RVMDK/V1` | `web_control` | USB 串口（19200） | 本地 JSON 控制/上报、Web 控制台 |
| V2 | `RVMDK/V2` | `linux_http` | ESP8266 TCP 4999 + HTTP 5050 | TFT 状态屏、IMU、网页轮询 |
| **V3** | `RVMDK/V3` | `linux_MQTT` | ESP8266 + MQTT 1883 + HTTP/SSE 5051 | MQTT 3.1.1、LM393 土壤湿度、SSE 推送 |

## 仓库结构

```text
ERTCS/
├─ RVMDK/
│  ├─ V1/                    V1 固件（Keil 工程 + 标准外设库）
│  ├─ V2/                    V2 固件与说明
│  └─ V3/                    V3 固件与说明
├─ linux_http/               V2 服务端（TCP 4999 + Flask 5050）
├─ linux_MQTT/               V3 服务端（MQTT 1883 + Flask/SSE 5051）
├─ web_control/              USB 串口 Web 控制台
├─ _imu_docs/                IMU 模块资料
├─ ERTCS-V2+linux_http-架构梳理.md
├─ 接口汇总.md               协议与接口说明
├─ 通信协议.xlsx             IMU 串口协议表
├─ STM32_IMU_I2C_经验分享.md
├─ imu模块I2C例程.txt
└─ README.md
```

## 硬件资源（V3）

| 功能 | 引脚 / 接口 |
| --- | --- |
| 电源电压 | PB0（ADC1_IN8） |
| 温湿度 | PB3（DHT11 单总线） |
| 光照 | PB6 / PB7（I2C1，GY-30 / BH1750） |
| IMU | PA4 / PA5（软件 I2C，7 位地址 `0x23`） |
| 土壤湿度 | PA6（ADC1_IN6，AO）、PB1（DO） |
| 输出 | PB15 LED、PB14/PB13 风扇、PB12 蜂鸣器 |
| 状态屏 | PB5 / PB8 / PB9 / PB10 / PB11（ST7735，软件 SPI） |
| 本地串口 | USART1 PA9 / PA10，19200 8N1 |
| WiFi 模块 | USART2 PA2 / PA3，115200 8N1 |

> 土壤湿度模块请使用 3.3V 供电（AO 不得超过 3.3V）；ESP8266 建议独立 3.3V 供电并共地；USART2 交叉接线：ESP TX → PA3，ESP RX → PA2。

## 快速开始

### 1. 环境

- **固件**：Keil MDK 5（ARMCC V5.06）、STM32F10x 标准外设库（已随 `RVMDK/*/Libraries` 提供）。
- **服务端**：Linux / WSL Ubuntu 22.04，Python 3，Mosquitto 2.x；Python 依赖见各目录的 `requirements.txt`。
- **本地控制台**：Windows，Python 3，`pyserial`、Flask。

### 2. 配置网络参数

仓库中的网络参数均为占位符，烧录前需按实际环境修改：

```c
/* RVMDK/V3/USER/SRC/user_esp8266.c */
#define ESP_WIFI_SSID       "YOUR_WIFI_SSID"
#define ESP_WIFI_PASS       "YOUR_WIFI_PASSWORD"

/* RVMDK/V3/USER/INC/user_mqtt.h */
#define MQTT_BROKER_HOST    "YOUR_SERVER_IP"
#define MQTT_BROKER_PORT_STR "1883"
```

V2 需在 `RVMDK/V2/USER/SRC/user_esp8266.c` 中设置 `ESP_WIFI_SSID`、`ESP_WIFI_PASS` 与 `ESP_TCP_HOST`（端口 `4999`）。

### 3. 构建固件

用 Keil MDK 打开对应工程：

```text
RVMDK/V3/Project/Pro/ERTCS.uvprojx
RVMDK/V2/Project/Pro/ERTCS.uvprojx
RVMDK/V1/Project/Pro/ERTCS.uvprojx
```

V3 参考构建结果：`0 Error(s), 0 Warning(s)`。详细引脚、协议与构建说明见 [RVMDK/V3/README.md](RVMDK/V3/README.md) 与 [RVMDK/V2/README.md](RVMDK/V2/README.md)。

### 4. 启动 V3 服务端

```bash
cd linux_MQTT
python3 -m venv .venv
source .venv/bin/activate
pip install -r requirements.txt

# 先启动 Mosquitto（可使用 linux_MQTT/mosquitto.conf 作为部署配置）
mosquitto -c mosquitto.conf

# 启动 Flask + MQTT 服务
python3 run.py

# 可选：启动设备模拟器，无需真实硬件
python3 sim_device.py --host 127.0.0.1 --port 1883 --prefix ertcs/v3
```

浏览器打开 `http://127.0.0.1:5051`。服务端通过以下环境变量配置：

| 变量 | 默认值 | 说明 |
| --- | --- | --- |
| `ERTCS_MQTT_HOST` | `127.0.0.1` | MQTT Broker 地址 |
| `ERTCS_MQTT_PORT` | `1883` | MQTT Broker 端口 |
| `ERTCS_TOPIC_PREFIX` | `ertcs/v3` | 主题前缀（需与固件一致） |
| `ERTCS_MQTT_USER` / `ERTCS_MQTT_PASS` | 空 | Broker 启用认证时使用 |
| `ERTCS_HTTP_HOST` | `0.0.0.0` | Web 监听地址 |
| `ERTCS_HTTP_PORT` | `5051` | Web 端口 |

本地测试：

```bash
cd linux_MQTT
bash run_test.sh
```

### 5. V2 服务端与本地控制台

```bash
# V2：TCP 4999 + Flask 5050
cd linux_http
python3 -m venv .venv
source .venv/bin/activate
pip install -r requirements.txt
python3 run.py
```

V1 / 本地串口控制台（Windows）：

```powershell
cd web_control
python -m venv .venv
.venv\Scripts\pip install -r requirements.txt
.\run.bat
```

浏览器打开 `http://127.0.0.1:5050`。V1/V2 的详细 API 与协议见 [linux_http/README.md](linux_http/README.md)、[web_control/README.md](web_control/README.md) 与 [接口汇总.md](接口汇总.md)。

## 协议概览

### MQTT（V3）

| 主题 | 方向 | QoS / 保留 | 说明 |
| --- | --- | --- | --- |
| `ertcs/v3/telemetry` | 设备 → 云端 | QoS 0 | 遥测 JSON（逐行） |
| `ertcs/v3/cmd` | 云端 → 设备 | QoS 1 | 控制命令 JSON |
| `ertcs/v3/link` | 设备 → 云端 | QoS 0 / retained | `online` / `offline`（LWT） |

遥测帧示例：

```json
{"rtc":{"yea":2026,"mon":12,"day":14,"hou":20,"min":40,"sec":12}}
{"adc":{"mv":3291,"temp":26,"humi":20,"dht":1,"lux":249,"gy30":1}}
{"soil":{"raw":1650,"pct":62,"do":1,"ok":1}}
{"imu":{"ok":1,"roll":1.25,"pitch":-3.40,"yaw":128.6,"qw":0.98,"qx":0.01,"qy":-0.03,"qz":0.19}}
{"led":"1","fan":"2","buz":"0"}
```

控制命令支持 `led`（0/1）、`fan`（0 停 / 1 正转 / 2 反转）、`buz`（0/1），可只发送部分字段。

### HTTP / SSE（V3）

| 方法 | 路径 | 说明 |
| --- | --- | --- |
| `GET` | `/` | Web 前端 |
| `GET` | `/api/state` | 获取完整状态快照 |
| `GET` | `/api/link` | MQTT 与设备链路状态 |
| `GET` | `/api/stream` | SSE 实时推送（事件 `state`） |
| `POST` | `/api/command` | 下发控制命令，等待设备回显并返回 `mismatch` |

### 串口 JSON

本地 USART1 与远程链路共用同一套 JSON 字段；完整字段、AT 流程、HTTP 接口和 V2 协议见 [接口汇总.md](接口汇总.md)。IMU 模块的二进制串口协议见 [通信协议.xlsx](通信协议.xlsx)。

## 分支与标签

| 分支 / 标签 | 内容 |
| --- | --- |
| `main` | 全量集成：V1 + V2 + V3 + 文档 |
| `arch/v1-local`（`v1.0.0`） | V1 本地串口版本 |
| `arch/v2-http`（`v2.0.0`） | V2 固件 + `linux_http` + `web_control` |
| `arch/v3-mqtt`（`v3.0.0`） | V3 固件 + `linux_MQTT` |
| 标签 `baseline-import` | 初始导入基线 |

```bash
git switch arch/v3-mqtt    # 仅查看 V3 相关代码
git tag -n                 # 查看标签说明
```

## 文档

| 文档 | 内容 |
| --- | --- |
| [V3 固件说明](RVMDK/V3/README.md) | V3 架构、引脚、MQTT 实现与构建 |
| [V2 固件说明](RVMDK/V2/README.md) | V2 串口、TFT、IMU 与 AT 日志 |
| [linux_MQTT 说明](linux_MQTT/README.md) | MQTT 主题、SSE、环境变量与部署 |
| [linux_http 说明](linux_http/README.md) | V2 TCP/HTTP 服务 |
| [web_control 说明](web_control/README.md) | USB 串口 Web 控制台 |
| [V2 架构梳理](ERTCS-V2+linux_http-架构梳理.md) | V2 分层、链路与设计取舍 |
| [接口汇总](接口汇总.md) | 串口、ESP8266、HTTP 接口与协议 |
| [IMU 资料](STM32_IMU_I2C_经验分享.md) | IMU I2C 接线与调试经验 |

## 安全与限制

- V3 示例配置默认匿名 MQTT（`allow_anonymous true`），V2 的 TCP/HTTP 接口无鉴权；对外部署前应启用 MQTT 用户名/密码、TLS、访问白名单或反向代理，并限制安全组端口。
- V2 TCP 服务为单客户端设计；V3 基于主题前缀，可按前缀扩展多设备。
- 服务端只保留最新遥测缓存，不保存历史数据。
- LM393 土壤湿度阈值与干湿标定需按现场传感器实际读数调整（`SOIL_RAW_DRY`、`SOIL_RAW_WET`）。
- V3 固件默认关闭独立看门狗以保留 STOP 睡眠能力；启用看门狗前需评估功耗方案。

## 许可证

本项目采用 [MIT License](LICENSE)。
