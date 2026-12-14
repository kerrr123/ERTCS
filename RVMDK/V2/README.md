# ERTCS V2（USART1 本地 + USART2 ESP8266 远程）

V2 在 V1 基础上增加 ESP8266 远程链路与 ST7735 状态屏，保留本地串口控制与显示功能：

- 本地 USART1：`PA9/PA10`，`19200 8N1`，JSON 控制与上报，用于本地监听/调试
- ESP8266：`USART2`，`PA2/PA3`，`115200 8N1`
- 传感器/外设：PB0 ADC、PB3 DHT11、PB6/PB7 GY-30、PA4/PA5 IMU、PB12~PB15 输出
- IWDG：约 1s

## ESP8266 连接

- 工作模式：Station
- WiFi SSID：`YOUR_WIFI_SSID`
- WiFi 密码：`YOUR_WIFI_PASSWORD`
- TCP 服务器：`YOUR_SERVER_IP:4999`
- ESP8266 的 `EN/RST` 直接接高电平，不使用 GPIO 控制
  - 早期原型曾用 PB6/PB7 控制 RST/EN
  - V2 的 PB6/PB7 已被 GY-30 的 I2C1 占用，不能再复用

## 数据链路

STM32 的 JSON 输出同时：

1. 从 USART1 发给本地串口
2. 镜像到 ESP8266，通过 TCP 发给 Linux 服务器

远程服务器下发的 JSON 命令由 ESP8266 的 `+IPD` 数据解析后交给 `Json_CommandProcess()`，与本地 USART1 命令共用同一套控制逻辑。

## TFT 状态屏

V2 使用 1.8 寸 ST7735 TFT，模拟 SPI。市面上常见 128x160、128x128 和标称 128x120 的模块，驱动中按 128x160 的 GRAM 初始化，但界面只使用顶部约 112 行，因此三种分辨率都能显示完整内容。由于原设计的 PB12/PB13/PB15 已被蜂鸣器、风扇和 LED 占用，TFT 改到以下空闲引脚：

| TFT | STM32 |
|---|---|
| `SCK` | `PB8` |
| `MOSI/SDA` | `PB9` |
| `RST` | `PB10` |
| `RS/DC` | `PB11` |
| `CS` | `PB5` |
| `VCC` | 3.3V |
| `GND` | GND |
| `LED/BLK` | 3.3V（背光） |

屏幕每秒刷新一次，采用紧凑 8 行布局，只占用 y=0..103，兼容 128x120 和 128x128 面板：

```text
ERTCS V2
W:OK T:OK I:OK
2018-01-01
00:00:12
L:0 F:STP B:0
V:3.29V T:26C
H:20% LUX:249lx
R:22 P:0 Y:21
```

说明：

- 只使用 ASCII 字库，不包含早期原型中的汉字和图片数组，避免 Flash 占用过大。
- 标题行使用 8x16 字体，其余行使用 12px 小字体；温度、湿度、光照、外设状态、ESP8266 连接状态和 IMU 姿态每秒更新。
- 连接状态中 `WIFI` 表示是否已经获取 IP，`TCP` 表示是否连接到 `YOUR_SERVER_IP:4999`，`I` 表示 IMU 是否在线。
- 最后一行 `R/P/Y` 为 IMU 欧拉角（单位：度）；IMU 离线时显示 `I:--`。
- 驱动里通过 `LCD_X_OFFSET`、`LCD_Y_OFFSET` 修正 ST7735 的显示窗口偏移，默认分别为 `2` 和 `1`；若左右边缘仍被裁掉或底部有花边，可优先调整这两个宏。
- 若面板实际可显示高度只有 120 行，可把 `lcd.h` 中的 `LCD_H` 改为 `120`，界面内容仍能完整容纳。
- TFT 的 `LED/BLK` 背光脚通常需要接 3.3V；如果你的模块是低电平点亮，请按模块资料处理。

## IMU 九轴姿态（I2C）

IMU 通过**软件 I2C** 接入，使用两个空闲引脚：

官方模块有左右两组接口：左侧是 UART（`RX/TX/GND/5V`），右侧是 I2C（`SDA/SCL/GND/3V3`）。I2C 请接右侧这一组：

| IMU 右侧 I2C | STM32 | 说明 |
|---|---|---|
| `3V3` | 3.3V | I2C 侧供电，禁止把 5V 接到此脚 |
| `GND` | GND | 共地 |
| `SCL` | `PA4` | 软件 I2C 时钟 |
| `SDA` | `PA5` | 软件 I2C 数据 |

