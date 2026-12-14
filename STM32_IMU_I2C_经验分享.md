# STM32 接 Yahboom 六轴 IMU：I2C 调试经验

> 同一款模组 · STM32F103C6T6 · 软件 I2C · PB10/PB11  
> 一句话：这次卡住的不是 I2C 时序，而是**地址、寄存器、数据类型**用错了。

---

## 1. 接线：只接四根线

| IMU 引脚 | 接到 | 说明 |
|---|---|---|
| 3V3 | 3.3V | 统一 3.3V 逻辑，不要接 5V |
| GND | GND | **必须共地**，只接 SCL/SDA 不接 GND 是最常见的“没反应” |
| SCL | **PB10** | 软件 I2C 时钟 |
| SDA | **PB11** | 软件 I2C 数据；模块一般自带 4.7k 上拉 |
| RX / TX | 不接 | 模块不能同时挂在 USB-TTL 上 |

```text
STM32F103C6T6                 Yahboom IMU
3V3  ───────────────────────  3V3
GND  ───────────────────────  GND
PB10 ───────────────────────  SCL
PB11 ───────────────────────  SDA
                              RX / TX  x  不接
```

注意：

- **IMU 不能同时插在电脑 USB-TTL 上**。如果模块还在和上位机通信，先拔掉 USB-TTL 的 TX/RX，或者整个拔掉。
- 本项目 **PB6/PB7 已经给 GY-30 光照**，IMU 不要再接这两个脚。
- 杜邦线尽量短；长线/多设备时，SCL、SDA 可再各并一个 4.7k 上拉到 3.3V。
- 上电前用万用表确认 3.3V、GND、SCL、SDA 没有接反/短路。

---

## 2. 先确认协议：别把 UART 表当成 I2C 用

同一款模块的资料里有两套寄存器表，**地址、寄存器、数据类型都不一样**：

| 项目 | UART 寄存器表 | 官方 IIC 例程（本项目） |
|---|---|---|
| 7 位地址 | 0x50 | **0x23** |
| Euler | 0x3D/0x3E/0x3F，int16 | **0x26**，3 × float32，**弧度** |
| Quaternion | 0x51~0x54，int16 | **0x16**，4 × float32 |
| 温度 | 0x40，int16 | 0x32 气压结构里的 float（六轴可能为 0） |
| 换算 | raw / 32768 × 180° | 弧度 × 57.29578 |

判断方法：打开官方 IIC 例程，看这几个宏和 `to_float()`：

```c
#define IMU_I2C_ADDRESS   0x23
#define IMU_FUNC_QUAT     0x16   // 4 × float32: w x y z
#define IMU_FUNC_EULER    0x26   // 3 × float32: roll pitch yaw (rad)
#define IMU_FUNC_BARO     0x32   // 4 × float32

static float to_float(const uint8_t *bytes) {
    float value;
    memcpy(&value, bytes, sizeof(float));  // STM32 小端
    return value;
}
```

看到 `memcpy` 和 `RAD2DEG` 就应该明白：**Euler/Quat 是 float32，小端，Euler 单位是弧度**。

---

## 3. 软件 I2C：读寄存器的标准帧

官方例程就是软件 I2C，所以本项目也用 GPIO 模拟：PB10=SCL、PB11=SDA，5 µs 高 + 5 µs 低，约 100 kHz。

```text
START
  → (addr << 1) | 0     // 0x23 写 = 0x46
  → ACK
  → reg                 // 例如 0x26
  → ACK
  → 重复 START
  → (addr << 1) | 1     // 0x23 读 = 0x47
  → ACK
  → 读 N 字节：前 N-1 回 ACK，最后 1 字节回 NACK
  → STOP
```

核心函数：

```c
static uint8_t i2c_read_reg(uint8_t addr, uint8_t reg,
                            uint8_t *buf, uint8_t len)
{
    uint8_t i;

    if (!i2c_start()) return 0;
    if (!i2c_write_byte((uint8_t)(addr << 1))) { i2c_stop(); return 0; }
    if (!i2c_write_byte(reg))                 { i2c_stop(); return 0; }
    if (!i2c_start())                         { i2c_stop(); return 0; }
    if (!i2c_write_byte((uint8_t)((addr << 1) | 1))) { i2c_stop(); return 0; }

    for (i = 0; i < len; i++)
        buf[i] = i2c_read_byte((i + 1 < len) ? 1 : 0);

    i2c_stop();
    return 1;
}
```

要点：

- PB10/PB11 都配置为**开漏输出**；读 SDA 时切换为**输入上拉**。
- 读 ACK 时先释放 SDA，在第 9 个时钟高电平采样；低电平表示 ACK。
- 最后 1 字节回 NACK，再发 STOP，不要让从设备继续驱动数据线。

---

## 4. float 解析与必须做的校验

