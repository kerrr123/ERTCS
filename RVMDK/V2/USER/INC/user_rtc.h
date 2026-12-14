#ifndef __USER_RTC_H
#define __USER_RTC_H

#include "stm32f10x.h"

typedef struct
{
  uint16_t Year;
  uint8_t Month;
  uint8_t Day;
  uint8_t Hour;
  uint8_t Min;
  uint8_t Sec;
} RTC_T;

extern RTC_T g_tRTC;

//初始化RTC和秒中断，首次上电使用默认时间；返回TRUE表示成功
uint8_t RTC_Init(uint16_t year, uint8_t month, uint8_t day,
                 uint8_t hour, uint8_t min, uint8_t sec);

//首次上电使用编译时间(__DATE__/__TIME__)初始化RTC
uint8_t RTC_InitFromBuildTime(void);

//读取当前RTC时间到g_tRTC
void RTC_ReadClock(void);

//主循环查询：本秒是否发生了RTC秒中断
uint8_t RTC_TakeSecondEvent(void);

//通过串口1发送当前时间JSON
void RTC_SendTimeJson(void);

//发送启动诊断信息，并在RTC正常时立即上报一次时间
void RTC_SendBootInfo(uint8_t rtc_ok);

//获取RTC初始化阶段，用于启动诊断
uint8_t RTC_GetInitStage(void);

#endif
