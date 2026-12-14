#ifndef __USER_ESP8266_H
#define __USER_ESP8266_H

#include "stm32f10x.h"

#define ESP8266_SUCCESS   1
#define ESP8266_ERROR     0

/* 1: mirror ESP8266 AT TX/RX logs to local USART1; 0: disable. */
#define ESP_LOG_TO_USART1 1

/* Initialize USART2 (PA2/PA3, 115200 8N1) and connect to the remote TCP server. */
uint8_t ESP8266_Init(void);

/* Process USART2 receive data and AT/+IPD responses. Call in the main loop. */
void ESP8266_Poll(void);

/* Get one JSON command received from the TCP server. */
uint8_t ESP8266_GetCommand(uint8_t *buf, uint16_t size);

/* TCP/WiFi connection state. */
uint8_t ESP8266_IsConnected(void);
uint8_t ESP8266_IsWifiConnected(void);

/* Reconnect WiFi/TCP when the link is lost. */
void ESP8266_EnsureConnected(void);

/* Runtime switch for AT log printing on local USART1. */
void ESP8266_SetLogEnabled(uint8_t enable);
uint8_t ESP8266_GetLogEnabled(void);

/* Mirror one byte of local USART1 JSON output to the TCP server. */
void ESP8266_LinkByte(uint8_t ch);

#endif
