#include "stm32f10x.h"
#include "user_imu.h"
#include "user_usart.h"
#include "delay.h"
#include <string.h>

/*
 * IMU I2C wiring:
 *   PA4 -> SCL
 *   PA5 -> SDA
 *   VCC -> 3.3V, GND -> GND
 *   SCL/SDA need 4.7k pull-ups to 3.3V if the module has none.
 *
 * The IMU and GY-30 both use 7-bit address 0x23.  GY-30 keeps the
 * hardware I2C1 bus on PB6/PB7; this driver uses a separate software
 * I2C bus on PA4/PA5 so the two devices do not conflict.
 */

#define IMU_SCL_PORT          GPIOA
#define IMU_SCL_PIN           GPIO_Pin_4
#define IMU_SDA_PORT          GPIOA
#define IMU_SDA_PIN           GPIO_Pin_5

#define IMU_ADDR_WRITE        ((uint8_t)(IMU_I2C_ADDR << 1))
#define IMU_ADDR_READ         ((uint8_t)((IMU_I2C_ADDR << 1) | 0x01U))

#define IMU_I2C_DELAY_US      5U
#define IMU_POLL_INTERVAL_MS  200U
#define IMU_OFFLINE_REPORT    5U

#define IMU_REG_VERSION       0x01U
#define IMU_REG_ACCEL_START   0x04U
#define IMU_REG_GYRO_START    0x0AU
#define IMU_REG_MAG_START     0x10U
#define IMU_REG_QUAT_START    0x16U
#define IMU_REG_EULER_START   0x26U
#define IMU_REG_BARO_START    0x32U
#define IMU_RAW_LEN           18U
#define IMU_QUAT_LEN          16U
#define IMU_EULER_LEN         12U
#define IMU_BARO_LEN          16U

#define IMU_PI                3.14159265358979323846f

#define IMU_SCL_HIGH()        GPIO_SetBits(IMU_SCL_PORT, IMU_SCL_PIN)
#define IMU_SCL_LOW()         GPIO_ResetBits(IMU_SCL_PORT, IMU_SCL_PIN)
#define IMU_SDA_HIGH()        GPIO_SetBits(IMU_SDA_PORT, IMU_SDA_PIN)
#define IMU_SDA_LOW()         GPIO_ResetBits(IMU_SDA_PORT, IMU_SDA_PIN)
#define IMU_SDA_READ()        GPIO_ReadInputDataBit(IMU_SDA_PORT, IMU_SDA_PIN)

static IMU_Data_TypeDef s_imu_data;
static volatile uint32_t s_tick_ms = 0;
static uint32_t s_last_poll_ms = 0;
static uint8_t s_fail_count = 0;
static uint8_t s_systick_started = 0;

static void IMU_Delay(void)
{
  sw_delay_us(IMU_I2C_DELAY_US);
}

static void IMU_SDA_SetOutput(void)
{
  GPIO_InitTypeDef GPIO_InitStructure;

  GPIO_InitStructure.GPIO_Pin = IMU_SDA_PIN;
  GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_OD;
  GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
  GPIO_Init(IMU_SDA_PORT, &GPIO_InitStructure);
}

static void IMU_SDA_SetInput(void)
{
  GPIO_InitTypeDef GPIO_InitStructure;

  GPIO_InitStructure.GPIO_Pin = IMU_SDA_PIN;
  GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IPU;
  GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
  GPIO_Init(IMU_SDA_PORT, &GPIO_InitStructure);
}

static void IMU_BusInit(void)
{
  GPIO_InitTypeDef GPIO_InitStructure;

  RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

  GPIO_InitStructure.GPIO_Pin = IMU_SCL_PIN | IMU_SDA_PIN;
  GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_OD;
  GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
  GPIO_Init(GPIOA, &GPIO_InitStructure);

  IMU_SDA_HIGH();
  IMU_SCL_HIGH();
  IMU_Delay();
}

