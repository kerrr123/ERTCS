#include "stm32f10x.h"
#include "user_mqtt.h"
#include "user_esp8266.h"
#include "user_usart.h"
#include "user_json.h"
#include <string.h>

/*
 * Minimal MQTT 3.1.1 client over the ESP8266 AT TCP link.
 *
 * Flow:
 *   MQTT_Poll()  -> CONNECT -> wait CONNACK -> SUBSCRIBE cmd -> wait SUBACK
 *                -> READY: publish queued telemetry, parse PUBLISH(cmd) and PINGRESP.
 *   MQTT_Tick1s() -> retry/timeout counters and keepalive PINGREQ (every 20 s).
 *
 * The Last-Will topic MQTT_TOPIC_LINK is published as retained "offline"
 * by the broker when the TCP/MQTT connection is lost; "online" is published
 * retained after SUBACK.
 */

#define MQTT_RX_BUF_SIZE        640U
#define MQTT_TX_BUF_SIZE        420U
#define MQTT_LINE_BUF_SIZE      256U
#define MQTT_QUEUE_SLOTS        6U
#define MQTT_CMD_BUF_SIZE       192U

#define MQTT_PING_INTERVAL      20U
#define MQTT_PING_TIMEOUT       10U
#define MQTT_CONNECT_TIMEOUT    10U
#define MQTT_RETRY_TICKS        3U

#define MQTT_STATE_IDLE         0U
#define MQTT_STATE_WAIT_CONN    1U
#define MQTT_STATE_WAIT_SUB     2U
#define MQTT_STATE_READY        3U

static uint8_t  s_state = MQTT_STATE_IDLE;
static uint8_t  s_retry_ticks = 0U;
static uint8_t  s_wait_ticks = 0U;
static uint8_t  s_ping_ticks = 0U;
static uint8_t  s_ping_pending = 0U;

static uint8_t  s_rx[MQTT_RX_BUF_SIZE];
static uint16_t s_rx_len = 0U;

/* Telemetry line queue, filled from USART1_SendByte (all JSON frames). */
static uint8_t  s_line[MQTT_LINE_BUF_SIZE];
static uint16_t s_line_len = 0U;
static uint8_t  s_line_drop = 0U;
static uint8_t  s_line_valid = 0U;

static uint8_t  s_q_buf[MQTT_QUEUE_SLOTS][MQTT_LINE_BUF_SIZE];
static uint16_t s_q_len[MQTT_QUEUE_SLOTS];
static uint8_t  s_q_head = 0U;
static uint8_t  s_q_tail = 0U;
static uint8_t  s_q_count = 0U;

static uint8_t  s_tx[MQTT_TX_BUF_SIZE];

static uint8_t MQTT_EncodeRemaining(uint32_t value, uint8_t *out)
{
  uint8_t i = 0U;

  do
  {
    uint8_t byte = (uint8_t)(value % 128U);
    value /= 128U;
    if(value > 0U)
    {
      byte |= 0x80U;
    }
    out[i++] = byte;
  } while((value > 0U) && (i < 4U));

  return i;
}

static uint8_t MQTT_DecodeRemaining(const uint8_t *pkt, uint16_t avail,
                                    uint32_t *rem_len, uint16_t *hdr_len)
{
  uint32_t mult = 1U;
  uint32_t value = 0U;
  uint16_t i = 1U;
  uint8_t enc;

  while(i <= 4U)
  {
    if(i >= avail)
    {
      return 0U;          /* need more bytes */
    }
    enc = pkt[i];
    value += (uint32_t)(enc & 0x7FU) * mult;
    mult *= 128U;
    i++;
    if((enc & 0x80U) == 0U)
    {
      *rem_len = value;
      *hdr_len = i;
      return 1U;
    }
  }

  return 2U;              /* malformed remaining length */
}

/* Append a length-prefixed UTF-8 string to the packet body in s_tx. */
static uint8_t MQTT_WriteStr(uint16_t *pos, const char *str)
{
  uint16_t len = (uint16_t)strlen(str);

  if(((uint32_t)(*pos) + 2U + (uint32_t)len) > MQTT_TX_BUF_SIZE)
  {
    return 0U;
  }
  s_tx[(*pos)++] = (uint8_t)(len >> 8);
  s_tx[(*pos)++] = (uint8_t)(len & 0xFFU);
  memcpy(&s_tx[*pos], str, len);
  *pos = (uint16_t)(*pos + len);
  return 1U;
}

