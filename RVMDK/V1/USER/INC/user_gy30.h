#ifndef __USER_GY30_H
#define __USER_GY30_H

#include "stm32f10x.h"

#define GY30_SUCCESS   1
#define GY30_ERROR     0

/* Configure I2C1 on PB6 (SCL) / PB7 (SDA) and start continuous measurement. */
uint8_t GY30_Init(void);

/* Read the latest BH1750 light value in lux. Returns GY30_SUCCESS or GY30_ERROR. */
uint8_t GY30_ReadLux(uint16_t *lux);

#endif
