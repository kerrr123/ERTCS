#include "stm32f10x.h"
#include "user_adc.h"
#include "user_usart.h"
#include "delay.h"

#define ADC_NUMSAMP     640
#define ADC_NUMHEAD     40
#define ADC_REF_MV      3300

//ADC连续转换结果缓冲区
static volatile uint16_t s_adc_buf[ADC_NUMSAMP];
static volatile uint16_t s_adc_count = 0;
static uint8_t s_adc_ready = FALSE;

/**************************************************************************************
 * 描  述 : 带超时等待ADC复位校准完成
 **************************************************************************************/
static uint8_t ADC_WaitResetCalibration(uint16_t timeout_ms)
{
  while(timeout_ms > 0)
  {
    if(ADC_GetResetCalibrationStatus(ADC1) == RESET)
    {
      return TRUE;
    }
    sw_delay_ms(1);
    timeout_ms--;
  }

  return FALSE;
}

/**************************************************************************************
 * 描  述 : 带超时等待ADC校准完成
 **************************************************************************************/
static uint8_t ADC_WaitCalibration(uint16_t timeout_ms)
{
  while(timeout_ms > 0)
  {
    if(ADC_GetCalibrationStatus(ADC1) == RESET)
    {
      return TRUE;
    }
    sw_delay_ms(1);
    timeout_ms--;
  }

  return FALSE;
}

/**************************************************************************************
 * 描  述 : 初始化ADC1，PB0为模拟输入（ADC1通道8）
 **************************************************************************************/
uint8_t ADC1_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStructure;
  ADC_InitTypeDef ADC_InitStructure;
  NVIC_InitTypeDef NVIC_InitStructure;

  s_adc_ready = FALSE;
  RCC_APB2PeriphClockCmd(RCC_APB2Periph_ADC1 | RCC_APB2Periph_GPIOB, ENABLE);
  RCC_ADCCLKConfig(RCC_PCLK2_Div6);                    //ADCCLK = 72MHz / 6 = 12MHz

  //PB0配置为模拟输入
  GPIO_InitStructure.GPIO_Pin = GPIO_Pin_0;
  GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AIN;
  GPIO_Init(GPIOB, &GPIO_InitStructure);

  ADC_DeInit(ADC1);
  ADC_InitStructure.ADC_Mode = ADC_Mode_Independent;
  ADC_InitStructure.ADC_ScanConvMode = DISABLE;
  ADC_InitStructure.ADC_ContinuousConvMode = ENABLE;   //连续转换
  ADC_InitStructure.ADC_ExternalTrigConv = ADC_ExternalTrigConv_None;
  ADC_InitStructure.ADC_DataAlign = ADC_DataAlign_Right;
  ADC_InitStructure.ADC_NbrOfChannel = 1;
  ADC_Init(ADC1, &ADC_InitStructure);

  ADC_DMACmd(ADC1, DISABLE);
  ADC_ITConfig(ADC1, ADC_IT_EOC, ENABLE);
  ADC_Cmd(ADC1, ENABLE);

  //ADC校准，带超时保护
  ADC_ResetCalibration(ADC1);
  if(ADC_WaitResetCalibration(100) == FALSE)
  {
    ADC_Cmd(ADC1, DISABLE);
    return FALSE;
  }

  ADC_StartCalibration(ADC1);
  if(ADC_WaitCalibration(100) == FALSE)
  {
    ADC_Cmd(ADC1, DISABLE);
    return FALSE;
  }

  NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);
  NVIC_InitStructure.NVIC_IRQChannel = ADC1_2_IRQn;
  NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 2;
  NVIC_InitStructure.NVIC_IRQChannelSubPriority = 3;
  NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
  NVIC_Init(&NVIC_InitStructure);

  s_adc_ready = TRUE;
  return TRUE;
}

/**************************************************************************************
 * 描  述 : ADC是否初始化成功
 **************************************************************************************/
uint8_t ADC_IsReady(void)
{
  return s_adc_ready;
}

/**************************************************************************************
 * 描  述 : 启动ADC1连续转换
 **************************************************************************************/
void StartADC(void)
{
  //通道8对应PB0
  ADC_RegularChannelConfig(ADC1, ADC_Channel_8, 1, ADC_SampleTime_239Cycles5);
  ADC_ITConfig(ADC1, ADC_IT_EOC, ENABLE);
  ADC_Cmd(ADC1, ENABLE);
  sw_delay_ms(1);
  ADC_SoftwareStartConvCmd(ADC1, ENABLE);
}

/**************************************************************************************
 * 描  述 : 停止ADC1
 **************************************************************************************/
void StopADC(void)
{
  ADC_ITConfig(ADC1, ADC_IT_EOC, DISABLE);
  ADC_Cmd(ADC1, DISABLE);
}

/**************************************************************************************
 * 描  述 : 读取PB0电压，单位mV
 *          去掉前后各ADC_NUMHEAD个样本后取平均
 **************************************************************************************/
