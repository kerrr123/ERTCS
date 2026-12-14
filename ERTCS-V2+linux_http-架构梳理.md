# ERTCS V2 + linux_http 架构梳理

> 适用工程：`ERTCS/RVMDK/V2`（固件）+ `ERTCS/linux_http`（云端服务）
> 适用硬件：STM32F103 + 标准外设库 3.5.0 + ESP-01（ESP8266）
> 关联文档：`ERTCS/接口汇总.md`、`ERTCS/RVMDK/V2/README.md`、`ERTCS/linux_http/README.md`
> 当前部署：`YOUR_SERVER_IP`，TCP `4999` / HTTP `5050`

---

## 1. 一句话定位

**ERTCS 是一个「STM32 环境监测 + 远程控制」的物联网小系统：**

- STM32 采集电压 / 温湿度 / 光照，控制 LED、风扇（正反转）、蜂鸣器；
- 数据与命令统一用 JSON，本地串口和远程网络**共用同一套协议**；
- ESP8266 通过 WiFi 把 JSON 送到云服务器的 TCP 服务；
- 云端 Flask 提供网页和 HTTP API，任何地方打开浏览器就能看数据、下命令；
- 每次控制都要等设备**回显真实状态**才算成功（闭环确认）。

---

## 2. 为什么做（V1 → V2）

| 能力 | V1 | V2 |
|---|---|---|
| USART1 本地 JSON 控制 / 上报 | ✅ | ✅ |
| ESP8266 + TCP 远程链路 | ❌ | ✅ |
| TFT 状态屏 | ❌ | ✅ |
| `JS0/JS1`、`AT0/AT1` 本地调试命令 | ❌ | ✅ |
| 启动版本号 | `ERTCS-RTC-2` | `ERTCS-V2-ESP` |

**V1 的痛点**：必须抱着电脑、插着 USB-TTL 才能控制，人不能离开设备。
**V2 的目标**：让板子放到任何能上网的地方（任意联网环境），人在任何地方通过网页控制。

---

## 3. 总体架构

```mermaid
flowchart TB
    subgraph DEV["设备层（现场）"]
        S["STM32F103<br/>ERTCS V2 固件"]
        SEN["传感器<br/>PB0 电压 / DHT11 / GY-30"]
        OUT["执行器<br/>LED / 风扇正反转 / 蜂鸣器"]
        TFT["ST7735 TFT<br/>状态屏（软件 SPI）"]
        SEN --> S
        S --> OUT
        S --> TFT
    end

    subgraph LINK["链路层"]
        E["ESP-01（ESP8266）<br/>Station 模式，WiFi: YOUR_WIFI_SSID"]
    end

    subgraph SRV["服务层（云服务器）"]
        T["TcpBridge<br/>TCP :4999"]
        F["Flask HTTP<br/>:5050"]
    end

    subgraph UI["展示层"]
        W["浏览器网页 / HTTP API / curl"]
    end

    S <-->|"USART1 · 19200 · JSON"| PC["USB-TTL / 串口助手 / web_control"]
    S <-->|"USART2 · 115200 · AT + JSON"| E
    E <-->|"TCP · JSON 行"| T
    T <--> F
    F <--> W
```

**关键特征：设备是 Client，服务器是 Server。**
设备主动往外连，所以板子在 NAT / 局域网后面、没有公网 IP 也能被远程控制，不需要端口映射。

---

## 4. 四层职责

| 层 | 组件 | 主要职责 | 关键文件 |
|---|---|---|---|
| 设备层 | STM32 固件 | 采集、执行、组 JSON、维护链路、看门狗、驱动屏幕 | `RVMDK/V2/USER/SRC/*` |
| 链路层 | ESP8266 | 纯"透明管道"：AT 指令驱动，`+IPD` 收、`CIPSEND` 发 | `user_esp8266.c` |
| 服务层 | TcpBridge + Flask | 接入设备、缓存最新数据、转发命令、等待回显 | `linux_http/tcp_bridge.py`、`app.py` |
| 展示层 | 网页 / HTTP API | 展示数据、下发命令、显示链路状态 | `linux_http/templates/index.html` |

