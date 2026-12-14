#ifndef __USER_MQTT_H
#define __USER_MQTT_H

#include "stm32f10x.h"

/* MQTT broker settings. Change MQTT_BROKER_HOST to your cloud server IP. */
#define MQTT_BROKER_HOST       "YOUR_SERVER_IP"
#define MQTT_BROKER_PORT_STR   "1883"

/* Topic layout (must match linux_MQTT defaults, ERTCS_TOPIC_PREFIX=ertcs/v3). */
#define MQTT_TOPIC_TELEMETRY   "ertcs/v3/telemetry"
#define MQTT_TOPIC_CMD         "ertcs/v3/cmd"
#define MQTT_TOPIC_LINK        "ertcs/v3/link"

#define MQTT_CLIENT_ID         "ertcs-v3-01"
#define MQTT_KEEPALIVE_SEC     60U

/* Initialize the MQTT client state machine (call before RTC boot report). */
void MQTT_Init(void);

/* Poll MQTT state machine, parse incoming packets, flush telemetry. */
void MQTT_Poll(void);

/* One-second tick from the main loop (RTC second event). */
void MQTT_Tick1s(void);

/* 1 when CONNACK/SUBACK completed and the device can publish/subscribe. */
uint8_t MQTT_IsConnected(void);

/* Capture one byte printed through USART1_SendByte; a complete JSON line
   (starting with '{' and ending with newline) is queued for telemetry. */
void MQTT_TelemetryByte(uint8_t ch);

#endif