/* Wrap the body currently held at s_tx[0..body_len-1] in a fixed header. */
static uint8_t MQTT_Frame(uint8_t type_byte, uint16_t body_len)
{
  uint8_t enc[4];
  uint8_t enc_len = MQTT_EncodeRemaining((uint32_t)body_len, enc);
  uint16_t frame_len = (uint16_t)(body_len + enc_len + 1U);

  if(frame_len > MQTT_TX_BUF_SIZE)
  {
    return 0U;
  }

  memmove(&s_tx[enc_len + 1U], s_tx, body_len);
  s_tx[0] = type_byte;
  memcpy(&s_tx[1], enc, enc_len);
  return ESP8266_SendRaw(s_tx, frame_len);
}

static uint8_t MQTT_SendConnect(void)
{
  uint16_t pos = 0U;

  if((uint32_t)pos + 10U > MQTT_TX_BUF_SIZE)
  {
    return 0U;
  }
  s_tx[pos++] = 0x00;                 /* protocol name length */
  s_tx[pos++] = 0x04;
  s_tx[pos++] = 'M';
  s_tx[pos++] = 'Q';
  s_tx[pos++] = 'T';
  s_tx[pos++] = 'T';
  s_tx[pos++] = 0x04;                 /* protocol level 3.1.1 */
  s_tx[pos++] = 0x26;                 /* clean session + will flag + will retain */
  s_tx[pos++] = (uint8_t)(MQTT_KEEPALIVE_SEC >> 8);
  s_tx[pos++] = (uint8_t)(MQTT_KEEPALIVE_SEC & 0xFFU);

  if(MQTT_WriteStr(&pos, MQTT_CLIENT_ID) == 0U)
  {
    return 0U;
  }
  if(MQTT_WriteStr(&pos, MQTT_TOPIC_LINK) == 0U)
  {
    return 0U;
  }
  if(MQTT_WriteStr(&pos, "offline") == 0U)
  {
    return 0U;
  }

  return MQTT_Frame(0x10U, pos);
}

static uint8_t MQTT_SendSubscribe(void)
{
  uint16_t pos = 0U;

  s_tx[pos++] = 0x00;                 /* packet identifier */
  s_tx[pos++] = 0x01;
  if(MQTT_WriteStr(&pos, MQTT_TOPIC_CMD) == 0U)
  {
    return 0U;
  }
  if(((uint32_t)pos + 1U) > MQTT_TX_BUF_SIZE)
  {
    return 0U;
  }
  s_tx[pos++] = 0x00;                 /* requested QoS 0 */
  return MQTT_Frame(0x82U, pos);
}

static uint8_t MQTT_PublishRaw(const char *topic, const uint8_t *payload,
                               uint16_t len, uint8_t retain)
{
  uint16_t pos = 0U;

  if(MQTT_WriteStr(&pos, topic) == 0U)
  {
    return 0U;
  }
  if(((uint32_t)pos + (uint32_t)len) > MQTT_TX_BUF_SIZE)
  {
    return 0U;
  }
  if(len > 0U)
  {
    memcpy(&s_tx[pos], payload, len);
    pos = (uint16_t)(pos + len);
  }

  return MQTT_Frame((uint8_t)(0x30U | (retain ? 0x01U : 0x00U)), pos);
}

static uint8_t MQTT_SendPing(void)
{
  s_tx[0] = 0xC0U;
  s_tx[1] = 0x00U;
  return ESP8266_SendRaw(s_tx, 2U);
}

static void MQTT_Reset(void)
{
  s_state = MQTT_STATE_IDLE;
  s_wait_ticks = 0U;
  s_ping_ticks = 0U;
  s_ping_pending = 0U;
  s_rx_len = 0U;
}

