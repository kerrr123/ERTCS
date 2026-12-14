#ifndef __USER_ESP8266_H
#define __USER_ESP8266_H

#include "stm32f10x.h"

#define ESP8266_SUCCESS   1
#define ESP8266_ERROR     0

/* 1: mirror ESP8266 AT TX/RX logs to local USART1; 0: disable.
   V3 carries binary MQTT packets, so AT logging is disabled by default. */
#define ESP_LOG_TO_USART1 0

/* Initialize USART2 (PA2/PA3, 115200 8N1) and open TCP to the MQTT broker. */
uint8_t ESP8266_Init(void);

/* Process USART2 receive data and AT/+IPD responses. Call in the main loop. */
void ESP8266_Poll(void);

/* Pop raw bytes received through +IPD (the MQTT packet stream). */
uint16_t ESP8266_GetNetBytes(uint8_t *buf, uint16_t maxsize);

/* Send raw bytes through AT+CIPSEND. */
uint8_t ESP8266_SendRaw(const uint8_t *data, uint16_t len);

/* TCP/WiFi connection state. */
uint8_t ESP8266_IsConnected(void);
uint8_t ESP8266_IsWifiConnected(void);

/* Reconnect WiFi/TCP when the link is lost. */
void ESP8266_EnsureConnected(void);

/* Force-close the TCP socket (used on MQTT keepalive timeout). */
void ESP8266_CloseLink(void);

/* Runtime switch for AT log printing on local USART1. */
void ESP8266_SetLogEnabled(uint8_t enable);
uint8_t ESP8266_GetLogEnabled(void);

#endif
