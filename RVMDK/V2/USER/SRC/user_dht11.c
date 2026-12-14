#include "stm32f10x.h"
#include "user_dht11.h"
#include "delay.h"

/* DHT11 data pin: PB3 (JTDO). JTAG is disabled in DHT11_Init, SWD is kept. */
#define DHT11_PORT              GPIOB
#define DHT11_PIN               GPIO_Pin_3

/* Maximum time to wait for one DHT11 level transition. */
#define DHT11_WAIT_TIMEOUT_US   200

static void DHT11_ModeOutput(void)
{
  GPIO_InitTypeDef GPIO_InitStructure;

  GPIO_InitStructure.GPIO_Pin = DHT11_PIN;
  GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
  GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
  GPIO_Init(DHT11_PORT, &GPIO_InitStructure);
}

static void DHT11_ModeInput(void)
{
  GPIO_InitTypeDef GPIO_InitStructure;

  GPIO_InitStructure.GPIO_Pin = DHT11_PIN;
  GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IPU;
  GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
  GPIO_Init(DHT11_PORT, &GPIO_InitStructure);
}

/* Wait until the pin leaves the given level, with a bounded timeout. */
static uint8_t DHT11_WaitWhile(uint8_t level, uint16_t timeout_us)
{
  while(GPIO_ReadInputDataBit(DHT11_PORT, DHT11_PIN) == level)
  {
    if(timeout_us == 0)
    {
      return DHT11_ERROR;
    }
    sw_delay_us(1);
    timeout_us--;
  }

  return DHT11_SUCCESS;
}

/* Read one byte, MSB first. *ok is set to DHT11_ERROR on timeout. */
static uint8_t DHT11_ReadByte(uint8_t *ok)
{
  uint8_t i;
  uint8_t value = 0;

  for(i = 0; i < 8; i++)
  {
    /* Each bit starts with a 50us low level. */
    if(DHT11_WaitWhile(0, DHT11_WAIT_TIMEOUT_US) != DHT11_SUCCESS)
    {
      *ok = DHT11_ERROR;
      return 0;
    }

    /* 40us later: high means bit 1, low means bit 0. */
    sw_delay_us(40);

    if(GPIO_ReadInputDataBit(DHT11_PORT, DHT11_PIN) != 0)
    {
      if(DHT11_WaitWhile(1, DHT11_WAIT_TIMEOUT_US) != DHT11_SUCCESS)
      {
        *ok = DHT11_ERROR;
        return 0;
      }
      value |= (uint8_t)(1U << (7U - i));
    }
  }

  *ok = DHT11_SUCCESS;
  return value;
}

/**************************************************************************************
 * Description: Configure PB3 as DHT11 data pin.
 *              PB3 is JTDO by default, so JTAG is disabled here. SWD remains usable.
 **************************************************************************************/
void DHT11_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStructure;

  RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB | RCC_APB2Periph_AFIO, ENABLE);
  GPIO_PinRemapConfig(GPIO_Remap_SWJ_JTAGDisable, ENABLE);

  GPIO_InitStructure.GPIO_Pin = DHT11_PIN;
  GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
  GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
  GPIO_Init(DHT11_PORT, &GPIO_InitStructure);

  GPIO_SetBits(DHT11_PORT, DHT11_PIN);
}

/**************************************************************************************
 * Description: Read one DHT11 frame: humidity, temperature and checksum.
 *              Returns DHT11_SUCCESS only when the checksum is valid.
 **************************************************************************************/
uint8_t DHT11_Read(DHT11_Data_TypeDef *data)
{
  uint8_t result = DHT11_ERROR;
  uint8_t ok = DHT11_SUCCESS;
  uint8_t humi_i = 0;
  uint8_t humi_d = 0;
  uint8_t temp_i = 0;
  uint8_t temp_d = 0;
  uint8_t sum = 0;

  if(data == 0)
  {
    return DHT11_ERROR;
  }

  /* Host start signal: low for at least 18ms, then release high. */
  DHT11_ModeOutput();
  GPIO_ResetBits(DHT11_PORT, DHT11_PIN);
  sw_delay_ms(20);
  GPIO_SetBits(DHT11_PORT, DHT11_PIN);
  sw_delay_us(30);
  DHT11_ModeInput();

  /* Sensor response: about 80us low, then about 80us high. */
  if(DHT11_WaitWhile(1, DHT11_WAIT_TIMEOUT_US) != DHT11_SUCCESS)
  {
    goto cleanup;
  }
  if(DHT11_WaitWhile(0, DHT11_WAIT_TIMEOUT_US) != DHT11_SUCCESS)
  {
    goto cleanup;
  }
  if(DHT11_WaitWhile(1, DHT11_WAIT_TIMEOUT_US) != DHT11_SUCCESS)
  {
    goto cleanup;
  }

  humi_i = DHT11_ReadByte(&ok);
  if(ok != DHT11_SUCCESS) goto cleanup;
  humi_d = DHT11_ReadByte(&ok);
  if(ok != DHT11_SUCCESS) goto cleanup;
  temp_i = DHT11_ReadByte(&ok);
  if(ok != DHT11_SUCCESS) goto cleanup;
  temp_d = DHT11_ReadByte(&ok);
  if(ok != DHT11_SUCCESS) goto cleanup;
  sum = DHT11_ReadByte(&ok);
  if(ok != DHT11_SUCCESS) goto cleanup;

  if(sum == (uint8_t)(humi_i + humi_d + temp_i + temp_d))
  {
    data->humi_int = humi_i;
    data->humi_deci = humi_d;
    data->temp_int = temp_i;
    data->temp_deci = temp_d;
    data->check_sum = sum;
    result = DHT11_SUCCESS;
  }

cleanup:
  DHT11_ModeOutput();
  GPIO_SetBits(DHT11_PORT, DHT11_PIN);

  return result;
}
