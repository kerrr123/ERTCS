#include "stm32f10x.h"
#include "user_display.h"
#include "lcd.h"
#include "user_rtc.h"
#include "user_board.h"
#include "user_esp8266.h"

#define DISPLAY_LINE_HEIGHT   16
#define DISPLAY_SMALL_HEIGHT  12

static void Display_Line(uint16_t y, uint16_t color, const char *text)
{
  LCD_Fill(0, y, LCD_W - 1, (uint16_t)(y + DISPLAY_LINE_HEIGHT - 1), BLACK);
  POINT_COLOR = color;
  LCD_ShowString(0, y, LCD_W, DISPLAY_LINE_HEIGHT, DISPLAY_LINE_HEIGHT, (u8 *)text);
}

static void Display_LineSmall(uint16_t y, uint16_t color, const char *text)
{
  LCD_Fill(0, y, LCD_W - 1, (uint16_t)(y + DISPLAY_SMALL_HEIGHT - 1), BLACK);
  POINT_COLOR = color;
  LCD_ShowString(0, y, LCD_W, DISPLAY_SMALL_HEIGHT, DISPLAY_SMALL_HEIGHT, (u8 *)text);
}

static void Display_MakeVoltageTemp(char *buf, uint16_t mv, uint8_t temp)
{
  uint16_t whole = (uint16_t)(mv / 1000U);
  uint16_t frac = (uint16_t)((mv % 1000U) / 10U);

  buf[0] = 'V';
  buf[1] = ':';
  buf[2] = (char)('0' + (whole % 10U));
  buf[3] = '.';
  buf[4] = (char)('0' + (frac / 10U));
  buf[5] = (char)('0' + (frac % 10U));
  buf[6] = 'V';
  buf[7] = ' ';
  buf[8] = 'T';
  buf[9] = ':';
  buf[10] = (char)('0' + (temp / 10U));
  buf[11] = (char)('0' + (temp % 10U));
  buf[12] = 'C';
  buf[13] = '\0';
}

static void Display_MakeHumidityLux(char *buf, uint8_t humi, uint16_t lux)
{
  uint16_t value = lux;
  char digits[5];
  uint8_t count = 0;
  uint8_t i = 0;

  buf[i++] = 'H';
  buf[i++] = ':';
  buf[i++] = (char)('0' + (humi / 10U));
  buf[i++] = (char)('0' + (humi % 10U));
  buf[i++] = '%';
  buf[i++] = ' ';
  buf[i++] = 'L';
  buf[i++] = 'U';
  buf[i++] = 'X';
  buf[i++] = ':';

  if(value == 0U)
  {
    buf[i++] = '0';
  }
  else
  {
    while((value > 0U) && (count < sizeof(digits)))
    {
      digits[count++] = (char)('0' + (value % 10U));
      value /= 10U;
    }
    while(count > 0U)
    {
      buf[i++] = digits[--count];
    }
  }

  buf[i++] = 'l';
  buf[i++] = 'x';
  buf[i] = '\0';
}

static void Display_MakeOutputs(char *buf)
{
  const char *fanText;
  uint8_t fan = Board_GetFan();

  if(fan == 1U)
  {
    fanText = "FWD";
  }
  else if(fan == 2U)
  {
    fanText = "REV";
  }
  else
  {
    fanText = "STP";
  }

  buf[0] = 'L';
  buf[1] = ':';
  buf[2] = (char)('0' + Board_GetLed());
  buf[3] = ' ';
  buf[4] = 'F';
  buf[5] = ':';
  buf[6] = fanText[0];
  buf[7] = fanText[1];
  buf[8] = fanText[2];
  buf[9] = ' ';
  buf[10] = 'B';
  buf[11] = ':';
  buf[12] = (char)('0' + Board_GetBuz());
  buf[13] = '\0';
}

static void Display_MakeStatus(char *buf, uint8_t wifi, uint8_t tcp, uint8_t imu_ok)
{
  uint8_t i = 0U;

  buf[i++] = 'W';
  buf[i++] = ':';
  if(wifi != 0U)
  {
    buf[i++] = 'O';
    buf[i++] = 'K';
  }
  else
  {
    buf[i++] = '-';
    buf[i++] = '-';
  }

  buf[i++] = ' ';
  buf[i++] = 'T';
  buf[i++] = ':';
  if(tcp != 0U)
  {
    buf[i++] = 'O';
    buf[i++] = 'K';
  }
  else
  {
    buf[i++] = '-';
    buf[i++] = '-';
  }

  buf[i++] = ' ';
  buf[i++] = 'I';
  buf[i++] = ':';
  if(imu_ok != 0U)
  {
    buf[i++] = 'O';
    buf[i++] = 'K';
  }
  else
  {
    buf[i++] = '-';
    buf[i++] = '-';
  }

  buf[i] = '\0';
}

static void Display_AppendInt(char *buf, uint8_t *index, int16_t value)
{
  char digits[5];
  uint8_t count = 0U;
  uint16_t magnitude;

  if(value < 0)
  {
    buf[(*index)++] = '-';
    magnitude = (uint16_t)(-value);
  }
  else
  {
    magnitude = (uint16_t)value;
  }

  if(magnitude == 0U)
  {
    buf[(*index)++] = '0';
    return;
  }

  while((magnitude > 0U) && (count < sizeof(digits)))
  {
    digits[count++] = (char)('0' + (magnitude % 10U));
    magnitude /= 10U;
  }

  while(count > 0U)
  {
    buf[(*index)++] = digits[--count];
  }
}

