#include "stm32f10x.h"
#include "user_soil.h"
#include "user_adc.h"
#include "user_usart.h"

/*
 * LM393 soil-moisture module with a two-pin resistive probe.
 *
 * Wiring plan (V3):
 *   LM393 AO  -> PA6 (ADC1_IN6, analog input)
 *   LM393 DO  -> PB1 (digital input with pull-up, comparator output)
 *   LM393 VCC -> 3.3V, GND -> GND
 *
 * Most resistive modules output a high AO voltage when dry and a low AO
 * voltage when wet. Calibrate SOIL_RAW_DRY in air and SOIL_RAW_WET in
 * water (or saturated soil) with the 12-bit ADC readings, then rebuild.
 * If your module has the opposite polarity, swap the two constants.
 */
#define SOIL_AO_PORT        GPIOA
#define SOIL_AO_PIN         GPIO_Pin_6
#define SOIL_ADC_CHANNEL    ADC_Channel_6
#define SOIL_DO_PORT        GPIOB
#define SOIL_DO_PIN         GPIO_Pin_1
#define SOIL_RAW_DRY        2800U
#define SOIL_RAW_WET        1200U

static uint8_t s_soil_ready = 0U;

void Soil_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStructure;

  RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB, ENABLE);

  GPIO_InitStructure.GPIO_Pin = SOIL_AO_PIN;
  GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AIN;
  GPIO_Init(SOIL_AO_PORT, &GPIO_InitStructure);

  GPIO_InitStructure.GPIO_Pin = SOIL_DO_PIN;
  GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IPU;
  GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
  GPIO_Init(SOIL_DO_PORT, &GPIO_InitStructure);

  s_soil_ready = (ADC_IsReady() != 0U) ? 1U : 0U;
}

uint8_t Soil_Read(Soil_Data_TypeDef *data)
{
  uint16_t raw;
  uint32_t span;
  int32_t diff;
  int32_t pct;

  if((data == 0) || (s_soil_ready == 0U))
  {
    return SOIL_ERROR;
  }

  raw = ADC_ReadChannel(SOIL_ADC_CHANNEL);

  span = (uint32_t)(SOIL_RAW_DRY - SOIL_RAW_WET);
  if(span == 0U)
  {
    span = 1U;
  }

  /* Moisture rises as AO voltage (and raw ADC) falls. */
  diff = (int32_t)SOIL_RAW_DRY - (int32_t)raw;
  pct = (diff * 100) / (int32_t)span;
  if(pct < 0)
  {
    pct = 0;
  }
  else if(pct > 100)
  {
    pct = 100;
  }

  data->raw = raw;
  data->pct = (uint8_t)pct;
  data->do_level = (GPIO_ReadInputDataBit(SOIL_DO_PORT, SOIL_DO_PIN) != Bit_RESET) ? 1U : 0U;
  data->ok = 1U;
  return SOIL_SUCCESS;
}

void Soil_SendJson(const Soil_Data_TypeDef *data)
{
  if(data == 0)
  {
    return;
  }

  USART1_SendStr((uint8_t *)"{\"soil\":{\"raw\":");
  USART1_SendUint(data->raw);
  USART1_SendStr((uint8_t *)",\"pct\":");
  USART1_SendUint(data->pct);
  USART1_SendStr((uint8_t *)",\"do\":");
  USART1_SendUint(data->do_level);
  USART1_SendStr((uint8_t *)",\"ok\":");
  USART1_SendUint(data->ok);
  USART1_SendStr((uint8_t *)"}}\r\n");
}