static void IMU_BusRecover(void)
{
  uint8_t i;

  IMU_SDA_HIGH();
  IMU_Delay();

  for(i = 0U; i < 9U; i++)
  {
    IMU_SCL_LOW();
    IMU_Delay();
    IMU_SCL_HIGH();
    IMU_Delay();
  }

  /* STOP condition. */
  IMU_SDA_LOW();
  IMU_Delay();
  IMU_SCL_HIGH();
  IMU_Delay();
  IMU_SDA_HIGH();
  IMU_Delay();
}

static void IMU_Start(void)
{
  IMU_SDA_SetOutput();
  IMU_SDA_HIGH();
  IMU_Delay();
  IMU_SCL_HIGH();
  IMU_Delay();
  IMU_SDA_LOW();
  IMU_Delay();
  IMU_SCL_LOW();
  IMU_Delay();
}

static void IMU_Stop(void)
{
  IMU_SDA_SetOutput();
  IMU_SDA_LOW();
  IMU_Delay();
  IMU_SCL_HIGH();
  IMU_Delay();
  IMU_SDA_HIGH();
  IMU_Delay();
}

/* Return 0 when the slave acknowledged the byte. */
static uint8_t IMU_WriteByte(uint8_t value)
{
  uint8_t i;
  uint8_t ack;

  IMU_SDA_SetOutput();

  for(i = 0U; i < 8U; i++)
  {
    if((value & 0x80U) != 0U)
    {
      IMU_SDA_HIGH();
    }
    else
    {
      IMU_SDA_LOW();
    }
    value <<= 1;

    IMU_Delay();
    IMU_SCL_HIGH();
    IMU_Delay();
    IMU_SCL_LOW();
    IMU_Delay();
  }

  IMU_SDA_SetInput();
  IMU_Delay();
  IMU_SCL_HIGH();
  IMU_Delay();
  ack = IMU_SDA_READ();
  IMU_SCL_LOW();
  IMU_Delay();
  IMU_SDA_SetOutput();
  IMU_SDA_HIGH();

  return ack;
}

/* ack != 0: master ACKs this byte; ack == 0: NACK before STOP. */
static uint8_t IMU_ReadByte(uint8_t ack)
{
  uint8_t i;
  uint8_t value = 0U;

  IMU_SDA_SetInput();

  for(i = 0U; i < 8U; i++)
  {
    IMU_Delay();
    IMU_SCL_HIGH();
    IMU_Delay();
    value <<= 1;
    if(IMU_SDA_READ() != 0U)
    {
      value |= 0x01U;
    }
    IMU_SCL_LOW();
    IMU_Delay();
  }

  IMU_SDA_SetOutput();

  if(ack != 0U)
  {
    IMU_SDA_LOW();
    IMU_Delay();
    IMU_SCL_HIGH();
    IMU_Delay();
    IMU_SCL_LOW();
    IMU_Delay();
    IMU_SDA_HIGH();
  }
  else
  {
    IMU_SDA_HIGH();
    IMU_Delay();
    IMU_SCL_HIGH();
    IMU_Delay();
    IMU_SCL_LOW();
    IMU_Delay();
  }

  return value;
}

static uint8_t IMU_ReadRegs(uint8_t reg, uint8_t *buf, uint16_t len)
{
  uint16_t i;

  if((buf == 0) || (len == 0U))
  {
    return IMU_ERROR;
  }

  IMU_Start();

  if(IMU_WriteByte(IMU_ADDR_WRITE) != 0U)
  {
    IMU_Stop();
    return IMU_ERROR;
  }

  if(IMU_WriteByte(reg) != 0U)
  {
    IMU_Stop();
    return IMU_ERROR;
  }

  /* Repeated START for the read phase. */
  IMU_Start();

  if(IMU_WriteByte(IMU_ADDR_READ) != 0U)
  {
    IMU_Stop();
    return IMU_ERROR;
  }

  for(i = 0U; i < len; i++)
  {
    buf[i] = IMU_ReadByte((i + 1U < len) ? 1U : 0U);
  }

  IMU_Stop();
  return IMU_SUCCESS;
}

/* Probe one 7-bit address; used only for startup diagnostics. */
static uint8_t IMU_Probe(uint8_t addr)
{
  uint8_t ack;

  IMU_Start();
  ack = IMU_WriteByte((uint8_t)(addr << 1));
  IMU_Stop();

  return (ack == 0U) ? IMU_SUCCESS : IMU_ERROR;
}

