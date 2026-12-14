#ifndef __USER_DISPLAY_H
#define __USER_DISPLAY_H

#include "stm32f10x.h"
#include "user_imu.h"

/* Initialize the 1.8 inch 128x160 TFT on the remapped software-SPI pins. */
void Display_Init(void);

/* Refresh the complete status page. Called once per second from main. */
void Display_Update(uint16_t mv, uint8_t temp, uint8_t humi, uint16_t lux,
                    uint8_t dht_ok, uint8_t gy30_ok,
                    const IMU_Data_TypeDef *imu);

#endif
