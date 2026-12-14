#include "stm32f10x.h"
#include "user_rtc.h"
#include "user_usart.h"
#include "delay.h"

RTC_T g_tRTC;

//RTC秒中断标志，中断里置位，主循环取走后清零
static volatile uint8_t s_rtc_second_flag = FALSE;

//RTC初始化阶段，用于启动诊断
static uint8_t s_rtc_init_stage = 0;

//平年每月天数表：1月到12月
static const uint8_t s_month_table[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};

#define RTC_BKP_DR          BKP_DR2
//ERTCS专用标志；改为新值可强制下次上电重新配置RTC
#define RTC_BKP_MAGIC       0x2018
#define RTC_DEFAULT_TIMEOUT 2000

/**************************************************************************************
 * 描  述 : 判断是否为闰年
 **************************************************************************************/
static uint8_t RTC_IsLeapYear(uint16_t year)
{
  return (((year % 4 == 0) && (year % 100 != 0)) || (year % 400 == 0)) ? TRUE : FALSE;
}

/**************************************************************************************
 * 描  述 : 带超时等待RTC寄存器同步完成
 **************************************************************************************/
static uint8_t RTC_WaitSynchro(uint16_t timeout_ms)
{
  while(timeout_ms > 0)
  {
    if((RTC->CRL & RTC_CRL_RSF) != 0)
    {
      return TRUE;
    }
    sw_delay_ms(1);
    timeout_ms--;
  }

  return FALSE;
}

/**************************************************************************************
 * 描  述 : 带超时等待最近一次RTC写操作完成
 **************************************************************************************/
static uint8_t RTC_WaitLastTask(uint16_t timeout_ms)
{
  while(timeout_ms > 0)
  {
    if((RTC->CRL & RTC_CRL_RTOFF) != 0)
    {
      return TRUE;
    }
    sw_delay_ms(1);
    timeout_ms--;
  }

  return FALSE;
}

/**************************************************************************************
 * 描  述 : 把1970-01-01起的秒数转换为年月日
 **************************************************************************************/
static void RTC_SecondsToDate(uint32_t days, RTC_T *rtc)
{
  uint16_t year = 1970;
  uint8_t month = 1;
  uint8_t max_day;

  //先减整年
  while(days >= 365)
  {
    uint16_t days_in_year = RTC_IsLeapYear(year) ? 366 : 365;
    if(days < days_in_year)
    {
      break;
    }
    days -= days_in_year;
    year++;
  }

  //再减整月
  while(month <= 12)
  {
    max_day = s_month_table[month - 1];
    if((month == 2) && RTC_IsLeapYear(year))
    {
      max_day = 29;
    }

    if(days < max_day)
    {
      break;
    }

    days -= max_day;
    month++;
  }

  rtc->Year = year;
  rtc->Month = month;
  rtc->Day = (uint8_t)(days + 1);
}

/**************************************************************************************
 * 描  述 : 设置RTC时间
 * 入  参 : 年、月、日、时、分、秒
 * 返回值 : ENABLE - 成功；DISABLE - 时间参数非法
 **************************************************************************************/
FunctionalState RTC_WriteClock(uint16_t year, uint8_t month, uint8_t day,
                               uint8_t hour, uint8_t min, uint8_t sec)
{
  uint32_t seccount = 0;
  uint16_t y;
  uint8_t m;
  uint8_t max_day;

  if((year < 1970) || (year > 2099))
  {
    return DISABLE;
  }
  if((month < 1) || (month > 12))
  {
    return DISABLE;
  }

  max_day = s_month_table[month - 1];
  if((month == 2) && RTC_IsLeapYear(year))
  {
    max_day = 29;
  }
  if((day < 1) || (day > max_day) || (hour > 23) || (min > 59) || (sec > 59))
  {
    return DISABLE;
  }

  //累加已经过去的整年秒数
  for(y = 1970; y < year; y++)
  {
    seccount += RTC_IsLeapYear(y) ? 31622400UL : 31536000UL;
  }

  //累加已经过去的整月秒数
  for(m = 0; m < (uint8_t)(month - 1); m++)
  {
    seccount += (uint32_t)s_month_table[m] * 86400UL;
    if((m == 1) && RTC_IsLeapYear(year))
    {
      seccount += 86400UL;
    }
  }

  seccount += (uint32_t)(day - 1) * 86400UL;
  seccount += (uint32_t)hour * 3600UL;
  seccount += (uint32_t)min * 60UL;
  seccount += sec;

  s_rtc_init_stage = 8;
  PWR_BackupAccessCmd(ENABLE);
  if(RTC_WaitLastTask(200) == FALSE)
  {
    return DISABLE;
  }
  RTC_SetCounter(seccount);
  if(RTC_WaitLastTask(200) == FALSE)
  {
    return DISABLE;
  }

  return ENABLE;
}

