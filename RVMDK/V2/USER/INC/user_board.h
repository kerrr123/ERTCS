#ifndef __USER_BOARD_H
#define __USER_BOARD_H

#include "stm32f10x.h"

/* 板载输出：PB15 LED，PB14 风扇正转，PB13 风扇反转，PB12 蜂鸣器（低电平有效） */
void Board_Init(void);

void Board_SetLed(uint8_t on);
/* 0-停止，1-正转，2-反转 */
void Board_SetFan(uint8_t mode);
void Board_SetBuz(uint8_t on);

uint8_t Board_GetLed(void);
uint8_t Board_GetFan(void);
uint8_t Board_GetBuz(void);

#endif
