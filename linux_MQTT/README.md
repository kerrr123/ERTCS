# ERTCS Linux MQTT 云服务

V3 将 V2 的「STM32 → ESP8266 → TCP 4999 → Flask HTTP 5050（网页轮询）」改为：

```text
STM32F103 (ERTCS V3)
   └─ USART2 AT ─ ESP8266 ── TCP 1883 ──▶ Mosquitto MQTT Broker
                                              │  telemetry / link
                                              ▼
                                      linux_MQTT (Flask)
                                         ├─ MQTT 订阅 / 下发命令
                                         ├─ 内存缓存最新状态
                                         └─ SSE (/api/stream) 实时推送
                                              │
                                              ▼
                                        浏览器（EventSource）
```

与 V2 的关键差异：

| 项 | V2 (linux_http) | V3 (linux_MQTT) |
|---|---|---|
| 设备接入 | 自建 TCP 4999 服务、按行 JSON | MQTT Broker 1883，标准 Pub/Sub |
| 命令下发 | TCP 直写、等待回显 | 发布到 `ertcs/v3/cmd`，设备回显到 `telemetry` |
| 设备在线 | TCP 连接状态 | `ertcs/v3/link` 保留消息 + LWT（掉线自动 offline） |
| 页面刷新 | 浏览器定时请求 `/api/adc`、`/api/time` 等 | 页面只建立一次 SSE（EventSource），服务端有更新才推送 |
| 扩展性 | 单连接，一套系统一块板子 | 天然多设备，只需扩展 topic 前缀 |

## 目录

```text
linux_MQTT/
├─ app.py              Flask 路由：页面 + /api/state /api/stream /api/command
├─ mqtt_bridge.py      paho-mqtt 客户端、缓存、SSE 分发、命令回显等待
├─ run.py              启动入口（先启动 MQTT bridge 再起 Flask）
├─ sim_device.py       设备模拟器（替代 STM32，模拟遥测与命令回显）
├─ test_e2e.py         端到端测试脚本（HTTP + SSE + 模拟设备）
├─ run_test.sh         WSL 一键测试（本地 broker + 服务 + 模拟器 + 校验）
├─ mosquitto_test.conf 本机测试 broker 配置（127.0.0.1:1883，匿名）
├─ mosquitto.conf      云服务器部署示例配置
├─ ertcs-mqtt.service  云服务器 systemd 服务示例
├─ requirements.txt
├─ templates/index.html
└─ static/css/style.css, static/js/main.js
```

## 主题与协议

主题前缀默认 `ertcs/v3`，可用环境变量 `ERTCS_TOPIC_PREFIX` 修改（固件 `user_mqtt.h` 中的宏需同步修改）。

| 主题 | 方向 | QoS / 保留 | 内容 |
|---|---|---|---|
| `ertcs/v3/telemetry` | 设备 → 云 | QoS 0 | 每帧 JSON 文本（见下） |
| `ertcs/v3/cmd` | 云 → 设备 | QoS 1 | 控制命令 JSON，如 `{"led":"1"}` |
| `ertcs/v3/link` | 设备 → 云 | QoS 0 / retained | `online` / `offline`；`offline` 由 LWT 触发 |

遥测 JSON 帧（与固件本地 USART1 打印完全一致）：

```json
{"rtc":{"yea":2026,"mon":12,"day":14,"hou":20,"min":40,"sec":12}}
{"adc":{"mv":3291,"temp":26,"humi":20,"dht":1,"lux":249,"gy30":1}}
{"soil":{"raw":1650,"pct":62,"do":1,"ok":1}}
{"imu":{"ok":1,"roll":1.25,"pitch":-3.40,"yaw":128.6,"qw":0.98,"qx":0.01,"qy":-0.03,"qz":0.19}}
{"led":"1","fan":"2","buz":"0"}
```

- `rtc/adc/soil` 每秒一帧，`imu` 约 5 Hz；`{"led","fan","buz"}` 是收到命令后的完整状态回显。
- 命令只允许 `led` ∈ `0/1`、`fan` ∈ `0/1/2`、`buz` ∈ `0/1`，可只发部分字段；设备始终回显完整三字段。
- 固件 `CONNECT` 中把 `offline` 设为保留遗嘱（LWT）；`SUBACK` 后发布保留的 `online`。Broker 在设备掉线时自动发布 `offline`。
- 设备在线判定 = 最近 15 秒内有遥测且 `link` 为 online（`mqtt_bridge.py` 的 `LINK_STALE_SECONDS`）。

## Web API

| 方法 | 路径 | 说明 |
|---|---|---|
| `GET` | `/` | 新版前端页面（浅色「田间手账」风格） |
| `GET` | `/api/state` | 一次获取完整快照（页面首屏用，不轮询） |
| `GET` | `/api/link` | MQTT/设备链路状态 |
| `GET` | `/api/stream` | SSE 推送，事件 `state`，每 15 秒发送心跳注释 |
| `POST` | `/api/command` | 下发命令，等待设备回显（1.5 秒超时），比对返回 `mismatch` |

`/api/command` 成功返回：

```json
{"ok":true,"sent":{"led":"1"},"echo":"{\"led\":\"1\",\"fan\":\"0\",\"buz\":\"0\"}",
 "status":{"led":"1","fan":"0","buz":"0"},"mismatch":{},"message":"下发成功，回显状态一致"}
```

## 环境变量

