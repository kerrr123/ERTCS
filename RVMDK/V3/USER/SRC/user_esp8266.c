#include "stm32f10x.h"
#include "user_esp8266.h"
#include "user_usart.h"
#include "user_mqtt.h"
#include "user_iwdg.h"
#include "delay.h"
#include <string.h>

/* ESP8266 AT firmware settings.
   V3: the TCP peer is the MQTT broker (host/port come from user_mqtt.h). */
#define ESP_WIFI_SSID           "YOUR_WIFI_SSID"
#define ESP_WIFI_PASS           "YOUR_WIFI_PASSWORD"
#define ESP_TCP_HOST            MQTT_BROKER_HOST
#define ESP_TCP_PORT_STR        MQTT_BROKER_PORT_STR

#define ESP_RX_BUF_SIZE         512U
#define ESP_LINE_BUF_SIZE       160U
#define ESP_NET_BUF_SIZE        1024U

static volatile uint8_t  s_rx_buf[ESP_RX_BUF_SIZE];
static volatile uint16_t s_rx_head = 0;
static volatile uint16_t s_rx_tail = 0;

static char     s_line[ESP_LINE_BUF_SIZE];
static uint16_t s_line_len = 0;

/* Raw TCP payload extracted from +IPD, consumed by the MQTT client. */
static volatile uint8_t  s_net_buf[ESP_NET_BUF_SIZE];
static volatile uint16_t s_net_head = 0;
static volatile uint16_t s_net_tail = 0;

static uint8_t  s_in_ipd = 0;
static uint16_t s_ipd_remaining = 0;

static volatile uint8_t s_tcp_connected = 0;
static volatile uint8_t s_wifi_ok = 0;
static volatile uint8_t s_prompt = 0;
static volatile uint8_t s_ok = 0;
static volatile uint8_t s_error = 0;
static volatile uint8_t s_send_ok = 0;

static uint8_t  s_at_log_enabled = 1U;

static void ESP8266_PollRx(void);
static uint8_t ESP8266_SendFrame(const uint8_t *data, uint16_t len);

#if ESP_LOG_TO_USART1
static void ESP_LogTxLine(const char *str)
{
  if(s_at_log_enabled == 0U)
  {
    return;
  }
  USART1_SendDebugStr("[ESP-TX] ");
  while((str != 0) && (*str != '\0') && (*str != '\r') && (*str != '\n'))
  {
    USART1_SendDebugByte((uint8_t)*str);
    str++;
  }
  USART1_SendDebugStr("\r\n");
}

static void ESP_LogRxLine(const char *str)
{
  if((s_at_log_enabled == 0U) || (str == 0) || (*str == '\0'))
  {
    return;
  }
  USART1_SendDebugStr("[ESP-RX] ");
  while(*str != '\0')
  {
    USART1_SendDebugByte((uint8_t)*str);
    str++;
  }
  USART1_SendDebugStr("\r\n");
}

static void ESP_LogIpd(const uint8_t *data, uint16_t len)
{
  uint16_t i;

  if(s_at_log_enabled == 0U)
  {
    return;
  }
  USART1_SendDebugStr("[ESP-IPD] ");
  for(i = 0U; i < len; i++)
  {
    USART1_SendDebugByte(data[i]);
  }
  USART1_SendDebugStr("\r\n");
}
#else
#define ESP_LogTxLine(str)       ((void)0)
#define ESP_LogRxLine(str)       ((void)0)
#define ESP_LogIpd(data, len)    ((void)0)
#endif

static void ESP_SendByte(uint8_t ch)
{
  while(USART_GetFlagStatus(USART2, USART_FLAG_TXE) == RESET);
  USART_SendData(USART2, ch);
}

static void ESP_SendStr(const char *str)
{
  while(*str != '\0')
  {
    ESP_SendByte((uint8_t)*str);
    str++;
  }
}

static void ESP_SendUint(uint32_t value)
{
  uint8_t buf[10];
  uint8_t len = 0;

  if(value == 0U)
  {
    ESP_SendByte('0');
    return;
  }

  while((value > 0U) && (len < sizeof(buf)))
  {
    buf[len++] = (uint8_t)('0' + (value % 10U));
    value /= 10U;
  }

  while(len > 0U)
  {
    ESP_SendByte(buf[--len]);
  }
}

static void ESP_ClearFlags(void)
{
  s_prompt = 0;
  s_ok = 0;
  s_error = 0;
  s_send_ok = 0;
}

static uint16_t ESP_ParseUint(const char *str)
{
  uint32_t value = 0;

  while((*str >= '0') && (*str <= '9'))
  {
    value = (value * 10U) + (uint32_t)(*str - '0');
    str++;
  }

  if(value > 65535U)
  {
    value = 65535U;
  }

  return (uint16_t)value;
}