官方用 `memcpy` 解析 float，STM32 是小端。更关键的是：IMU 刚上电或总线受扰时可能读回全 0，**不校验就会把 0,0,0 当成有效姿态**。

```c
static float float_le(const uint8_t *p)
{
    union { uint32_t u; float f; } v;
    v.u = ((uint32_t)p[0]) |
          ((uint32_t)p[1] << 8) |
          ((uint32_t)p[2] << 16) |
          ((uint32_t)p[3] << 24);
    return v.f;
}

/* 读 Quat(0x16) + Euler(0x26) 之后： */
norm = 0.0f;
for (i = 0; i < 4; i++) {
    q[i] = float_le(&qbytes[i * 4]);
    if (q[i] != q[i] || q[i] > 1.5f || q[i] < -1.5f) return FAIL;
    norm += q[i] * q[i];
}
if (norm < 0.5f || norm > 1.5f) return FAIL;   // 丢弃全 0 / 未就绪

for (i = 0; i < 3; i++) {
    e[i] = float_le(&ebytes[i * 4]);
    if (e[i] != e[i] || fabs(e[i]) > 7.0f) return FAIL;  // 弧度范围
}
```

经验：

- **四元数必须满足 |q|≈1**，否则丢弃。
- Euler 是弧度，显示前乘 `57.29578`。
- 初始化成功后重试 3~5 次首采样；主循环每 100 ms 读一次。
- 连续失败 3 次才把 `ok` 置 0，避免偶发干扰让网页闪「—」。

---

## 5. 踩坑与排查

| 现象 | 先查什么 | 结论 |
|---|---|---|
| `IMU=0`，`IA=0` | VCC/GND、SCL/SDA 通断、是否还插 USB-TTL | 物理层没通，或模块还在串口模式 |
| `IMU=0`，`IA=35` | 0x26/0x16 是否读对、q 模长是否通过 | 地址对了，但格式/校验没过 |
| `IMU=1`，角度全 0 | 有没有做四元数模长≈1 的校验 | 把全 0 当成了有效姿态 |
| 数值偶尔跳 0 | 杜邦线、上拉、读太快 | 接触不良或首帧未就绪 |
| 网页「—」但服务器有数据 | `/api/state` 原始 JSON | 网页解析/缓存问题 |
| I2C 有波形但无 ACK | 地址、从设备供电、时序 | 地址错或从设备没上电 |

一个很实用的办法：在状态行里加 `IA=` 字段，上报实际应答的 7 位 I2C 地址（十进制）。

```text
IMU=1 ROLL=14465 PITCH=-453 YAW=-4075 QW=-8815 QX=-30202 QY=8955 QZ=-166 IA=35
```

- `IA=35` 即 0x23：模块在 PB10/PB11 上应答了。
- `IA=0`：一个设备都没找到，先查线、电源、USB-TTL。
- `IMU=0` + `IA=35`：地址对了，但数据格式/校验没过。

---

## 6. 实测结果

```text
IMU=1 ROLL=14465 PITCH=-453 YAW=-4075
QW=-8815 QX=-30202 QY=8955 QZ=-166
IT=-- IA=35
```

- 网页端 `IMU 在线 / I2C 0x23`，1 Hz 拉数据，浏览器本地 60 FPS 渲染 3D 飞机。
- 实测页面里飞机是侧翻的，因为模块当前安装方向约为**横滚 145°**；这是真实姿态，不是页面算错。
- 把模块按丝印 X/Y 放平，或在 Yahboom 上位机里做零位/加计校准，就会回到水平。
- 六轴模块没有气压计，`IT=--` 是正常现象，不是故障。

---

## 7. 复用清单

- [ ] 模块 VCC 接 3.3V，GND 与 STM32 共地。
- [ ] SCL→PB10，SDA→PB11；不要接 PB6/PB7（本项目已给 GY-30）。
- [ ] RX/TX 不接；USB-TTL 必须拔掉，模块不能同时挂两边。
- [ ] 线尽量短；长线/多设备时 SCL、SDA 各并 4.7k 上拉到 3.3V。
- [ ] 地址、寄存器、数据类型先对照官方 IIC 例程，不要凭串口文档猜。
- [ ] Euler 按弧度解析，再乘 57.29578 转角度。
- [ ] 四元数做 `|q|≈1` 校验；全 0 数据直接丢弃。
- [ ] 状态行带上 `IA=`，网页显示 I2C 地址，排查快很多。

---

## 8. 一句话经验

> **先让数据在 MCU 里正确，再让数据上云，最后才让它好看。**

顺序反过来，就会在网页、ESP、服务器之间来回怀疑；真正的问题可能一直藏在 I2C 的地址和寄存器里。

---

参考：Yahboom IMU-Sensor 资料包中的《STM32-IIC Data Reading》与 `BSP/mcu_model/imu_i2c_driver.c`  
GitHub: <https://github.com/YahboomTechnology/IMU-Sensor>
