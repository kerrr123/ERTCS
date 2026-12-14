#include "stm32f10x.h"
#include "user_gy30.h"
#include "delay.h"

/* GY-30 / BH1750 on I2C1: PB6 = SCL, PB7 = SDA. */
#define GY30_I2C                    I2C1
#define GY30_ADDR_WRITE             0x46U   /* 7-bit address 0x23, ADDR pin low */
#define GY30_ADDR_READ              0x47U
#define GY30_POWER_ON               0x01U
#define GY30_CONT_H_RES1            0x10U   /* continuous high resolution, 1 lx */

/* I2C event timeout, in polling iterations. */
#define GY30_I2C_TIMEOUT            100000U

static uint8_t s_gy30_ready = GY30_ERROR;

static uint8_t GY30_WaitEvent(uint32_t event)
{
  uint32_t timeout = GY30_I2C_TIMEOUT;

  while(I2C_CheckEvent(GY30_I2C, event) != SUCCESS)
  {
    if(timeout == 0U)
    {
      return GY30_ERROR;
    }
    timeout--;
  }

  return GY30_SUCCESS;
}

static uint8_t GY30_WriteCmd(uint8_t command)
{
  I2C_GenerateSTART(GY30_I2C, ENABLE);
  if(GY30_WaitEvent(I2C_EVENT_MASTER_MODE_SELECT) != GY30_SUCCESS)
  {
    goto error;
  }

  I2C_Send7bitAddress(GY30_I2C, GY30_ADDR_WRITE, I2C_Direction_Transmitter);
  if(GY30_WaitEvent(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED) != GY30_SUCCESS)
  {
    goto error;
  }

  I2C_SendData(GY30_I2C, command);
  if(GY30_WaitEvent(I2C_EVENT_MASTER_BYTE_TRANSMITTED) != GY30_SUCCESS)
  {
    goto error;
  }

  I2C_GenerateSTOP(GY30_I2C, ENABLE);
  return GY30_SUCCESS;

error:
  I2C_GenerateSTOP(GY30_I2C, ENABLE);
  return GY30_ERROR;
}

/**************************************************************************************
 * Description: Configure PB6/PB7 as I2C1 and put BH1750 into continuous mode.
 **************************************************************************************/
uint8_t GY30_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStructure;
  I2C_InitTypeDef I2C_InitStructure;

  s_gy30_ready = GY30_ERROR;

  RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
  RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C1, ENABLE);

  GPIO_InitStructure.GPIO_Pin = GPIO_Pin_6 | GPIO_Pin_7;
  GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_OD;
  GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
  GPIO_Init(GPIOB, &GPIO_InitStructure);

  I2C_DeInit(GY30_I2C);
  I2C_InitStructure.I2C_Mode = I2C_Mode_I2C;
  I2C_InitStructure.I2C_ClockSpeed = 100000;
  I2C_InitStructure.I2C_DutyCycle = I2C_DutyCycle_2;
  I2C_InitStructure.I2C_Ack = I2C_Ack_Enable;
  I2C_InitStructure.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
  I2C_InitStructure.I2C_OwnAddress1 = 0x00;
  I2C_Init(GY30_I2C, &I2C_InitStructure);
  I2C_Cmd(GY30_I2C, ENABLE);

  if(GY30_WriteCmd(GY30_POWER_ON) != GY30_SUCCESS)
  {
    return GY30_ERROR;
  }

  sw_delay_ms(10);

  if(GY30_WriteCmd(GY30_CONT_H_RES1) != GY30_SUCCESS)
  {
    return GY30_ERROR;
  }

  /* First continuous measurement takes at most 180 ms. */
  sw_delay_ms(180);
  s_gy30_ready = GY30_SUCCESS;
  return GY30_SUCCESS;
}

/**************************************************************************************
 * Description: Read the latest 16-bit BH1750 result and convert it to integer lux.
 *              lux = raw / 1.2 = raw * 5 / 6
 **************************************************************************************/
uint8_t GY30_ReadLux(uint16_t *lux)
{
  uint8_t high_byte;
  uint8_t low_byte;
  uint16_t raw;
  uint32_t value;

  if((s_gy30_ready != GY30_SUCCESS) || (lux == 0))
  {
    return GY30_ERROR;
  }

  I2C_GenerateSTART(GY30_I2C, ENABLE);
  if(GY30_WaitEvent(I2C_EVENT_MASTER_MODE_SELECT) != GY30_SUCCESS)
  {
    goto error;
  }

  I2C_Send7bitAddress(GY30_I2C, GY30_ADDR_READ, I2C_Direction_Receiver);
  if(GY30_WaitEvent(I2C_EVENT_MASTER_RECEIVER_MODE_SELECTED) != GY30_SUCCESS)
  {
    goto error;
  }

  /* First byte with ACK, then NACK the second byte and generate STOP. */
  I2C_AcknowledgeConfig(GY30_I2C, ENABLE);

  if(GY30_WaitEvent(I2C_EVENT_MASTER_BYTE_RECEIVED) != GY30_SUCCESS)
  {
    goto error;
  }
  high_byte = I2C_ReceiveData(GY30_I2C);

  I2C_AcknowledgeConfig(GY30_I2C, DISABLE);

  if(GY30_WaitEvent(I2C_EVENT_MASTER_BYTE_RECEIVED) != GY30_SUCCESS)
  {
    goto error;
  }
  low_byte = I2C_ReceiveData(GY30_I2C);

  I2C_GenerateSTOP(GY30_I2C, ENABLE);
  I2C_AcknowledgeConfig(GY30_I2C, ENABLE);

  raw = ((uint16_t)high_byte << 8) | (uint16_t)low_byte;
  value = ((uint32_t)raw * 5U + 3U) / 6U;
  if(value > 65535U)
  {
    value = 65535U;
  }

  *lux = (uint16_t)value;
  return GY30_SUCCESS;

error:
  I2C_GenerateSTOP(GY30_I2C, ENABLE);
  I2C_AcknowledgeConfig(GY30_I2C, ENABLE);
  return GY30_ERROR;
}
