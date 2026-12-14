#include "stm32f10x.h"
#include "user_usart.h"
#include "user_board.h"
#include "user_json.h"
#include "user_iwdg.h"
#include "user_rtc.h"
#include "user_adc.h"
#include "user_dht11.h"
#include "user_gy30.h"
#include "user_imu.h"
#include "user_esp8266.h"
#include "user_display.h"
#include "user_pwr.h"
#include "user_mqtt.h"
#include "user_soil.h"

/* STOP mode keeps IWDG counting on LSI, so the watchdog is disabled while
   the PA1 sleep key is enabled (same policy as V2). */
#define APP_ENABLE_IWDG   0

/***************************************************************************
 * ERTCS V3 main loop:
 *   USART1  : local JSON command/report (19200)
 *   USART2  : ESP8266 AT link to the MQTT broker (115200)
 *   Sensors : PB0 voltage, DHT11, GY-30, IMU, LM393 soil moisture (PA6/PB1)
 *   Outputs : LED PB15, fan PB14/PB13, buzzer PB12
 **************************************************************************/
int main(void)
{
  uint8_t command[USART1_RX_BUF_SIZE];
  uint8_t rtc_ok;
  uint8_t adc_ok;
  uint8_t dht_ok = DHT11_ERROR;
  uint8_t gy30_ok = GY30_ERROR;
  uint8_t link_retry = 0U;
  uint16_t gy30_lux = 0U;
  uint16_t gy30_new = 0U;
  DHT11_Data_TypeDef dht_data = {0, 0, 0, 0, 0};
  DHT11_Data_TypeDef dht_new;
  IMU_Data_TypeDef imu_data;
  Soil_Data_TypeDef soil_data;

  Board_Init();
  USART1_Init();
  MQTT_Init();

  Display_Init();

  DHT11_Init();

  gy30_ok = GY30_Init();

  IMU_Init();
  IMU_GetData(&imu_data);

  adc_ok = ADC1_Init();
  if(adc_ok == TRUE)
  {
    StartADC();
  }

  /* LM393 module: AO -> PA6 (ADC1_IN6), DO -> PB1. */
  Soil_Init();
  soil_data.raw = 0U;
  soil_data.pct = 0U;
  soil_data.do_level = 0U;
  soil_data.ok = 0U;

  rtc_ok = RTC_Init(2018, 1, 1, 0, 0, 0);

  /* Boot diagnostics are queued as MQTT telemetry as well as printed locally. */
  RTC_SendBootInfo(rtc_ok);
  Display_Update(ADC_ReadVoltageMv(), 0, 0, 0, 0, 0, 0, 0, 0, &imu_data);

  /* USART2 ESP8266: connect TCP to the MQTT broker. MQTT_Poll sends CONNECT. */
  (void)ESP8266_Init();

  PWR_KeyInit();

#if APP_ENABLE_IWDG
  IWDG_Init();
#endif

  while(1)
  {
    IWDG_Feed();

    ESP8266_Poll();
    MQTT_Poll();
    IMU_Poll();

    if(PWR_KeyPressed() == 1U)
    {
      PWR_WaitKeyRelease();
      ESP8266_Poll();
      PWR_EnterStop();
      PWR_WaitKeyRelease();
    }

    if(RTC_TakeSecondEvent() == TRUE)
    {
      MQTT_Tick1s();

      /* Reconnect WiFi/TCP to the MQTT broker every 5 seconds when down. */
      if(ESP8266_IsConnected() == 0U)
      {
        if(link_retry > 0U)
        {
          link_retry--;
        }
        if(link_retry == 0U)
        {
          ESP8266_EnsureConnected();
          link_retry = 5U;
        }
      }
      else
      {
        link_retry = 5U;
      }

      MQTT_Poll();

      RTC_ReadClock();
      RTC_SendTimeJson();

      /* DHT11: keep the last valid reading when a read fails. */
      dht_ok = DHT11_ERROR;
      ADC_SetEocInterrupt(0);
      if(DHT11_Read(&dht_new) == DHT11_SUCCESS)
      {
        dht_data = dht_new;
        dht_ok = DHT11_SUCCESS;
      }
      ADC_SetEocInterrupt(1);

      /* GY-30: keep the last valid lux when a read fails. */
      gy30_ok = GY30_ReadLux(&gy30_new);
      if(gy30_ok == GY30_SUCCESS)
      {
        gy30_lux = gy30_new;
      }

      /* LM393 two-pin resistive soil moisture probe on PA6 / PB1. */
      if(Soil_Read(&soil_data) != SOIL_SUCCESS)
      {
        soil_data.ok = 0U;
      }
      Soil_SendJson(&soil_data);

      IMU_GetData(&imu_data);
      Display_Update(ADC_ReadVoltageMv(), dht_data.temp_int, dht_data.humi_int,
                     gy30_lux, dht_ok, gy30_ok,
                     soil_data.pct, soil_data.ok, soil_data.do_level, &imu_data);

      if(adc_ok == TRUE)
      {
        ADC_SendEnvJson(dht_ok, dht_data.temp_int, dht_data.humi_int,
                        gy30_ok, gy30_lux);
      }
    }

    /* Local USART1 commands: JS0/JS1, AT0/AT1 and JSON control. */
    if(USART1_GetCommand(command, (uint16_t)sizeof(command)) == TRUE)
    {
      if(USART1_HandleLocalCommand(command) != TRUE)
      {
        Json_CommandProcess(command);
        IMU_GetData(&imu_data);
        Display_Update(ADC_ReadVoltageMv(), dht_data.temp_int, dht_data.humi_int,
                       gy30_lux, dht_ok, gy30_ok,
                       soil_data.pct, soil_data.ok, soil_data.do_level, &imu_data);
      }
    }
  }
}
