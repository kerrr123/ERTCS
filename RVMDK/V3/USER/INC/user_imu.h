#ifndef __USER_IMU_H
#define __USER_IMU_H

#include "stm32f10x.h"

#define IMU_SUCCESS   1
#define IMU_ERROR     0

/*
 * IMU I2C interface:
 *   SCL = PA4, SDA = PA5, software I2C, 100 kHz, 7-bit address 0x23.
 *   The module and GY-30 both use address 0x23, so they must stay on
 *   separate buses. GY-30 keeps I2C1 on PB6/PB7.
 */
#define IMU_I2C_ADDR       0x23U

typedef struct
{
  uint8_t ok;
  uint8_t version_high;
  uint8_t version_mid;
  uint8_t version_low;

  float ax;
  float ay;
  float az;
  float gx;
  float gy;
  float gz;
  float mx;
  float my;
  float mz;

  float qw;
  float qx;
  float qy;
  float qz;

  float roll;
  float pitch;
  float yaw;

  uint8_t baro_ok;
  float height;
  float temperature;
  float pressure;
  float pressure_contrast;
} IMU_Data_TypeDef;

uint8_t IMU_Init(void);
void IMU_Poll(void);
uint8_t IMU_Read(IMU_Data_TypeDef *data);
void IMU_GetData(IMU_Data_TypeDef *data);

/* Called from SysTick_Handler() to provide the 1 ms polling timebase. */
void IMU_TickHandler(void);

#endif