static void IMU_DebugHex(uint8_t value)
{
  static const char hex[] = "0123456789ABCDEF";
  USART1_SendDebugByte((uint8_t)hex[(value >> 4) & 0x0FU]);
  USART1_SendDebugByte((uint8_t)hex[value & 0x0FU]);
}

static void IMU_ScanBus(void)
{
  uint8_t addr;
  uint8_t found = 0U;

  USART1_SendDebugStr("[IMU] scan PA4/PA5:");
  for(addr = 0x08U; addr <= 0x77U; addr++)
  {
    if(IMU_Probe(addr) == IMU_SUCCESS)
    {
      USART1_SendDebugStr(" 0x");
      IMU_DebugHex(addr);
      found++;
    }
  }

  if(found == 0U)
  {
    USART1_SendDebugStr(" none");
  }
  USART1_SendDebugStr("\r\n");
}

static int16_t IMU_GetInt16(const uint8_t *p)
{
  return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static float IMU_GetFloat(const uint8_t *p)
{
  uint32_t raw;
  float value;

  raw = ((uint32_t)p[0]) |
        ((uint32_t)p[1] << 8) |
        ((uint32_t)p[2] << 16) |
        ((uint32_t)p[3] << 24);
  memcpy(&value, &raw, sizeof(value));
  return value;
}

static void IMU_SendFixed(float value, uint8_t decimals)
{
  int32_t scale = 1;
  int32_t scaled;
  uint32_t fraction;
  uint32_t divisor;
  uint8_t i;

  /* Avoid JSON "nan"/"inf" if the module returns an invalid float. */
  if(value != value)
  {
    value = 0.0f;
  }
  if(value > 100000000.0f)
  {
    value = 100000000.0f;
  }
  else if(value < -100000000.0f)
  {
    value = -100000000.0f;
  }

  for(i = 0U; i < decimals; i++)
  {
    scale *= 10;
  }

  if(value >= 0.0f)
  {
    scaled = (int32_t)(value * (float)scale + 0.5f);
  }
  else
  {
    scaled = (int32_t)(value * (float)scale - 0.5f);
  }

  if(scaled < 0)
  {
    USART1_SendByte('-');
    scaled = -scaled;
  }

  USART1_SendUint((uint32_t)(scaled / scale));

  if(decimals != 0U)
  {
    USART1_SendByte('.');
    fraction = (uint32_t)(scaled % scale);
    divisor = (uint32_t)(scale / 10);
    while(divisor > 0U)
    {
      USART1_SendByte((uint8_t)('0' + ((fraction / divisor) % 10U)));
      divisor /= 10U;
    }
  }
}

static void IMU_SendJson(const IMU_Data_TypeDef *data)
{
  const float rad_to_deg = 180.0f / IMU_PI;

  USART1_SendStr((uint8_t *)"{\"imu\":{\"ok\":");
  USART1_SendByte((data->ok != 0U) ? '1' : '0');

  if(data->ok != 0U)
  {
    USART1_SendStr((uint8_t *)",\"roll\":");
    IMU_SendFixed(data->roll * rad_to_deg, 2U);
    USART1_SendStr((uint8_t *)",\"pitch\":");
    IMU_SendFixed(data->pitch * rad_to_deg, 2U);
    USART1_SendStr((uint8_t *)",\"yaw\":");
    IMU_SendFixed(data->yaw * rad_to_deg, 2U);

    USART1_SendStr((uint8_t *)",\"qw\":");
    IMU_SendFixed(data->qw, 4U);
    USART1_SendStr((uint8_t *)",\"qx\":");
    IMU_SendFixed(data->qx, 4U);
    USART1_SendStr((uint8_t *)",\"qy\":");
    IMU_SendFixed(data->qy, 4U);
    USART1_SendStr((uint8_t *)",\"qz\":");
    IMU_SendFixed(data->qz, 4U);

    if(data->baro_ok != 0U)
    {
      USART1_SendStr((uint8_t *)",\"temp\":");
      IMU_SendFixed(data->temperature, 1U);
      USART1_SendStr((uint8_t *)",\"height\":");
      IMU_SendFixed(data->height, 2U);
      USART1_SendStr((uint8_t *)",\"pressure\":");
      IMU_SendFixed(data->pressure, 1U);
    }
  }

  USART1_SendStr((uint8_t *)"}}\r\n");
}

uint8_t IMU_Init(void)
{
  uint8_t version[3];

  IMU_BusInit();
  sw_delay_ms(100);

  if(s_systick_started == 0U)
  {
    (void)SysTick_Config(SystemCoreClock / 1000U);
    s_systick_started = 1U;
  }

  if(IMU_ReadRegs(IMU_REG_VERSION, version, 3U) != IMU_SUCCESS)
  {
    IMU_BusRecover();
    if(IMU_ReadRegs(IMU_REG_VERSION, version, 3U) != IMU_SUCCESS)
    {
      USART1_SendDebugStr("[IMU] no ACK at 0x23\r\n");
      IMU_ScanBus();
      s_imu_data.ok = 0U;
      return IMU_ERROR;
    }
  }

  USART1_SendDebugStr("[IMU] version ");
  USART1_SendDebugUint(version[0]);
  USART1_SendDebugStr(".");
  USART1_SendDebugUint(version[1]);
  USART1_SendDebugStr(".");
  USART1_SendDebugUint(version[2]);
  USART1_SendDebugStr("\r\n");

  s_imu_data.version_high = version[0];
  s_imu_data.version_mid = version[1];
  s_imu_data.version_low = version[2];
  s_imu_data.ok = 0U;
  return IMU_SUCCESS;
}

uint8_t IMU_Read(IMU_Data_TypeDef *data)
{
  uint8_t raw[IMU_RAW_LEN];
  uint8_t quat[IMU_QUAT_LEN];
  uint8_t euler[IMU_EULER_LEN];
  uint8_t baro[IMU_BARO_LEN];
  uint8_t quat_ok;
  uint8_t euler_ok;
  float norm;
  float accel_ratio = 16.0f / 32767.0f;
  float gyro_ratio = (2000.0f / 32767.0f) * (IMU_PI / 180.0f);
  float mag_ratio = 800.0f / 32767.0f;

  if(data == 0)
  {
    return IMU_ERROR;
  }

  /* Raw blocks are optional; the 3D page only needs quaternion/Euler.
     Read them independently so a missing magnetometer or barometer does
     not take the whole pose offline. */
  memset(raw, 0, sizeof(raw));
  (void)IMU_ReadRegs(IMU_REG_ACCEL_START, &raw[0], 6U);
  (void)IMU_ReadRegs(IMU_REG_GYRO_START, &raw[6], 6U);
  (void)IMU_ReadRegs(IMU_REG_MAG_START, &raw[12], 6U);

  quat_ok = (IMU_ReadRegs(IMU_REG_QUAT_START, quat, IMU_QUAT_LEN) == IMU_SUCCESS) ? 1U : 0U;
  euler_ok = (IMU_ReadRegs(IMU_REG_EULER_START, euler, IMU_EULER_LEN) == IMU_SUCCESS) ? 1U : 0U;
  if((quat_ok == 0U) && (euler_ok == 0U))
  {
    return IMU_ERROR;
  }

  data->ax = (float)IMU_GetInt16(&raw[0]) * accel_ratio;
  data->ay = (float)IMU_GetInt16(&raw[2]) * accel_ratio;
  data->az = (float)IMU_GetInt16(&raw[4]) * accel_ratio;
  data->gx = (float)IMU_GetInt16(&raw[6]) * gyro_ratio;
  data->gy = (float)IMU_GetInt16(&raw[8]) * gyro_ratio;
  data->gz = (float)IMU_GetInt16(&raw[10]) * gyro_ratio;
  data->mx = (float)IMU_GetInt16(&raw[12]) * mag_ratio;
  data->my = (float)IMU_GetInt16(&raw[14]) * mag_ratio;
  data->mz = (float)IMU_GetInt16(&raw[16]) * mag_ratio;

  data->qw = (quat_ok != 0U) ? IMU_GetFloat(&quat[0]) : 0.0f;
  data->qx = (quat_ok != 0U) ? IMU_GetFloat(&quat[4]) : 0.0f;
  data->qy = (quat_ok != 0U) ? IMU_GetFloat(&quat[8]) : 0.0f;
  data->qz = (quat_ok != 0U) ? IMU_GetFloat(&quat[12]) : 0.0f;

  data->roll  = (euler_ok != 0U) ? IMU_GetFloat(&euler[0]) : 0.0f;
  data->pitch = (euler_ok != 0U) ? IMU_GetFloat(&euler[4]) : 0.0f;
  data->yaw   = (euler_ok != 0U) ? IMU_GetFloat(&euler[8]) : 0.0f;

  /* Reject all-zero / not-ready data and out-of-range Euler angles. */
  if(quat_ok != 0U)
  {
    norm = data->qw * data->qw + data->qx * data->qx +
           data->qy * data->qy + data->qz * data->qz;
    if((data->qw != data->qw) || (data->qx != data->qx) ||
       (data->qy != data->qy) || (data->qz != data->qz) ||
       (norm < 0.5f) || (norm > 1.5f))
    {
      quat_ok = 0U;
    }
  }
  if(euler_ok != 0U)
  {
    if((data->roll != data->roll) || (data->pitch != data->pitch) ||
       (data->yaw != data->yaw) ||
       (data->roll > 7.0f) || (data->roll < -7.0f) ||
       (data->pitch > 7.0f) || (data->pitch < -7.0f) ||
       (data->yaw > 7.0f) || (data->yaw < -7.0f))
    {
      euler_ok = 0U;
    }
  }

  if((quat_ok == 0U) && (euler_ok == 0U))
  {
    return IMU_ERROR;
  }
  if(quat_ok == 0U)
  {
    data->qw = 0.0f;
    data->qx = 0.0f;
    data->qy = 0.0f;
    data->qz = 0.0f;
  }
  if(euler_ok == 0U)
  {
    data->roll = 0.0f;
    data->pitch = 0.0f;
    data->yaw = 0.0f;
  }

  /* Barometer is optional (10-axis only). */
  data->baro_ok = 0U;
  data->height = 0.0f;
  data->temperature = 0.0f;
  data->pressure = 0.0f;
  data->pressure_contrast = 0.0f;
  if(IMU_ReadRegs(IMU_REG_BARO_START, baro, IMU_BARO_LEN) == IMU_SUCCESS)
  {
    data->height            = IMU_GetFloat(&baro[0]);
    data->temperature       = IMU_GetFloat(&baro[4]);
    data->pressure          = IMU_GetFloat(&baro[8]);
    data->pressure_contrast = IMU_GetFloat(&baro[12]);
    data->baro_ok = 1U;
  }

  data->ok = 1U;
  return IMU_SUCCESS;
}

void IMU_GetData(IMU_Data_TypeDef *data)
{
  if(data != 0)
  {
    *data = s_imu_data;
  }
}

void IMU_TickHandler(void)
{
  s_tick_ms++;
}

void IMU_Poll(void)
{
  if((uint32_t)(s_tick_ms - s_last_poll_ms) < IMU_POLL_INTERVAL_MS)
  {
    return;
  }
  s_last_poll_ms = s_tick_ms;

  if(IMU_Read(&s_imu_data) == IMU_SUCCESS)
  {
    s_fail_count = 0U;
    IMU_SendJson(&s_imu_data);
  }
  else
  {
    if(s_fail_count < 255U)
    {
      s_fail_count++;
    }

    /* Keep the last valid pose through short glitches; only report offline
       after several consecutive failures. */
    if(s_fail_count >= 3U)
    {
      s_imu_data.ok = 0U;
      if((s_fail_count == 3U) || ((s_fail_count % IMU_OFFLINE_REPORT) == 0U))
      {
        IMU_SendJson(&s_imu_data);
      }
    }
    IMU_BusRecover();
  }
}