uint16_t ADC_ReadVoltageMv(void)
{
  uint32_t sum = 0;
  uint32_t avg;
  uint16_t i;

  if(s_adc_ready == FALSE)
  {
    return 0;
  }

  __disable_irq();
  for(i = ADC_NUMHEAD; i < (ADC_NUMSAMP - ADC_NUMHEAD); i++)
  {
    sum += s_adc_buf[i];
  }
  __enable_irq();

  avg = sum / (ADC_NUMSAMP - 2 * ADC_NUMHEAD);
  return (uint16_t)((avg * ADC_REF_MV) / 4096UL);
}

/**************************************************************************************
 * 描  述 : ADC1中断服务函数，连续转换结果写入缓冲区
 **************************************************************************************/
void ADC1_2_IRQHandler(void)
{
  if(ADC_GetITStatus(ADC1, ADC_IT_EOC) == SET)
  {
    s_adc_buf[s_adc_count] = (uint16_t)ADC_GetConversionValue(ADC1);
    s_adc_count++;
    if(s_adc_count >= ADC_NUMSAMP)
    {
      s_adc_count = 0;
    }
    ADC_ClearITPendingBit(ADC1, ADC_IT_EOC);
  }
}

/**************************************************************************************
 * 描  述 : 使能/关闭ADC的EOC中断
 *          读取DHT11期间临时关闭，避免ADC高频中断拉长单总线时序
 **************************************************************************************/
void ADC_SetEocInterrupt(uint8_t enable)
{
  if(s_adc_ready == FALSE)
  {
    return;
  }

  ADC_ITConfig(ADC1, ADC_IT_EOC, (enable != 0) ? ENABLE : DISABLE);
}

/**************************************************************************************
 * 描  述 : 通过串口1发送电压、温湿度、光照合并JSON
 *          格式：{"adc":{"mv":1234,"temp":25,"humi":60,"dht":1,"lux":123,"gy30":1}}
 *          dht=1表示本次DHT11读取成功，gy30=1表示本次GY-30读取成功
 **************************************************************************************/
void ADC_SendEnvJson(uint8_t dht_ok, uint8_t temp, uint8_t humi, uint8_t gy30_ok, uint16_t lux)
{
  USART1_SendStr((uint8_t *)"{\"adc\":{\"mv\":");
  USART1_SendUint(ADC_ReadVoltageMv());
  USART1_SendStr((uint8_t *)",\"temp\":");
  USART1_SendUint(temp);
  USART1_SendStr((uint8_t *)",\"humi\":");
  USART1_SendUint(humi);
  USART1_SendStr((uint8_t *)",\"dht\":");
  USART1_SendUint((dht_ok != 0) ? 1 : 0);
  USART1_SendStr((uint8_t *)",\"lux\":");
  USART1_SendUint(lux);
  USART1_SendStr((uint8_t *)",\"gy30\":");
  USART1_SendUint((gy30_ok != 0) ? 1 : 0);
  USART1_SendStr((uint8_t *)"}}\r\n");
}


/**************************************************************************************
 * 描  述 : 按需读取一个ADC1通道（临时切换通道，读完后恢复PB0连续采样）
 *          供V3土壤湿度传感器PA6/ADC1_IN6使用；读取期间暂停EOC中断，
 *          避免通道切换的数据混入PB0连续采样缓冲区
 **************************************************************************************/
uint16_t ADC_ReadChannel(uint8_t channel)
{
  uint32_t sum = 0;
  uint32_t timeout;
  uint8_t i;

  if(s_adc_ready == FALSE)
  {
    return 0;
  }

  ADC_ITConfig(ADC1, ADC_IT_EOC, DISABLE);
  ADC_Cmd(ADC1, DISABLE);
  ADC_RegularChannelConfig(ADC1, channel, 1, ADC_SampleTime_239Cycles5);
  ADC_Cmd(ADC1, ENABLE);
  sw_delay_ms(1);

  for(i = 0U; i < 8U; i++)
  {
    ADC_ClearFlag(ADC1, ADC_FLAG_EOC);
    ADC_SoftwareStartConvCmd(ADC1, ENABLE);
    timeout = 100000U;
    while((ADC_GetFlagStatus(ADC1, ADC_FLAG_EOC) == RESET) && (timeout > 0U))
    {
      timeout--;
    }
    if(timeout == 0U)
    {
      break;
    }
    sum += ADC_GetConversionValue(ADC1);
  }

  ADC_Cmd(ADC1, DISABLE);
  ADC_RegularChannelConfig(ADC1, ADC_Channel_8, 1, ADC_SampleTime_239Cycles5);
  ADC_Cmd(ADC1, ENABLE);
  sw_delay_ms(1);
  ADC_ITConfig(ADC1, ADC_IT_EOC, ENABLE);
  ADC_SoftwareStartConvCmd(ADC1, ENABLE);

  return (uint16_t)(sum / 8UL);
}