### 4.1 固件模块分工

| 模块 | 作用 |
|---|---|
| `user_usart.c` | USART1 本地协议、`JS0/JS1`/`AT0/AT1` 命令、**向 ESP 镜像数据** |
| `user_json.c` | 控制字段解析、状态回显（本地与远程共用） |
| `user_esp8266.c` | USART2 AT 驱动、`+IPD` 解析、`CIPSEND` 发送、5 秒重连 |
| `user_rtc.c` | RTC（LSE，失败回退 LSI）、秒中断、时间 JSON、启动诊断 |
| `user_adc.c` | ADC1 + DHT11 + GY-30，每秒一条环境 JSON |
| `user_display.c` | TFT 状态页，每秒刷新 |

### 4.2 服务端模块分工

| 模块 | 作用 |
|---|---|
| `tcp_bridge.py` | 监听 4999；**单客户端**；按 `\n` 拆行；JSON 校验与缓存；命令发送 + 回显等待（1.5 s） |
| `app.py` | Flask 路由与参数校验，把 HTTP 请求翻译成 bridge 调用 |
| `run.py` | 启动入口：先 `bridge.start()`，再 `app.run(5050)` |
| `esp_sim.py` | 无硬件时的设备模拟器，便于先把云端链路跑通 |

---

## 5. 一次远程点灯的完整旅程

```mermaid
sequenceDiagram
    participant B as 浏览器
    participant F as Flask :5050
    participant T as TcpBridge :4999
    participant E as ESP8266
    participant S as STM32

    B->>F: POST /api/command {"led":"1"}
    F->>F: 校验字段（led 只能是 "0"/"1"）
    F->>T: send_command({"led":"1"})
    T->>E: TCP 发送 {"led":"1"}\r\n
    E->>S: 串口 +IPD,<len>:{"led":"1"}
    S->>S: Json_CommandProcess() 执行并更新状态
    S->>E: AT+CIPSEND + 回显完整状态
    E->>T: TCP {"led":"1","fan":"0","buz":"0"}
    T->>F: 唤醒等待线程，返回 status
    F->>B: 200 {ok:true, echo, status, mismatch:{}}
```

**要点：不是"发出去就算成功"，而是"等到设备回显真实状态才算成功"。**
若设备实际状态与请求不一致，接口返回 `mismatch` 字段指明哪一项没生效。

### 5.1 反方向：设备上报

```text
STM32 每秒产生两条 JSON
   {"rtc":{"yea":2018,"mon":1,"day":1,"hou":0,"min":0,"sec":12}}
   {"adc":{"mv":3291,"temp":26,"humi":20,"dht":1,"lux":249,"gy30":1}}
        │
        ├─→ USART1 本地打印（JS0/JS1 可关）
        └─→ 镜像到 ESP8266 → AT+CIPSEND → TCP
                     │
              TcpBridge 按 \n 拆行、解析、更新缓存
                     │
        GET /api/time、/api/adc 直接读缓存（带 age 表示数据新鲜度）
```

**服务器不主动轮询设备**，只消费设备推上来的数据 —— 设备每秒推一次，天然就是"最新值"。

---

## 6. 协议速查

### 6.1 控制字段

| 字段 | 取值 | 含义 | 硬件 |
|---|---|---|---|
| `led` | `"0"` / `"1"` | 灭 / 亮 | PB15（低电平点亮） |
| `fan` | `"0"` / `"1"` / `"2"` | 停 / 正转 / 反转 | PB14 / PB13（低电平有效，换向前先全断） |
| `buz` | `"0"` / `"1"` | 停 / 响 | PB12（低电平响） |

- 可以只发部分字段，未出现的字段保持原状态；
- `{}` 不改变输出，只用于**读取当前状态**；
- 收到任何控制帧，固件都会回显**完整**的 `led/fan/buz`。

### 6.2 上报字段