| 变量 | 默认 | 说明 |
|---|---|---|
| `ERTCS_MQTT_HOST` | `127.0.0.1` | Broker 地址（云上一般为本机或内网地址） |
| `ERTCS_MQTT_PORT` | `1883` | Broker 端口 |
| `ERTCS_TOPIC_PREFIX` | `ertcs/v3` | 主题前缀 |
| `ERTCS_MQTT_USER` / `ERTCS_MQTT_PASS` | 空 | Broker 启用认证时使用 |
| `ERTCS_HTTP_HOST` | `0.0.0.0` | Web 监听地址 |
| `ERTCS_HTTP_PORT` | `5051` | Web 端口（避开 V2 的 5050） |

## 本地运行（WSL Ubuntu 22.04）

```bash
cd linux_MQTT
python3 -m venv .venv
source .venv/bin/activate
pip install -r requirements.txt
# 先启动 mosquitto（见下），再启动云服务：
python3 run.py
# 另开终端启动设备模拟器：
python3 sim_device.py --host 127.0.0.1 --port 1883 --prefix ertcs/v3
```

浏览器打开 `http://127.0.0.1:5051`。

### 本机实测（无网络也可用 WSL 回环）

本机 WSL 的 `eth0` 临时无网络，因此项目在 `test/` 过程目录里用 Windows 侧下载的 deb 包把 mosquitto 解包到
`~/ertcs_mqtt/root`，并用离线 wheel 安装了 `paho-mqtt 2.2.0`：

```bash
# 一键测试：broker(127.0.0.1:1883) + run.py(5051) + sim_device.py + test_e2e.py
cd linux_MQTT
bash run_test.sh
```

`run_test.sh` 默认 `MOSQUITTO_BIN=$HOME/ertcs_mqtt/root/usr/sbin/mosquitto`，
`LD_LIBRARY_PATH=$HOME/ertcs_mqtt/root/usr/lib/x86_64-linux-gnu`；
如果系统已安装 mosquitto，可直接 `MOSQUITTO_BIN=/usr/sbin/mosquitto bash run_test.sh`。

实测输出：

```text
PASS telemetry cached (mv=3291 soil=88%)
PASS link online (127.0.0.1:1883)
PASS command led=1 accepted (200)
PASS command led=1 echoed ({'buz': '0', 'fan': '0', 'led': '1'})
PASS command fan=2 echoed ({'buz': '0', 'fan': '2', 'led': '1'})
PASS invalid command rejected (400)
PASS SSE state event pushed
ALL 7 CHECKS PASSED
```

## 云服务器部署（Ubuntu，与 V2 相同目标）

1. 安装 Broker 并放行端口：

```bash
sudo apt update
sudo apt install -y mosquitto mosquitto-clients
sudo cp mosquitto.conf /etc/mosquitto/conf.d/ertcs.conf
sudo systemctl enable --now mosquitto
sudo systemctl restart mosquitto
# 云安全组需放行：TCP 1883（设备/MQTT）、TCP 5051（网页）
sudo ufw allow 1883/tcp
sudo ufw allow 5051/tcp
```

2. 上传本目录到 `/home/ubuntu/ertcs_mqtt`，创建 venv 并安装依赖：

```bash
sudo mkdir -p /home/ubuntu/ertcs_mqtt && sudo chown ubuntu:ubuntu /home/ubuntu/ertcs_mqtt
# 上传文件...
cd /home/ubuntu/ertcs_mqtt
python3 -m venv .venv
source .venv/bin/activate
pip install -r requirements.txt
```

3. 安装 systemd 服务：

```bash
sudo cp ertcs-mqtt.service /etc/systemd/system/ertcs-mqtt.service
sudo systemctl daemon-reload
sudo systemctl enable --now ertcs-mqtt
sudo systemctl status ertcs-mqtt
journalctl -u ertcs-mqtt -f
```

4. 固件侧 `RVMDK/V3/USER/INC/user_mqtt.h` 把 `MQTT_BROKER_HOST` 改成云服务器公网 IP（默认沿用 V2 的 `YOUR_SERVER_IP`），`MQTT_BROKER_PORT_STR` 保持 `1883`，重新编译烧录。
5. 网页访问 `http://<服务器IP>:5051`。

> 安全提示：示例配置默认 `allow_anonymous true`（与 V2 无鉴权水平一致，便于本地演示）。
> 公网正式使用请按 `mosquitto.conf` 头注释启用 `mosquitto_passwd` 认证并配置 `ERTCS_MQTT_USER/PASS`；
> 固件当前 CONNECT 未带用户名密码字段，启用认证需在 `user_mqtt.c` 的 `MQTT_SendConnect()` 中扩展。

## 为什么不再轮询

- 设备端：数据变化时主动 PUBLISH，不需要服务器定时询问设备；MQTT 的 TCP 长连接 + 20 秒 PINGREQ 保活维持链路。
- 服务端：paho 回调收到 PUBLISH 就更新缓存并通知 SSE 订阅者，没有任何定时拉取。
- 浏览器端：只创建一次 `EventSource('/api/stream')`；服务端有更新时主动推送整份快照，断线由浏览器自动重连。
- 「命令闭环」保留：`POST /api/command` 发布到 cmd 主题后，等待设备控制回显（1.5 s）并逐字段比对 `mismatch`。

## 限制与注意

- 服务端内存缓存只保留最新值，不落库，不保存历史曲线。
- 命令串行化（`_cmd_lock`）保证并发请求不串回显。
- 设备离线后前端仍保留最后一次快照，但徽标显示离线，`age` 持续增长。
- `run.py` 使用 Flask 内置服务器（threaded），适合演示/小规模；公网长期运行建议前置反向代理（nginx）并为 SSE 关闭缓冲（已设置 `X-Accel-Buffering: no`）。