static int16_t Display_RadToDeg(float rad)
{
  int32_t value;

  if(rad >= 0.0f)
  {
    value = (int32_t)(rad * 57.2957795f + 0.5f);
  }
  else
  {
    value = (int32_t)(rad * 57.2957795f - 0.5f);
  }

  if(value > 999)
  {
    value = 999;
  }
  else if(value < -999)
  {
    value = -999;
  }

  return (int16_t)value;
}

static void Display_MakeImu(char *buf, const IMU_Data_TypeDef *imu)
{
  uint8_t i = 0U;

  if((imu == 0) || (imu->ok == 0U))
  {
    buf[i++] = 'I';
    buf[i++] = ':';
    buf[i++] = '-';
    buf[i++] = '-';
    buf[i] = '\0';
    return;
  }

  buf[i++] = 'R';
  buf[i++] = ':';
  Display_AppendInt(buf, &i, Display_RadToDeg(imu->roll));
  buf[i++] = ' ';
  buf[i++] = 'P';
  buf[i++] = ':';
  Display_AppendInt(buf, &i, Display_RadToDeg(imu->pitch));
  buf[i++] = ' ';
  buf[i++] = 'Y';
  buf[i++] = ':';
  Display_AppendInt(buf, &i, Display_RadToDeg(imu->yaw));
  buf[i] = '\0';
}

void Display_Init(void)
{
  LCD_Init();
  LCD_Clear(BLACK);
  BACK_COLOR = BLACK;
  POINT_COLOR = CYAN;
}

static void Display_MakeDateTime(char *buf)
{
  buf[0] = (char)('0' + ((g_tRTC.Year / 1000U) % 10U));
  buf[1] = (char)('0' + ((g_tRTC.Year / 100U) % 10U));
  buf[2] = (char)('0' + ((g_tRTC.Year / 10U) % 10U));
  buf[3] = (char)('0' + (g_tRTC.Year % 10U));
  buf[4] = '-';
  buf[5] = (char)('0' + (g_tRTC.Month / 10U));
  buf[6] = (char)('0' + (g_tRTC.Month % 10U));
  buf[7] = '-';
  buf[8] = (char)('0' + (g_tRTC.Day / 10U));
  buf[9] = (char)('0' + (g_tRTC.Day % 10U));
  buf[10] = ' ';
  buf[11] = (char)('0' + (g_tRTC.Hour / 10U));
  buf[12] = (char)('0' + (g_tRTC.Hour % 10U));
  buf[13] = ':';
  buf[14] = (char)('0' + (g_tRTC.Min / 10U));
  buf[15] = (char)('0' + (g_tRTC.Min % 10U));
  buf[16] = '\0';
}

static void Display_MakeSoil(char *buf, uint8_t pct, uint8_t ok, uint8_t do_level)
{
  uint8_t i = 0U;

  buf[i++] = 'S';
  buf[i++] = ':';
  if(ok == 0U)
  {
    buf[i++] = '-';
    buf[i++] = '-';
  }
  else if(pct >= 100U)
  {
    buf[i++] = '1';
    buf[i++] = '0';
    buf[i++] = '0';
  }
  else
  {
    buf[i++] = (char)('0' + (pct / 10U));
    buf[i++] = (char)('0' + (pct % 10U));
  }
  buf[i++] = '%';
  buf[i++] = ' ';
  buf[i++] = 'D';
  buf[i++] = ':';
  buf[i++] = (ok != 0U) ? (char)('0' + ((do_level != 0U) ? 1 : 0)) : '-';
  buf[i] = '\0';
}

void Display_Update(uint16_t mv, uint8_t temp, uint8_t humi, uint16_t lux,
                    uint8_t dht_ok, uint8_t gy30_ok,
                    uint8_t soil_pct, uint8_t soil_ok, uint8_t soil_do,
                    const IMU_Data_TypeDef *imu)
{
  char text[24];
  uint8_t wifi = ESP8266_IsWifiConnected();
  uint8_t tcp = ESP8266_IsConnected();
  uint8_t imu_ok = ((imu != 0) && (imu->ok != 0U)) ? 1U : 0U;

  Display_Line(0, CYAN, "ERTCS V3");

  Display_MakeStatus(text, wifi, tcp, imu_ok);
  if((wifi != 0U) && (tcp != 0U) && (imu_ok != 0U))
  {
    Display_LineSmall(18, GREEN, text);
  }
  else if((wifi != 0U) || (tcp != 0U))
  {
    Display_LineSmall(18, YELLOW, text);
  }
  else
  {
    Display_LineSmall(18, RED, text);
  }

  Display_MakeDateTime(text);
  Display_LineSmall(32, WHITE, text);

  Display_MakeOutputs(text);
  Display_LineSmall(44, WHITE, text);

  Display_MakeVoltageTemp(text, mv, temp);
  Display_LineSmall(56, GREEN, text);

  Display_MakeHumidityLux(text, humi, lux);
  Display_LineSmall(68, (dht_ok && gy30_ok) ? CYAN : GRAY, text);

  Display_MakeSoil(text, soil_pct, soil_ok, soil_do);
  Display_LineSmall(80, (soil_ok != 0U) ? GREEN : GRAY, text);

  Display_MakeImu(text, imu);
  Display_LineSmall(92, (imu_ok != 0U) ? CYAN : GRAY, text);
}