static void ESP_ProcessLine(char *line)
{
  ESP_LogRxLine(line);

  if(strstr(line, "SEND OK") != 0)
  {
    s_send_ok = 1;
  }

  if((strstr(line, "SEND FAIL") != 0) ||
     (strstr(line, "FAIL") != 0) ||
     (strstr(line, "+CWJAP:") != 0) ||
     (strstr(line, "ERROR") != 0))
  {
    s_error = 1;
  }

  if((strcmp(line, "OK") == 0) || (strstr(line, "no change") != 0))
  {
    s_ok = 1;
  }

  if(strstr(line, "WIFI GOT IP") != 0)
  {
    s_wifi_ok = 1;
  }

  if(strstr(line, "WIFI DISCONNECT") != 0)
  {
    s_wifi_ok = 0;
    s_tcp_connected = 0;
    s_error = 1;
  }

  if(strstr(line, "CLOSED") != 0)
  {
    s_tcp_connected = 0;
    s_error = 1;
  }

  if((strcmp(line, "CONNECT") == 0) || (strstr(line, "ALREADY CONNECTED") != 0))
  {
    s_tcp_connected = 1;
  }
}

static void ESP_ParseByte(uint8_t ch)
{
  if(s_in_ipd != 0)
  {
    uint16_t next = (uint16_t)((s_net_head + 1U) % ESP_NET_BUF_SIZE);

    if(next != s_net_tail)
    {
      s_net_buf[s_net_head] = ch;
      s_net_head = next;
    }

    if(s_ipd_remaining > 0U)
    {
      s_ipd_remaining--;
    }

    if(s_ipd_remaining == 0U)
    {
      s_in_ipd = 0;
    }
    return;
  }

  if(ch == '\r')
  {
    return;
  }

  if(ch == '\n')
  {
    s_line[s_line_len] = '\0';
    ESP_ProcessLine(s_line);
    s_line_len = 0;
    return;
  }

  if((ch == '>') && (s_line_len == 0U))
  {
    s_prompt = 1;
#if ESP_LOG_TO_USART1
    if(s_at_log_enabled != 0U)
    {
      USART1_SendDebugStr("[ESP-RX] >\r\n");
    }
#endif
    return;
  }

  /* Single-connection mode: +IPD,<len>:<payload> (CIPMUX=0, CIPDINFO=0) */
  if((ch == ':') && (s_line_len >= 5U) && (strncmp(s_line, "+IPD,", 5) == 0))
  {
    uint16_t len = ESP_ParseUint(&s_line[5]);

    s_line_len = 0;
    s_ipd_remaining = len;
    s_in_ipd = (len > 0U) ? 1U : 0U;
    return;
  }

  if(s_line_len < (ESP_LINE_BUF_SIZE - 1U))
  {
    s_line[s_line_len++] = (char)ch;
  }
  else
  {
    s_line_len = 0;
  }
}

static void ESP8266_PollRx(void)
{
  uint16_t tail = s_rx_tail;

  while(tail != s_rx_head)
  {
    uint8_t ch = s_rx_buf[tail];
    tail = (uint16_t)((tail + 1U) & (ESP_RX_BUF_SIZE - 1U));
    ESP_ParseByte(ch);
  }

  s_rx_tail = tail;
}

static uint8_t ESP_WaitResult(uint16_t timeout_ms)
{
  while(timeout_ms > 0U)
  {
    ESP8266_PollRx();
    if(s_ok != 0U)
    {
      return ESP8266_SUCCESS;
    }
    if(s_error != 0U)
    {
      return ESP8266_ERROR;
    }
    IWDG_Feed();
    sw_delay_ms(1);
    timeout_ms--;
  }

  ESP8266_PollRx();
  return (s_ok != 0U) ? ESP8266_SUCCESS : ESP8266_ERROR;
}

static uint8_t ESP_WaitPrompt(uint16_t timeout_ms)
{
  while(timeout_ms > 0U)
  {
    ESP8266_PollRx();
    if(s_prompt != 0U)
    {
      return ESP8266_SUCCESS;
    }
    if(s_error != 0U)
    {
      return ESP8266_ERROR;
    }
    IWDG_Feed();
    sw_delay_ms(1);
    timeout_ms--;
  }

  return ESP8266_ERROR;
}

static uint8_t ESP_WaitSendOk(uint16_t timeout_ms)
{
  while(timeout_ms > 0U)
  {
    ESP8266_PollRx();
    if(s_send_ok != 0U)
    {
      return ESP8266_SUCCESS;
    }
    if(s_error != 0U)
    {
      return ESP8266_ERROR;
    }
    IWDG_Feed();
    sw_delay_ms(1);
    timeout_ms--;
  }

  return ESP8266_ERROR;
}

