#ifndef __USER_DHT11_H
#define __USER_DHT11_H

#include "stm32f10x.h"

#define DHT11_SUCCESS   1
#define DHT11_ERROR     0

typedef struct
{
  uint8_t humi_int;       /* humidity integer part */
  uint8_t humi_deci;      /* humidity decimal part */
  uint8_t temp_int;       /* temperature integer part */
  uint8_t temp_deci;      /* temperature decimal part */
  uint8_t check_sum;      /* checksum */
} DHT11_Data_TypeDef;

/* Configure PB3 as the DHT11 one-wire data pin. */
void DHT11_Init(void);

/* Read one complete DHT11 frame. Returns DHT11_SUCCESS or DHT11_ERROR. */
uint8_t DHT11_Read(DHT11_Data_TypeDef *data);

#endif