/**************************************************************************************
 * 描  述 : 读取当前RTC时间到g_tRTC
 **************************************************************************************/
void RTC_ReadClock(void)
{
  uint32_t timecnt;
  uint32_t days;
  uint32_t rem;

  timecnt = RTC_GetCounter();
  days = timecnt / 86400UL;
  rem = timecnt % 86400UL;

  RTC_SecondsToDate(days, &g_tRTC);

  g_tRTC.Hour = (uint8_t)(rem / 3600UL);
  g_tRTC.Min = (uint8_t)((rem % 3600UL) / 60UL);
  g_tRTC.Sec = (uint8_t)(rem % 60UL);
}

/**************************************************************************************
 * 描  述 : 初始化RTC、秒中断和NVIC
 *          RTC使用LSE 32.768kHz，预分频32767，得到1Hz秒中断
 * 返回值 : TRUE - 成功；FALSE - LSE起振失败或时间参数错误
 **************************************************************************************/
uint8_t RTC_Init(uint16_t year, uint8_t month, uint8_t day,
                 uint8_t hour, uint8_t min, uint8_t sec)
{
  NVIC_InitTypeDef NVIC_InitStructure;
  uint32_t wait;
  uint8_t use_lsi = FALSE;

  s_rtc_init_stage = 1;
  RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR | RCC_APB1Periph_BKP, ENABLE);
  PWR_BackupAccessCmd(ENABLE);

  if(BKP_ReadBackupRegister(RTC_BKP_DR) != RTC_BKP_MAGIC)
  {
    //首次上电：后备域没有有效时间，重新配置RTC
    BKP_DeInit();
    PWR_BackupAccessCmd(ENABLE);
    s_rtc_init_stage = 2;

    RCC_LSEConfig(RCC_LSE_ON);
    for(wait = 0; wait < RTC_DEFAULT_TIMEOUT; wait++)
    {
      if(RCC_GetFlagStatus(RCC_FLAG_LSERDY) != RESET)
      {
        break;
      }
      sw_delay_ms(1);
    }

    if(RCC_GetFlagStatus(RCC_FLAG_LSERDY) != RESET)
    {
      //优先使用LSE，精度高
      RCC_RTCCLKConfig(RCC_RTCCLKSource_LSE);
    }
    else
    {
      //LSE未起振时回退到LSI，保证RTC仍能走时（精度较差）
      RCC_LSEConfig(RCC_LSE_OFF);
      RCC_LSICmd(ENABLE);
      for(wait = 0; wait < 100; wait++)
      {
        if(RCC_GetFlagStatus(RCC_FLAG_LSIRDY) != RESET)
        {
          break;
        }
        sw_delay_ms(1);
      }

      if(RCC_GetFlagStatus(RCC_FLAG_LSIRDY) == RESET)
      {
        return FALSE;
      }

      RCC_RTCCLKConfig(RCC_RTCCLKSource_LSI);
      use_lsi = TRUE;
    }

    s_rtc_init_stage = 3;
    RCC_RTCCLKCmd(ENABLE);
    s_rtc_init_stage = 4;
    if(RTC_WaitSynchro(500) == FALSE)
    {
      s_rtc_init_stage = 40;
      return FALSE;
    }
    s_rtc_init_stage = 5;
    if(RTC_WaitLastTask(200) == FALSE)
    {
      s_rtc_init_stage = 41;
      return FALSE;
    }

    //LSE为32.768kHz，LSI约40kHz，两者分频值不同
    if(use_lsi == FALSE)
    {
      RTC_SetPrescaler(32767);
    }
    else
    {
      RTC_SetPrescaler(39999);
    }
    s_rtc_init_stage = 6;
    if(RTC_WaitLastTask(200) == FALSE)
    {
      s_rtc_init_stage = 42;
      return FALSE;
    }

    s_rtc_init_stage = 7;
    if(RTC_WriteClock(year, month, day, hour, min, sec) != ENABLE)
    {
      return FALSE;
    }

    BKP_WriteBackupRegister(RTC_BKP_DR, RTC_BKP_MAGIC);
    s_rtc_init_stage = 9;
  }
  else
  {
    //后备域有时间：保留原时间，只重新使能时钟和中断
    //如果之前回退到LSI，掉电后LSI使能位会丢失，这里重新打开
    RCC_LSICmd(ENABLE);
    for(wait = 0; wait < 100; wait++)
    {
      if(RCC_GetFlagStatus(RCC_FLAG_LSIRDY) != RESET)
      {
        break;
      }
      sw_delay_ms(1);
    }

    s_rtc_init_stage = 20;
    RCC_RTCCLKCmd(ENABLE);
    s_rtc_init_stage = 21;
    if(RTC_WaitSynchro(500) == FALSE)
    {
      s_rtc_init_stage = 43;
      return FALSE;
    }
    s_rtc_init_stage = 22;
    if(RTC_WaitLastTask(200) == FALSE)
    {
      s_rtc_init_stage = 44;
      return FALSE;
    }
  }

  //每次复位都要重新打开RTC秒中断和NVIC通道
  PWR_BackupAccessCmd(ENABLE);
  RTC_ITConfig(RTC_IT_SEC, ENABLE);
  s_rtc_init_stage = 10;
  if(RTC_WaitLastTask(200) == FALSE)
  {
    s_rtc_init_stage = 45;
    return FALSE;
  }

  NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);
  NVIC_InitStructure.NVIC_IRQChannel = RTC_IRQn;
  NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 1;
  NVIC_InitStructure.NVIC_IRQChannelSubPriority = 2;
  NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
  NVIC_Init(&NVIC_InitStructure);

  s_rtc_init_stage = 11;
  return TRUE;
}

