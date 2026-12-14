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
** Version:			    2.0
** Descriptions:		V2：USART1本地JSON + USART2 ESP8266远程TCP + TFT状态屏，RTC/ADC/DHT11/GY-30/IWDG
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
#include "user_imu.h"
#include "user_esp8266.h"
#include "user_display.h"
#include "user_pwr.h"

/* 睡眠功能说明：STOP 模式下 IWDG 仍由 LSI 计数，睡眠超过约 1s 会被看门狗复位，
   所以启用 PA1 睡眠按键时必须关闭 IWDG。需要看门狗复位的场合把它改回 1。 */
#define APP_ENABLE_IWDG   0

/***************************************************************************
 * 描  述 : 主函数
 * 参  数 : 无
 * 返回值 : 无
 **************************************************************************/
int main(void)
{
  uint8_t command[USART1_RX_BUF_SIZE];
  uint8_t esp_command[64];
  uint8_t rtc_ok;
  uint8_t adc_ok;
  uint8_t dht_ok = DHT11_ERROR;
  uint8_t gy30_ok = GY30_ERROR;
  uint8_t esp_ok;
  uint8_t esp_retry;
  uint16_t gy30_lux = 0;
  uint16_t gy30_new = 0;
  DHT11_Data_TypeDef dht_data = {0, 0, 0, 0, 0};
  DHT11_Data_TypeDef dht_new;
  IMU_Data_TypeDef imu_data;

  //初始化PB15/PB14/PB13/PB12输出
  Board_Init();

  //初始化USART1并配置USART1中断优先级
  USART1_Init();

  //初始化TFT状态屏（PB5/PB8/PB9/PB10/PB11）
  Display_Init();

  //初始化PB3为DHT11单总线数据脚（会关闭JTAG，保留SWD）
  DHT11_Init();

  //初始化PB6/PB7为I2C1，启动GY-30连续光照测量
  gy30_ok = GY30_Init();

  //Initialize IMU on software I2C PA4/PA5 (0x23; separate bus from GY-30)
  IMU_Init();
  IMU_GetData(&imu_data);

  //初始化ADC1，PB0为模拟输入（ADC1通道8），并启动连续转换
  adc_ok = ADC1_Init();
  if(adc_ok == TRUE)
  {
    StartADC();
  }

  //初始化RTC并开启秒中断；首次配置时间设为2018-01-01 00:00:00
  //RTC初始化会等待LSE起振，因此放在IWDG启动之前，避免初始化时间超过看门狗超时
  rtc_ok = RTC_Init(2018, 1, 1, 0, 0, 0);

  //先发送本地启动诊断，保证USART1本地调试口立即有输出
  RTC_SendBootInfo(rtc_ok);
  Display_Update(ADC_ReadVoltageMv(), 0, 0, 0, 0, 0, &imu_data);

  //初始化USART2(PA2/PA3, 115200)上的ESP8266，连接远程TCP服务器
  //ESP模块的EN/RST直接接高电平，不使用PB6/PB7控制，避免与GY-30冲突
  esp_ok = ESP8266_Init();
  esp_retry = (esp_ok == ESP8266_SUCCESS) ? 5 : 1;

  //初始化PA1睡眠按键（下拉输入，按键另一端接3.3V，按下为高电平）
  PWR_KeyInit();

#if APP_ENABLE_IWDG
  //启动独立看门狗，超时约1s
  IWDG_Init();
#endif

  //主循环
  while(1)
  {
    IWDG_Feed();   //主循环正常运行时喂狗，程序卡死则1s后自动复位

    //处理ESP8266回传的AT响应和+IPD远程命令
    ESP8266_Poll();

    //每200ms读取一次IMU，并通过USART1/TCP上报
    IMU_Poll();

    //PA1睡眠按键：按下 -> 等松手 -> 进入STOP；再按一次唤醒
    if(PWR_KeyPressed() == 1U)
    {
      PWR_WaitKeyRelease();      //等这次按下松开，避免长按误触发
      ESP8266_Poll();            //把睡眠前残留的AT/数据收干净
      PWR_EnterStop();           //进入STOP，PA1上升沿唤醒；返回时已恢复72MHz
      PWR_WaitKeyRelease();      //等唤醒的这次按键松开，避免马上又睡
    }

    //RTC中断每秒置位一次，这里在主循环发送时间JSON，避免在中断里做阻塞发送
    if(RTC_TakeSecondEvent() == TRUE)
    {
      //掉线后每5秒尝试一次重连
      if(ESP8266_IsConnected() == 0U)
      {
        if(esp_retry > 0U)
        {
          esp_retry--;
        }
        if(esp_retry == 0U)
        {
          ESP8266_EnsureConnected();
          esp_retry = 5;
        }
      }
      else
      {
        esp_retry = 5;
      }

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

      //先刷新本地TFT状态页，再发送遥测
      IMU_GetData(&imu_data);
      Display_Update(ADC_ReadVoltageMv(), dht_data.temp_int, dht_data.humi_int,
                     gy30_lux, dht_ok, gy30_ok, &imu_data);

      if(adc_ok == TRUE)
      {
        ADC_SendEnvJson(dht_ok, dht_data.temp_int, dht_data.humi_int, gy30_ok, gy30_lux);
      }
    }

    //USART1中断只负责逐字节接收并在收完一帧后置位 CmdReady；
    //这里是非阻塞查询：没有完整命令时 USART1_GetCommand 立即返回 FALSE，不会卡住主循环。
    if(USART1_GetCommand(command, (uint16_t)sizeof(command)) == TRUE)
    {
      if(USART1_HandleLocalCommand(command) != TRUE)
      {
        Json_CommandProcess(command);
        IMU_GetData(&imu_data);
        Display_Update(ADC_ReadVoltageMv(), dht_data.temp_int, dht_data.humi_int,
                       gy30_lux, dht_ok, gy30_ok, &imu_data);
      }
    }

    //处理ESP8266 TCP服务器下发的JSON命令
    if(ESP8266_GetCommand(esp_command, (uint16_t)sizeof(esp_command)) != 0U)
    {
      Json_CommandProcess(esp_command);
      IMU_GetData(&imu_data);
      Display_Update(ADC_ReadVoltageMv(), dht_data.temp_int, dht_data.humi_int,
                     gy30_lux, dht_ok, gy30_ok, &imu_data);
    }
  }
}
/********************************************END FILE********************/


