#ifndef __USER_IWDG_H
#define __USER_IWDG_H

#include "stm32f10x.h"

/* IWDG 超时时间：约 1s（LSI ≈ 40kHz，预分频 64，重装值 625） */
void IWDG_Init(void);

/* 喂狗：主循环正常运行时周期性调用 */
void IWDG_Feed(void);

#endif