| JSON | 频率 | 说明 |
|---|---|---|
| `{"rtc":{...}}` | 1 Hz | 年/月/日/时/分/秒（短字段 `yea/mon/hou/min/sec`） |
| `{"adc":{...}}` | 1 Hz | `mv` 电压、`temp/humi` 温湿度、`lux` 光照、`dht/gy30` 读取成功标志 |
| `{"led":..,"fan":..,"buz":..}` | 事件触发 | 控制回显 |
| `{"boot":{...}}` | 上电一次 | 版本号与 RTC 初始化诊断 |

### 6.3 HTTP 接口

| 方法 | 路径 | 作用 |
|---|---|---|
| `GET` | `/` | 网页控制台 |
| `GET` | `/api/link` | TCP 链路状态（`connected`、`peer`） |
| `GET` | `/api/status` | 向设备发 `{}` 并读回显 |
| `GET` | `/api/time` | 最近一次 RTC 缓存 |
| `GET` | `/api/adc` | 最近一次环境缓存 |
| `POST` | `/api/command` | 下发控制命令 |

错误码：`400` = 参数非法；`503` = 设备未连接 / 发送失败 / 回显超时。

---

## 7. 六个关键设计取舍

| 设计 | 为什么这么做 |
|---|---|
| **设备当 Client，服务器当 Server** | 设备在 NAT / 局域网后面，没有公网 IP；主动往外连才不需要端口映射 |
| **本地串口与远程 TCP 共用一套 JSON** | 一套协议、一个解析函数（`Json_CommandProcess`），本地调试和远程控制逻辑不会分叉 |
| **USART1 输出镜像到 ESP** | 不用为远程单独写一套上报逻辑；`JS0/JS1` 只关本地显示，不影响 TCP |
| **命令等回显 + 1.5 s 超时** | 让"控制成功"有客观依据，避免网页显示成功但灯没亮 |
| **服务器只缓存、不落库** | 设备每秒推最新值，缓存足够；结构简单、重启无数据一致性问题 |
| **ESP 的 RST/EN 直接接高** | V2 的 PB6/PB7 被 GY-30 的 I2C 占用，不能再用 GPIO 控制复位 |

---

## 8. 部署与运维

| 项 | 值 |
|---|---|
| 云端 TCP 接入 | `YOUR_SERVER_IP:4999`（ESP8266 主动连） |
| 云端网页 / API | `http://YOUR_SERVER_IP:5050` |
| 运行方式 | systemd：`ertcs-linux.service`（`run.py` 先起 TCP 再起 Flask） |
| 安全组放行 | 入站 `4999/tcp`、`5050/tcp` |
| 服务端代码位置 | `/home/ubuntu/ertcs_linux/` |

```bash
# 常用运维
systemctl status ertcs-linux
sudo systemctl restart ertcs-linux
journalctl -u ertcs-linux -f

# 无硬件时先跑通云端
cd linux_http && python3 esp_sim.py 127.0.0.1 4999
```

> **端口冲突提醒**：`4999` 只能被一个程序占用。若另有服务（例如自己写的调试 TCP 服务端）也想用 4999，
> bridge 会以 `Address already in use` 启动失败，需要二选一或改端口。

---

## 9. 边界与限制

| 限制 | 说明 |
|---|---|
| TCP **单连接** | `listen(1)`，新设备连上会顶掉旧连接（一套系统对应一块板子） |
| 命令长度 | 单条 JSON 建议 ≤ 63 字节（固件命令缓冲 64 字节） |
| 回显超时 | 1.5 s，超时返回 503 |
| **无鉴权、无加密** | 知道 `IP:5050` 的人都能控制，部署到公网必须加 token / 白名单 / HTTPS |
| 数据不落库 | 只有"最新值"，没有历史曲线 |
| AT 日志混排 | 本地 USART1 上 JSON 与 `[ESP-TX]/[ESP-RX]` 交织，解析器需忽略非 JSON 行 |
| 重连粒度 | 断线后固件每 5 秒重连一次，最长约 5 s 空窗 |

---

## 10. 讲给别人听的话术

### 30 秒版

