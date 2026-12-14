#include "stm32f10x.h"
#include "stm32f10x_iwdg.h"
#include "user_iwdg.h"

/***************************************************************************
 * 描  述 : 初始化独立看门狗 IWDG
 *          超时时间 = 64 * 625 / 40000 ≈ 1s
 * 注  意 : IWDG 一旦启动就不能关闭，只能通过复位停止
 **************************************************************************/
void IWDG_Init(void)
{
  IWDG_WriteAccessCmd(IWDG_WriteAccess_Enable);   //解除 PR/RLR 写保护
  IWDG_SetPrescaler(IWDG_Prescaler_64);           //LSI 40kHz / 64
  IWDG_SetReload(625);                            //12位重装值
  IWDG_ReloadCounter();                           //先喂一次，保证从 625 开始
  IWDG_Enable();                                  //启动看门狗
}

/***************************************************************************
 * 描  述 : 喂狗，把计数器重新装载为 625
 **************************************************************************/
void IWDG_Feed(void)
{
  IWDG_ReloadCounter();
}
