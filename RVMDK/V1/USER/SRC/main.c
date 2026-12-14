/****************************************Copyright (c)******************************************
**                                     艾克姆科技(IKMSIK)   
**                                 淘宝店铺: acmemcu.taobao.com
**                                 技术论坛: 930ebbs.com
**
**--------------File Info-----------------------------------------------------------------------
** File name:		 main.c
** Last modified Date:          
** Last Version:		   
** Descriptions:		   			
**----------------------------------------------------------------------------------------------
** Created by:			FiYu
** Created date:		2019-1-20
** Version:			    1.0
** Descriptions:		串口JSON控制外设、RTC时间上报、ADC电压、DHT11温湿度、GY-30光照、IWDG看门狗
**--------------------------------------------------------------------------------------------*/
#include "stm32f10x.h"
#include "user_usart.h"
#include "user_board.h"
#include "user_json.h"
#include "user_iwdg.h"
#include "user_rtc.h"
#include "user_adc.h"
#include "user_dht11.h"
#include "user_gy30.h"

/***************************************************************************
 * 描  述 : 主函数
 * 参  数 : 无
 * 返回值 : 无
 **************************************************************************/
int main(void)
{
  uint8_t command[USART1_RX_BUF_SIZE];
  uint8_t rtc_ok;
  uint8_t adc_ok;
  uint8_t dht_ok;
  uint8_t gy30_ok;
  uint16_t gy30_lux = 0;
  uint16_t gy30_new = 0;
  DHT11_Data_TypeDef dht_data = {0, 0, 0, 0, 0};
  DHT11_Data_TypeDef dht_new;

  //初始化PB15/PB14/PB13/PB12输出
  Board_Init();

  //初始化USART1并配置USART1中断优先级
  USART1_Init();

  //初始化PB3为DHT11单总线数据脚（会关闭JTAG，保留SWD）
  DHT11_Init();

  //初始化PB6/PB7为I2C1，启动GY-30连续光照测量
  gy30_ok = GY30_Init();

  //初始化ADC1，PB0为模拟输入（ADC1通道8），并启动连续转换
  adc_ok = ADC1_Init();
  if(adc_ok == TRUE)
  {
    StartADC();
  }

  //初始化RTC并开启秒中断；首次配置时间设为2018-01-01 00:00:00
  //RTC初始化会等待LSE起振，因此放在IWDG启动之前，避免初始化时间超过看门狗超时
  rtc_ok = RTC_Init(2018, 1, 1, 0, 0, 0);

  //发送启动诊断，并在RTC正常时立即上报一次时间
  RTC_SendBootInfo(rtc_ok);

  //启动独立看门狗，超时约1s
  IWDG_Init();

  //主循环
  while(1)
  {
    IWDG_Feed();   //主循环正常运行时喂狗，程序卡死则1s后自动复位

    //RTC中断每秒置位一次，这里在主循环发送时间JSON，避免在中断里做阻塞发送
    if(RTC_TakeSecondEvent() == TRUE)
    {
      RTC_ReadClock();
      RTC_SendTimeJson();

      //读取PB3上的DHT11，读取失败时保留上一次的有效温湿度
      dht_ok = DHT11_ERROR;
      ADC_SetEocInterrupt(0);
      if(DHT11_Read(&dht_new) == DHT11_SUCCESS)
      {
        dht_data = dht_new;
        dht_ok = DHT11_SUCCESS;
      }
      ADC_SetEocInterrupt(1);

      //读取PB6/PB7上的GY-30光照，读取失败时保留上一次有效值
      gy30_ok = GY30_ReadLux(&gy30_new);
      if(gy30_ok == GY30_SUCCESS)
      {
        gy30_lux = gy30_new;
      }

      if(adc_ok == TRUE)
      {
        ADC_SendEnvJson(dht_ok, dht_data.temp_int, dht_data.humi_int, gy30_ok, gy30_lux);
      }
    }

    //USART1中断只负责逐字节接收并在收完一帧后置位 CmdReady；
    //这里是非阻塞查询：没有完整命令时 USART1_GetCommand 立即返回 FALSE，不会卡住主循环。
    if(USART1_GetCommand(command, (uint16_t)sizeof(command)) == TRUE)
    {
      Json_CommandProcess(command);
    }
  }
}
/********************************************END FILE********************/


