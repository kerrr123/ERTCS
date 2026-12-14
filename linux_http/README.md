# ERTCS Linux HTTP + TCP 服务器

Linux 端同时提供：

- HTTP 网页：`http://<服务器IP>:5050`
- ESP8266 TCP 接入：`0.0.0.0:4999`

ESP8266 主动连接 TCP 4999，STM32 通过 ESP8266 上报 RTC、电压、温湿度和光照；网页通过 TCP 下发 LED、风扇、蜂鸣器控制命令。

## 目录

```text
linux_http/
├─ app.py            Flask HTTP API
├─ tcp_bridge.py     TCP 4999 服务器与设备状态缓存
├─ run.py            启动入口
├─ requirements.txt
├─ templates/
└─ static/
```

## 本地运行

```bash
python3 -m venv .venv
source .venv/bin/activate
pip install -r requirements.txt
python3 run.py
```

浏览器打开：

```text
http://127.0.0.1:5050
```

TCP 服务器监听：

```text
0.0.0.0:4999
```

## Ubuntu 部署

```bash
cd ~
mkdir -p ertcs_linux
# 将本项目文件上传到 ~/ertcs_linux
cd ~/ertcs_linux
python3 -m venv .venv
source .venv/bin/activate
pip install -r requirements.txt
nohup python3 run.py > ertcs.log 2>&1 &
```

查看日志：

```bash
tail -f ~/ertcs_linux/ertcs.log
```

云服务器安全组/防火墙需要放行：

- TCP `4999`：ESP8266 接入
- TCP `5050`：网页访问

Ubuntu 本机防火墙示例：

```bash
sudo ufw allow 4999/tcp
sudo ufw allow 5050/tcp
```

## systemd 服务（推荐）

创建 `/etc/systemd/system/ertcs-linux.service`：

```ini
[Unit]
Description=ERTCS Linux HTTP and ESP8266 TCP bridge
After=network.target

[Service]
Type=simple
User=ubuntu
WorkingDirectory=/home/ubuntu/ertcs_linux
ExecStart=/home/ubuntu/ertcs_linux/.venv/bin/python3 /home/ubuntu/ertcs_linux/run.py
Restart=always
RestartSec=3

[Install]
WantedBy=multi-user.target
```

启用：

```bash
sudo systemctl daemon-reload
sudo systemctl enable --now ertcs-linux
sudo systemctl status ertcs-linux
```

## TCP 协议

ESP8266 与服务器之间使用一行一个 JSON，以 `\r\n` 结尾。

STM32 上报：

```json
{"rtc":{"yea":2018,"mon":1,"day":1,"hou":0,"min":0,"sec":0}}
{"adc":{"mv":3291,"temp":26,"humi":20,"dht":1,"lux":249,"gy30":1}}
{"imu":{"ok":1,"roll":1.25,"pitch":-3.40,"yaw":128.6,"qw":0.98,"qx":0.01,"qy":-0.03,"qz":0.19,"temp":31.5,"height":0.12,"pressure":100235.0}}
{"led":"0","fan":"0","buz":"0"}
```

网页下发：

```json
{"led":"1","fan":"0","buz":"0"}
```

字段说明：

- `led`：0/1
- `fan`：0 停止、1 正转、2 反转
- `buz`：0/1
- `dht`：DHT11 本次读取状态
- `gy30`：GY-30 本次读取状态
- `lux`：光照，单位 lx
- `imu.ok`：IMU 本次读取是否成功；`0` 表示模块离线或数据无效
- `imu.roll/pitch/yaw`：欧拉角，单位度
- `imu.qw/qx/qy/qz`：四元数，网页据此生成 3D 姿态动画
- `imu.temp/height/pressure`：IMU 气压计温度（℃）、相对高度（m）和气压（Pa）；仅十轴模块有。六轴模块没有气压计时通常为 `0`，网页会显示 `--`

网页的 IMU 卡片使用四元数驱动一个 **CSS 3D 小飞机**，每秒 60 帧对四元数做球面插值（slerp）；Roll/Pitch/Yaw 和四元数每 200ms 从 `/api/imu` 刷新一次。

## HTTP API

```text
GET  /api/link        TCP 链路状态
GET  /api/status      读取设备回显状态
GET  /api/time        最近一次 RTC
GET  /api/adc         最近一次电压/温湿度/光照
GET  /api/imu         最近一次 IMU 姿态/四元数/气压
POST /api/command     下发控制命令
```

## 与 V2 固件的对应关系

V2 固件：

- `USART1`：本地 19200 8N1，保留 JSON 控制/上报，用于本地监听和调试
- `USART2`：`PA2/PA3`，115200 8N1，接 ESP8266
- IMU：`PA4/PA5` 软件 I2C，7 位地址 `0x23`，5Hz 上报
- ESP8266 工作模式：Station
- WiFi：SSID `YOUR_WIFI_SSID`，密码 `YOUR_WIFI_PASSWORD`
- TCP 服务器：`YOUR_SERVER_IP:4999`
- ESP8266 的 EN/RST 直接接高电平，不使用 GPIO 控制，避免与 GY-30 的 PB6/PB7 冲突

## 注意

- GY-30 仍使用 PB6/PB7 的 I2C1，V2 没有把这两个脚改给 ESP 的 RST/EN。
- ESP8266 必须和服务器网络互通，且云服务器安全组放行 4999。
- 若 ESP8266 断开，网页会显示“未连接”，STM32 本地 USART1 仍可正常工作。
- 网页每 3 秒刷新一次 TCP 链路状态，ESP8266 重连后自动恢复显示。