> 这是一套物联网演示系统。STM32 采集电压、温湿度、光照，控制灯、风扇、蜂鸣器，数据用 JSON；本地串口和 WiFi 远程共用同一套协议。
> ESP8266 用 AT 指令把 JSON 送到云服务器的 4999 端口，服务器上的 Python 程序缓存数据，再通过 5050 端口的 Flask 网页对外提供。
> 网页下发命令后，服务器会等设备回显真实状态（1.5 秒超时），所以显示的是设备**实际状态**，不是"发出去就算成功"。
> 设备主动往外连，所以板子放在任何能上网的地方都能被控制，不需要公网 IP。

### 3 分钟版（讲四个点）

1. **端到端闭环**：浏览器 → HTTP → TCP → 串口 → 硬件 → 原路回显，每一跳都有明确协议。
2. **双通道同协议**：本地串口既能调试又能镜像到网络，一套 JSON 打通现场和远程。
3. **可靠性设计**：IWDG 1 s 看门狗、断线 5 s 自动重连、命令回显超时、传感器读取失败保留上次有效值。
4. **工程化落点**：云端 systemd 常驻、模拟器可脱离硬件联调、HTTP API 可直接被其它系统调用。

### 常见提问怎么答

| 提问 | 回答 |
|---|---|
| 为什么不用 MQTT？ | 本项目的报文很简单（每秒两条 JSON + 偶发命令），TCP + JSON 足够；更便于说明"收发 + 分帧 + 校验"的底层细节。 |
| 为什么不存数据库？ | 目标是"看当前状态 + 控制"，不是历史分析；缓存最新值最省事，也不会出现库与服务不一致。 |
| 设备掉线怎么办？ | 固件每 5 秒重连一次；界面 `/api/link` 显示 `connected`，退出连接时服务端会清空缓存避免显示过期数据。 |
| 怎么保证命令真的执行了？ | 设备执行后回显完整状态，服务端比对请求与实际，不一致就返回 `mismatch`。 |
| 安全怎么考虑？ | 当前适用于内网演示：无鉴权。上生产需要加 token、来源白名单、HTTPS，或改走 TLS + MQTT 认证。 |

---

## 11. 附录：关键文件与排错

| 文件 | 作用 |
|---|---|
| `RVMDK/V2/Project/Pro/ERTCS.uvprojx` | V2 Keil 工程 |
| `RVMDK/V2/USER/SRC/user_usart.c` | USART1 协议、JS/AT 命令、TCP 镜像 |
| `RVMDK/V2/USER/SRC/user_json.c` | JSON 解析与回显 |
| `RVMDK/V2/USER/SRC/user_esp8266.c` | USART2 AT 驱动、TCP 收发、重连 |
| `RVMDK/V2/USER/SRC/user_rtc.c` | RTC、时间 JSON、启动诊断 |
| `RVMDK/V2/USER/SRC/user_adc.c` | ADC + DHT11 + GY-30 |
| `RVMDK/V2/USER/SRC/user_display.c` | TFT 状态页 |
| `linux_http/tcp_bridge.py` | TCP 4999 服务、状态缓存、回显等待 |
| `linux_http/app.py` | Flask HTTP API |
| `linux_http/run.py` | 启动入口 |
| `linux_http/esp_sim.py` | 设备模拟器 |
| `web_control/app.py` | 本地 USB 串口版 Web API |

### 排错速查

| 现象 | 排查方向 |
|---|---|
| 本地串口无输出 | COM 口、波特率 `19200`、TX/RX 是否交叉 |
| 本地有 JSON，网页无数据 | 云安全组是否放行 `4999`；ESP 是否连上 WiFi |
| 网页能开但 `/api/link` 未连接 | `AT+CIPSTART` 是否成功；服务器 IP / 端口是否正确 |
| 远程控制超时（503） | 看 `mismatch` / `error`；TCP 4999 是否稳定；命令是否超过 63 字节 |
| 控制无效果 | `led/fan/buz` 必须是字符串数字；`fan` 只能是 `0/1/2` |
| DHT11 / GY-30 异常 | PB3、PB6/PB7 接线与上拉；失败时固件保留上次有效值 |
| TFT 缺列 / 花边 | 调整 `LCD_X_OFFSET`、`LCD_Y_OFFSET`；必要时 `LCD_H` 改 `120` |
| 启动报 `Address already in use` | 4999 被其它程序占用（如自建 TCP 服务），需二选一 |