/**************************************************************************************
 * 描  述 : 把__DATE__中的英文月份转换为数字
 **************************************************************************************/
static uint8_t RTC_MonthFromName(const char *name)
{
  static const char month_names[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  uint8_t i;

  for(i = 0; i < 12; i++)
  {
    if((name[0] == month_names[i * 3]) &&
       (name[1] == month_names[i * 3 + 1]) &&
       (name[2] == month_names[i * 3 + 2]))
    {
      return (uint8_t)(i + 1);
    }
  }

  return 1;
}

/**************************************************************************************
 * 描  述 : 使用编译时间初始化RTC
 *          __DATE__ 格式如 "Oct 26 2026"，__TIME__ 格式如 "12:34:56"
 **************************************************************************************/
uint8_t RTC_InitFromBuildTime(void)
{
  const char *date = __DATE__;
  const char *time = __TIME__;
  uint16_t year;
  uint8_t month;
  uint8_t day;
  uint8_t hour;
  uint8_t min;
  uint8_t sec;

  month = RTC_MonthFromName(date);
  day = (uint8_t)((((date[4] == ' ') ? 0 : (date[4] - '0')) * 10) + (date[5] - '0'));
  year = (uint16_t)((date[7] - '0') * 1000 + (date[8] - '0') * 100 +
                    (date[9] - '0') * 10 + (date[10] - '0'));
  hour = (uint8_t)((time[0] - '0') * 10 + (time[1] - '0'));
  min = (uint8_t)((time[3] - '0') * 10 + (time[4] - '0'));
  sec = (uint8_t)((time[6] - '0') * 10 + (time[7] - '0'));

  if(RTC_Init(year, month, day, hour, min, sec) == TRUE)
  {
    return TRUE;
  }

  //编译时间解析异常时使用固定时间兜底
  return RTC_Init(2026, 10, 26, 0, 0, 0);
}

/**************************************************************************************
 * 描  述 : 获取RTC初始化阶段，用于启动诊断
 **************************************************************************************/
uint8_t RTC_GetInitStage(void)
{
  return s_rtc_init_stage;
}

/**************************************************************************************
 * 描  述 : 主循环查询本秒是否发生了RTC秒中断
 * 返回值 : TRUE - 有新的一秒；FALSE - 没有
 **************************************************************************************/
uint8_t RTC_TakeSecondEvent(void)
{
  uint8_t flag;

  __disable_irq();
  flag = s_rtc_second_flag;
  s_rtc_second_flag = FALSE;
  __enable_irq();

  return flag;
}

/**************************************************************************************
 * 描  述 : 通过串口1发送RTC时间JSON
 *          注意：JSON数字不能有前导零，所以月/日/时/分/秒按普通整数发送
 **************************************************************************************/
void RTC_SendTimeJson(void)
{
  USART1_SendStr((uint8_t *)"{\"rtc\":{\"yea\":");
  USART1_SendUint(g_tRTC.Year);
  USART1_SendStr((uint8_t *)",\"mon\":");
  USART1_SendUint(g_tRTC.Month);
  USART1_SendStr((uint8_t *)",\"day\":");
  USART1_SendUint(g_tRTC.Day);
  USART1_SendStr((uint8_t *)",\"hou\":");
  USART1_SendUint(g_tRTC.Hour);
  USART1_SendStr((uint8_t *)",\"min\":");
  USART1_SendUint(g_tRTC.Min);
  USART1_SendStr((uint8_t *)",\"sec\":");
  USART1_SendUint(g_tRTC.Sec);
  USART1_SendStr((uint8_t *)"}}\r\n");
}

/**************************************************************************************
 * 描  述 : 发送启动诊断信息，并在RTC正常时立即上报一次时间
 **************************************************************************************/
void RTC_SendBootInfo(uint8_t rtc_ok)
{
  uint8_t stage = RTC_GetInitStage();

  USART1_SendStr((uint8_t *)"{\"boot\":{\"version\":\"ERTCS-V3-MQTT\",\"rtc_ok\":");
  USART1_SendByte(rtc_ok ? '1' : '0');
  USART1_SendStr((uint8_t *)",\"lse\":");
  USART1_SendByte((RCC_GetFlagStatus(RCC_FLAG_LSERDY) != RESET) ? '1' : '0');
  USART1_SendStr((uint8_t *)",\"secie\":");
  USART1_SendByte((RTC->CRH & RTC_CRH_SECIE) ? '1' : '0');
  USART1_SendStr((uint8_t *)",\"nvic\":");
  USART1_SendByte((NVIC->ISER[0] & (1UL << (uint8_t)RTC_IRQn)) ? '1' : '0');
  USART1_SendStr((uint8_t *)",\"stage\":\"");
  USART1_SendByte((uint8_t)('0' + (stage / 10)));
  USART1_SendByte((uint8_t)('0' + (stage % 10)));
  USART1_SendStr((uint8_t *)"\"}}\r\n");

  if(rtc_ok == TRUE)
  {
    RTC_ReadClock();
    RTC_SendTimeJson();
  }
}

/**************************************************************************************
 * 描  述 : RTC全局中断服务函数
 *          只置位秒事件标志，真正的串口发送放在主循环
 **************************************************************************************/
void RTC_IRQHandler(void)
{
  if(RTC_GetITStatus(RTC_IT_SEC) != RESET)
  {
    s_rtc_second_flag = TRUE;
    RTC_ClearITPendingBit(RTC_IT_SEC);
  }
}