static uint8_t ESP_SendCommand(const char *command, uint16_t timeout_ms)
{
  ESP8266_PollRx();
  ESP_ClearFlags();
  ESP_LogTxLine(command);
  ESP_SendStr(command);
  return ESP_WaitResult(timeout_ms);
}

static uint8_t ESP_SendCommandRetry(const char *command, uint16_t timeout_ms, uint8_t retries)
{
  while(retries > 0U)
  {
    if(ESP_SendCommand(command, timeout_ms) == ESP8266_SUCCESS)
    {
      return ESP8266_SUCCESS;
    }
    retries--;
    if(retries > 0U)
    {
      sw_delay_ms(500);
    }
  }

  return ESP8266_ERROR;
}

static uint8_t ESP_ConnectTCP(void)
{
  if(s_tcp_connected != 0U)
  {
    return ESP8266_SUCCESS;
  }

  /* WiFi/NAT changes can leave an old half-open socket in the ESP stack.
     Close it first so CIPSTART creates a fresh connection. */
  (void)ESP_SendCommand("AT+CIPCLOSE\r\n", 2000U);
  s_tcp_connected = 0;

  ESP8266_PollRx();
  ESP_ClearFlags();
  ESP_LogTxLine("AT+CIPSTART=\"TCP\",\"" ESP_TCP_HOST "\"," ESP_TCP_PORT_STR);
  ESP_SendStr("AT+CIPSTART=\"TCP\",\"" ESP_TCP_HOST "\"," ESP_TCP_PORT_STR "\r\n");

  if(ESP_WaitResult(10000U) == ESP8266_SUCCESS)
  {
    s_tcp_connected = 1;
    return ESP8266_SUCCESS;
  }

  return (s_tcp_connected != 0U) ? ESP8266_SUCCESS : ESP8266_ERROR;
}

static void ESP8266_USART2_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStructure;
  USART_InitTypeDef USART_InitStructure;
  NVIC_InitTypeDef NVIC_InitStructure;

  RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
  RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);

  /* PA2 = USART2_TX, PA3 = USART2_RX. */
  GPIO_InitStructure.GPIO_Pin = GPIO_Pin_2;
  GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
  GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
  GPIO_Init(GPIOA, &GPIO_InitStructure);

  GPIO_InitStructure.GPIO_Pin = GPIO_Pin_3;
  GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IN_FLOATING;
  GPIO_Init(GPIOA, &GPIO_InitStructure);

  USART_DeInit(USART2);
  USART_InitStructure.USART_BaudRate = 115200;
  USART_InitStructure.USART_WordLength = USART_WordLength_8b;
  USART_InitStructure.USART_StopBits = USART_StopBits_1;
  USART_InitStructure.USART_Parity = USART_Parity_No;
  USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
  USART_InitStructure.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
  USART_Init(USART2, &USART_InitStructure);

  USART_ITConfig(USART2, USART_IT_RXNE, ENABLE);
  USART_Cmd(USART2, ENABLE);

  NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);
  NVIC_InitStructure.NVIC_IRQChannel = USART2_IRQn;
  NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 2;
  NVIC_InitStructure.NVIC_IRQChannelSubPriority = 2;
  NVIC_InitStructure.NVIC_IRQChannelCmd = ENABLE;
  NVIC_Init(&NVIC_InitStructure);
}

/**************************************************************************************
 * Description: Initialize USART2 and open TCP to the MQTT broker.
 *              No RST/EN GPIO is used; the module EN/RST pins must be tied high.
 **************************************************************************************/
uint8_t ESP8266_Init(void)
{
  ESP8266_USART2_Init();
  s_tcp_connected = 0;
  s_wifi_ok = 0;

  sw_delay_ms(500);

  if(ESP_SendCommandRetry("AT\r\n", 1000U, 3U) != ESP8266_SUCCESS)
  {
    return ESP8266_ERROR;
  }

  if(ESP_SendCommandRetry("AT+CWMODE=1\r\n", 2000U, 2U) != ESP8266_SUCCESS)
  {
    return ESP8266_ERROR;
  }

  /* Make sure the station uses DHCP; a stale static-IP setting also causes CWJAP timeout. */
  (void)ESP_SendCommand("AT+CWDHCP=1,1\r\n", 2000U);

  if(ESP_SendCommandRetry("AT+CWJAP=\"" ESP_WIFI_SSID "\",\"" ESP_WIFI_PASS "\"\r\n", 20000U, 2U) != ESP8266_SUCCESS)
  {
    return ESP8266_ERROR;
  }
  s_wifi_ok = 1;

  (void)ESP_SendCommand("AT+CIPMUX=0\r\n", 2000U);
  (void)ESP_SendCommand("AT+CIPDINFO=0\r\n", 2000U);
  return ESP_ConnectTCP();
}

