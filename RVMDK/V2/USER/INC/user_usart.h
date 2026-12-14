#ifndef __USER_USART_H
#define __USER_USART_H

#include "stm32f10x.h"

#define	FALSE					0
#define	TRUE					1

//串口1接收一帧命令的最大长度（含结尾的'\0'）
#define USART1_RX_BUF_SIZE		64

void USART1_Init(void);
void USART1_SendByte(uint8_t byte);
void USART1_SendStr(uint8_t *str);
void USART1_SendUint(uint32_t value);

/* Local-only debug output: never mirrored to ESP8266. */
void USART1_SendDebugByte(uint8_t byte);
void USART1_SendDebugStr(const char *str);
void USART1_SendDebugUint(uint32_t value);

/* Local USART1 switches: JS0/JS1 = JSON print, AT0/AT1 = AT log. */
void USART1_SetJsonPrint(uint8_t enable);
uint8_t USART1_GetJsonPrint(void);
uint8_t USART1_HandleLocalCommand(const uint8_t *cmd);

uint8_t USART1_GetCommand(uint8_t *buf, uint16_t size);

#endif