static void MQTT_HandlePublish(const uint8_t *pkt, uint16_t pkt_len,
                               uint16_t hdr_len, uint32_t rem_len)
{
  uint16_t pos = hdr_len;
  uint16_t topic_len;
  uint16_t cmd_len;
  uint16_t i;
  uint8_t qos = (uint8_t)((pkt[0] >> 1) & 0x03U);
  uint8_t cmd[MQTT_CMD_BUF_SIZE];

  if((qos != 0U) || (rem_len < 2U))
  {
    return;
  }

  topic_len = (uint16_t)(((uint16_t)pkt[pos] << 8) | pkt[pos + 1U]);
  pos = (uint16_t)(pos + 2U);
  if(((uint32_t)pos + (uint32_t)topic_len) > pkt_len)
  {
    return;
  }

  /* The device only subscribes to MQTT_TOPIC_CMD. */
  if((topic_len != (uint16_t)strlen(MQTT_TOPIC_CMD)) ||
     (memcmp(&pkt[pos], MQTT_TOPIC_CMD, topic_len) != 0))
  {
    return;
  }
  pos = (uint16_t)(pos + topic_len);
  if(pos >= pkt_len)
  {
    return;
  }

  cmd_len = (uint16_t)(pkt_len - pos);
  if(cmd_len > (MQTT_CMD_BUF_SIZE - 1U))
  {
    cmd_len = (uint16_t)(MQTT_CMD_BUF_SIZE - 1U);
  }
  for(i = 0U; i < cmd_len; i++)
  {
    cmd[i] = pkt[pos + i];
  }
  cmd[cmd_len] = '\0';

  /* Shared with the local USART1 command handler; echo becomes telemetry. */
  Json_CommandProcess(cmd);
}

static void MQTT_ProcessPacket(const uint8_t *pkt, uint16_t pkt_len,
                               uint16_t hdr_len, uint32_t rem_len)
{
  uint8_t type = (uint8_t)(pkt[0] >> 4);

  switch(type)
  {
    case 2U:    /* CONNACK */
      if((rem_len >= 2U) && (pkt[hdr_len + 1U] == 0U))
      {
        if(MQTT_SendSubscribe() != 0U)
        {
          s_state = MQTT_STATE_WAIT_SUB;
          s_wait_ticks = MQTT_CONNECT_TIMEOUT;
        }
        else
        {
          MQTT_Reset();
          s_retry_ticks = MQTT_RETRY_TICKS;
        }
      }
      else
      {
        MQTT_Reset();
        s_retry_ticks = MQTT_RETRY_TICKS;
      }
      break;

    case 9U:    /* SUBACK */
      s_state = MQTT_STATE_READY;
      s_ping_ticks = 0U;
      s_ping_pending = 0U;
      (void)MQTT_PublishRaw(MQTT_TOPIC_LINK, (const uint8_t *)"online", 6U, 1U);
      break;

    case 3U:    /* PUBLISH */
      MQTT_HandlePublish(pkt, pkt_len, hdr_len, rem_len);
      break;

    case 13U:   /* PINGRESP */
      s_ping_pending = 0U;
      s_ping_ticks = 0U;
      break;

    default:
      break;
  }
}

void MQTT_Init(void)
{
  uint8_t i;

  s_state = MQTT_STATE_IDLE;
  s_retry_ticks = 0U;
  s_wait_ticks = 0U;
  s_ping_ticks = 0U;
  s_ping_pending = 0U;
  s_rx_len = 0U;

  s_line_len = 0U;
  s_line_drop = 0U;
  s_line_valid = 0U;

  s_q_head = 0U;
  s_q_tail = 0U;
  s_q_count = 0U;
  for(i = 0U; i < MQTT_QUEUE_SLOTS; i++)
  {
    s_q_len[i] = 0U;
  }
}

void MQTT_TelemetryByte(uint8_t ch)
{
  if(s_line_drop != 0U)
  {
    if(ch == '\n')
    {
      s_line_drop = 0U;
      s_line_len = 0U;
      s_line_valid = 0U;
    }
    return;
  }

  if(s_line_len == 0U)
  {
    s_line_valid = (ch == '{') ? 1U : 0U;
  }

  if(s_line_len < (MQTT_LINE_BUF_SIZE - 1U))
  {
    s_line[s_line_len++] = ch;
  }
  else
  {
    s_line_drop = 1U;
    s_line_len = 0U;
    s_line_valid = 0U;
    return;
  }

  if(ch == '\n')
  {
    if((s_line_valid != 0U) && (s_line_len > 1U))
    {
      uint16_t len = s_line_len;

      if((len > 0U) && (s_line[len - 1U] == '\n'))
      {
        len--;
      }
      if((len > 0U) && (s_line[len - 1U] == '\r'))
      {
        len--;
      }
      if((len > 0U) && (s_q_count < MQTT_QUEUE_SLOTS))
      {
        memcpy(s_q_buf[s_q_tail], s_line, len);
        s_q_len[s_q_tail] = len;
        s_q_tail = (uint8_t)((s_q_tail + 1U) % MQTT_QUEUE_SLOTS);
        s_q_count++;
      }
    }
    s_line_len = 0U;
    s_line_valid = 0U;
  }
}

