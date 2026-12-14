# ERTCS — 环境监测与远程控制系统

STM32F103 + ESP8266 的环境监测/远程控制项目，历经三个架构：

| 架构 | 固件目录 | 服务端 | 说明 |
|---|---|---|---|
| V1 本地串口版 | `RVMDK/V1` | `web_control`（Windows USB 串口 Web） | 只通过 USART1 本地 JSON 控制/上报 |
| V2 + linux_http | `RVMDK/V2` | `linux_http`（TCP 4999 + Flask HTTP 5050 轮询） | 加 ESP8266 TCP 链路、TFT、IMU |
| **V3 + linux_MQTT** | **`RVMDK/V3`** | **`linux_MQTT`（MQTT Broker + Flask + SSE 实时推送）** | **V3 新增 MQTT 3.1.1、LM393 双引脚土壤湿度、新前端** |

## 目录

```text
ERTCS/
├─ RVMDK/
│  ├─ V1/                  V1 固件（Keil 工程 + 标准外设库）
│  ├─ V2/                  V2 固件（README 说明 V2 架构）
│  └─ V3/                  V3 固件（README 说明 V3 改动与引脚规划）
├─ linux_http/             V2 云服务（TCP 4999 + Flask 5050）
├─ linux_MQTT/             V3 云服务（MQTT 1883 + Flask 5051 + SSE 前端）
├─ web_control/            V1/本地 USB 串口 Web 控制台（Windows）
├─ ERTCS-V2+linux_http-架构梳理.md
├─ 接口汇总.md
├─ 通信协议.xlsx
└─ test/                   过程资料（操作日志、进度摘要、过程脚本，git 忽略）
```

## 快速开始

- **V3 固件构建**：Keil MDK 打开 `RVMDK/V3/Project/Pro/ERTCS.uvprojx`，编译结果应为 `0 Error(s), 0 Warning(s)`，详见 [RVMDK/V3/README.md](RVMDK/V3/README.md)。
- **V3 云服务/前端**：见 [linux_MQTT/README.md](linux_MQTT/README.md)；WSL 下 `bash linux_MQTT/run_test.sh` 会自动拉起本地 mosquitto、云服务、设备模拟器和端到端校验。
- **V2 云服务**：见 [linux_http/README.md](linux_http/README.md)。
- **本地串口 Web**：见 [web_control/README.md](web_control/README.md)。

## 分支与标签

`main` 为全量集成分支（V1 + V2 + V3 三套架构代码并存，当前工作树所在分支）。
各架构另有独立分支，仅保留该架构所需内容；版本标签指向对应分支的完成态：

| 分支 | 内容 | 标签 |
|---|---|---|
| `main` | 全量集成（V1 + V2 + V3 + 文档） | —— |
| `arch/v1-local` | V1 固件（`RVMDK/V1`） | `v1.0.0` |
| `arch/v2-http` | V2 固件 + `linux_http` + `web_control` | `v2.0.0` |
| `arch/v3-mqtt` | V3 固件 + `linux_MQTT` | `v3.0.0` |
| `baseline-import` 标签 | 初始 V1/V2 基线导入提交 | `baseline-import` |

切换架构分支示例：

```bash
git switch arch/v3-mqtt     # 只看 V3 + linux_MQTT
git switch main             # 回到全量
git tag -n                  # 查看版本标签说明
```

> 切换分支会改变工作树文件（未提交的本地改动请先提交或暂存）；`test/` 工作线目录不受 git 管理，切换后仍在原位置。

## 版本记录

- `v1.0.0`：V1 本地串口固件。
- `v2.0.0`：V2 固件 + linux_http（TCP 4999 / HTTP 5050） + web_control。
- `v3.0.0`：V3 固件（ERTCS-V3-MQTT，新增 LM393 土壤湿度 / MQTT 3.1.1）+ linux_MQTT（SSE 推送前端，替代轮询）。
- `baseline-import`：导入初始仓库状态（未改动）。