- 模块没有模式切换开关，UART 和 I2C 是两组独立接口；用 I2C 时接右侧即可，左侧 RX/TX 可以不接。
- 官方参数：I2C 100kHz，启动时间约 5 秒；刚上电时短暂显示 `ok:0` 属正常。
- 模块 I2C 接口通常自带上拉；先用模块自带上拉测试，不要再并联 2.7k。只有在确认 SCL/SDA 对 3V3 没有上拉时，才加 2.7k。
- IMU 与 GY-30 地址都是 `0x23`，因此必须使用 PA4/PA5 独立总线，不能接到 PB6/PB7。

- 7 位地址：`0x23`，时钟约 100kHz。
- **GY-30 也是 0x23**，因此 IMU 不能直接和 GY-30 共用 PB6/PB7 的 I2C1 总线；本方案用 PA4/PA5 独立软件 I2C，GY-30 继续使用 PB6/PB7。
- SCL/SDA 需要 `4.7kΩ` 上拉到 3.3V；如果模块自带 I2C 上拉，可先不外加。
- 固件每 `200ms`（5Hz）读取一次原始加速度/陀螺仪/磁力计、四元数、欧拉角和气压数据，并通过 USART1/TCP 上报：

```json
{"imu":{"ok":1,"roll":1.25,"pitch":-3.40,"yaw":128.6,"qw":0.98,"qx":0.01,"qy":-0.03,"qz":0.19,"temp":31.5,"height":0.12,"pressure":100235.0}}
```

- `roll/pitch/yaw` 单位为度；`qw/qx/qy/qz` 为四元数；`height` 单位 m，`pressure` 单位 Pa，`temp` 单位 ℃。
- 气压字段仅十轴模块才有；九轴/六轴模块不返回 `temp/height/pressure`，但姿态仍然有效。
- 当前六轴模块没有磁力计和气压计：`roll/pitch` 由加速度计+陀螺仪融合，`yaw` 为相对航向，会随时间缓慢漂移；这是六轴 IMU 的正常特性。
- 读取失败时发送 `{"imu":{"ok":0}}`，网页保留上一次姿态并显示异常/延迟。
- 相关文件：`USER/SRC/user_imu.c`、`USER/INC/user_imu.h`。

## AT 日志

V2 默认把 ESP8266 的 AT 收发日志镜像到本地 USART1：

```text
[ESP-TX] AT
[ESP-RX] OK
[ESP-TX] AT+CIPSEND=...
[ESP-RX] >
[ESP-RX] SEND OK
[ESP-IPD] {"led":"1"}
```

这些日志只发往 USART1，不会回灌到 ESP8266。日志会与 JSON 帧混在一起，串口助手可以直接查看；本地网页解析器会忽略非 JSON 行。

如果不需要 AT 日志，把 `user_esp8266.h` 中的：

```c
#define ESP_LOG_TO_USART1 1
```

改为 `0` 即可。

## USART1 本地打印开关

V2 支持在 USART1 上直接发送 3 个字符的文本命令：

| 命令 | 作用 |
|---|---|
| `JS0` | 关闭 USART1 上的 JSON 打印 |
| `JS1` | 打开 USART1 上的 JSON 打印 |
| `AT0` | 关闭 USART1 上的 ESP8266 AT 日志 |
| `AT1` | 打开 USART1 上的 ESP8266 AT 日志 |

说明：

- `JS0` 只关闭本地 USART1 的 JSON 显示，**不会停止向 ESP8266 远程发送 JSON**。
- `AT0` 只关闭本地 AT 日志，不会停止 ESP8266 的 AT 通信。
- 命令可以带空格，大小写不敏感；建议串口助手勾选“发送新行”。
- 开关状态掉电不保存，复位后默认 JSON 打印和 AT 日志都打开。

## 文件

- `USER/SRC/user_esp8266.c`：USART2 + AT 指令 + `+IPD` 解析 + CIPSEND
- `USER/INC/user_esp8266.h`
- `USER/SRC/user_imu.c`：PA4/PA5 软件 I2C、IMU 寄存器读取与 JSON 上报
- `USER/INC/user_imu.h`
- `USER/SRC/main.c`：初始化与主循环
- `Project/Pro/ERTCS.uvprojx`：已加入 `user_esp8266.c`、`user_imu.c`

## 构建

使用 Keil MDK 打开：

```text
ERTCS/RVMDK/V2/Project/Pro/ERTCS.uvprojx
```

编译结果应为：

```text
0 Error(s), 0 Warning(s)
```

## 注意

- ESP8266 供电需要足够的 3.3V 电流，建议独立 3.3V 供电并共地。
- ESP8266 的 TX 接 STM32 `PA3`，RX 接 STM32 `PA2`。
- 本地 USART1 仍保持 19200，现有本地网页/串口工具可直接使用。
- 远程 TCP 服务器不可达时，本地 USART1 功能仍然正常；程序会每 5 秒尝试重连。