void MQTT_Poll(void)
{
  uint8_t tmp[64];
  uint16_t n;
  uint16_t i;

  if(ESP8266_IsConnected() == 0U)
  {
    if(s_state != MQTT_STATE_IDLE)
    {
      MQTT_Reset();
      s_retry_ticks = MQTT_RETRY_TICKS;
    }
    return;
  }

  while((n = ESP8266_GetNetBytes(tmp, (uint16_t)sizeof(tmp))) > 0U)
  {
    for(i = 0U; i < n; i++)
    {
      if(s_rx_len < MQTT_RX_BUF_SIZE)
      {
        s_rx[s_rx_len++] = tmp[i];
      }
      else
      {
        MQTT_Reset();
        s_retry_ticks = MQTT_RETRY_TICKS;
        return;
      }
    }

    while(s_rx_len >= 2U)
    {
      uint32_t rem_len = 0U;
      uint16_t hdr_len = 0U;
      uint8_t dec = MQTT_DecodeRemaining(s_rx, s_rx_len, &rem_len, &hdr_len);
      uint32_t total;
      uint16_t left;
      uint32_t j;

      if(dec == 0U)
      {
        break;
      }
      if(dec == 2U)
      {
        MQTT_Reset();
        s_retry_ticks = MQTT_RETRY_TICKS;
        return;
      }

      total = (uint32_t)hdr_len + rem_len;
      if(total > MQTT_RX_BUF_SIZE)
      {
        MQTT_Reset();
        s_retry_ticks = MQTT_RETRY_TICKS;
        return;
      }
      if((uint32_t)s_rx_len < total)
      {
        break;
      }

      MQTT_ProcessPacket(s_rx, (uint16_t)total, hdr_len, rem_len);

      left = (uint16_t)(s_rx_len - total);
      for(j = 0U; j < (uint32_t)left; j++)
      {
        s_rx[j] = s_rx[total + j];
      }
      s_rx_len = left;
    }
  }

  if(s_state == MQTT_STATE_IDLE)
  {
    if(s_retry_ticks == 0U)
    {
      if(MQTT_SendConnect() != 0U)
      {
        s_state = MQTT_STATE_WAIT_CONN;
        s_wait_ticks = MQTT_CONNECT_TIMEOUT;
      }
      else
      {
        s_retry_ticks = 5U;
      }
    }
    return;
  }

  if(s_state == MQTT_STATE_READY)
  {
    while(s_q_count > 0U)
    {
      uint16_t len = s_q_len[s_q_head];

      if(MQTT_PublishRaw(MQTT_TOPIC_TELEMETRY, s_q_buf[s_q_head], len, 0U) == 0U)
      {
        break;
      }
      s_q_head = (uint8_t)((s_q_head + 1U) % MQTT_QUEUE_SLOTS);
      s_q_count--;
    }
  }
}

void MQTT_Tick1s(void)
{
  if(ESP8266_IsConnected() == 0U)
  {
    s_state = MQTT_STATE_IDLE;
    return;
  }

  if(s_retry_ticks > 0U)
  {
    s_retry_ticks--;
  }
  if(s_wait_ticks > 0U)
  {
    s_wait_ticks--;
  }

  switch(s_state)
  {
    case MQTT_STATE_WAIT_CONN:
    case MQTT_STATE_WAIT_SUB:
      if(s_wait_ticks == 0U)
      {
        MQTT_Reset();
        s_retry_ticks = MQTT_RETRY_TICKS;
      }
      break;

    case MQTT_STATE_READY:
      if(s_ping_pending != 0U)
      {
        s_ping_ticks++;
        if(s_ping_ticks >= MQTT_PING_TIMEOUT)
        {
          ESP8266_CloseLink();
          MQTT_Reset();
          s_retry_ticks = MQTT_RETRY_TICKS;
        }
      }
      else
      {
        s_ping_ticks++;
        if(s_ping_ticks >= MQTT_PING_INTERVAL)
        {
          if(MQTT_SendPing() == 0U)
          {
            ESP8266_CloseLink();
            MQTT_Reset();
            s_retry_ticks = MQTT_RETRY_TICKS;
          }
          else
          {
            s_ping_pending = 1U;
            s_ping_ticks = 0U;
          }
        }
      }
      break;

    default:
      break;
  }
}

uint8_t MQTT_IsConnected(void)
{
  return (s_state == MQTT_STATE_READY) ? 1U : 0U;
}
