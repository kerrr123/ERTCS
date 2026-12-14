#ifndef __USER_SOIL_H
#define __USER_SOIL_H

#include "stm32f10x.h"

#define SOIL_SUCCESS   1
#define SOIL_ERROR     0

typedef struct
{
  uint16_t raw;        /* 12-bit ADC value from LM393 AO (PA6 / ADC1_IN6) */
  uint8_t pct;         /* 0..100 moisture percentage (calibrated) */
  uint8_t do_level;    /* LM393 DO logic level on PB1 (0/1) */
  uint8_t ok;          /* 1: this sample is valid */
} Soil_Data_TypeDef;

/* Configure PA6 (AIN) and PB1 (input) for the LM393 module. */
void Soil_Init(void);

/* Read the sensor. Returns SOIL_SUCCESS or SOIL_ERROR. */
uint8_t Soil_Read(Soil_Data_TypeDef *data);

/* Emit one JSON line: {"soil":{"raw":..,"pct":..,"do":..,"ok":..}} */
void Soil_SendJson(const Soil_Data_TypeDef *data);

#endif