void ESP8266_Poll(void)
{
  ESP8266_PollRx();
}

uint16_t ESP8266_GetNetBytes(uint8_t *buf, uint16_t maxsize)
{
  uint16_t count = 0U;

  if(buf == 0)
  {
    return 0U;
  }

  while((count < maxsize) && (s_net_tail != s_net_head))
  {
    buf[count++] = s_net_buf[s_net_tail];
    s_net_tail = (uint16_t)((s_net_tail + 1U) % ESP_NET_BUF_SIZE);
  }

  return count;
}

uint8_t ESP8266_IsConnected(void)
{
  return s_tcp_connected;
}

uint8_t ESP8266_IsWifiConnected(void)
{
  return s_wifi_ok;
}

void ESP8266_SetLogEnabled(uint8_t enable)
{
  s_at_log_enabled = (enable != 0U) ? 1U : 0U;
}

uint8_t ESP8266_GetLogEnabled(void)
{
  return s_at_log_enabled;
}

void ESP8266_EnsureConnected(void)
{
  if(s_tcp_connected != 0U)
  {
    return;
  }

  /* Try TCP first; if the WiFi link is still up this is usually enough. */
  if(ESP_ConnectTCP() == ESP8266_SUCCESS)
  {
    return;
  }

  if(ESP_SendCommand("AT\r\n", 1000U) != ESP8266_SUCCESS)
  {
    return;
  }

  (void)ESP_SendCommand("AT+CWMODE=1\r\n", 2000U);
  (void)ESP_SendCommand("AT+CWDHCP=1,1\r\n", 2000U);
  if(ESP_SendCommand("AT+CWJAP=\"" ESP_WIFI_SSID "\",\"" ESP_WIFI_PASS "\"\r\n", 20000U) == ESP8266_SUCCESS)
  {
    s_wifi_ok = 1;
    (void)ESP_SendCommand("AT+CIPMUX=0\r\n", 2000U);
    (void)ESP_SendCommand("AT+CIPDINFO=0\r\n", 2000U);
    (void)ESP_ConnectTCP();
  }
}

void ESP8266_CloseLink(void)
{
  if(s_tcp_connected != 0U)
  {
    (void)ESP_SendCommand("AT+CIPCLOSE\r\n", 2000U);
  }

  s_tcp_connected = 0;
  s_line_len = 0;
  s_in_ipd = 0;
  s_ipd_remaining = 0;
  s_net_head = 0;
  s_net_tail = 0;
}

uint8_t ESP8266_SendRaw(const uint8_t *data, uint16_t len)
{
  return ESP8266_SendFrame(data, len);
}

static uint8_t ESP8266_SendFrame(const uint8_t *data, uint16_t len)
{
  uint16_t i;

  if((s_tcp_connected == 0U) || (data == 0) || (len == 0U))
  {
    return ESP8266_ERROR;
  }

  ESP8266_PollRx();
  ESP_ClearFlags();

#if ESP_LOG_TO_USART1
  USART1_SendDebugStr("[ESP-TX] AT+CIPSEND=");
  USART1_SendDebugUint((uint32_t)len);
  USART1_SendDebugStr("\r\n");
#endif
  ESP_SendStr("AT+CIPSEND=");
  ESP_SendUint((uint32_t)len);
  ESP_SendStr("\r\n");

  if(ESP_WaitPrompt(1000U) != ESP8266_SUCCESS)
  {
    return ESP8266_ERROR;
  }

  for(i = 0U; i < len; i++)
  {
    ESP_SendByte(data[i]);
  }

  if(ESP_WaitSendOk(2000U) != ESP8266_SUCCESS)
  {
    return ESP8266_ERROR;
  }

  return ESP8266_SUCCESS;
}

void USART2_IRQHandler(void)
{
  if(USART_GetITStatus(USART2, USART_IT_RXNE) != RESET)
  {
    uint8_t ch = (uint8_t)USART_ReceiveData(USART2);
    uint16_t next = (uint16_t)((s_rx_head + 1U) & (ESP_RX_BUF_SIZE - 1U));

    if(next != s_rx_tail)
    {
      s_rx_buf[s_rx_head] = ch;
      s_rx_head = next;
    }

    USART_ClearITPendingBit(USART2, USART_IT_RXNE);
  }
}
