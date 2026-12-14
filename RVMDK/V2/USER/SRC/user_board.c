#include "stm32f10x.h"
#include "user_board.h"

/* ---------------- 板载输出引脚定义 ---------------- */
#define LED_PORT            GPIOB
#define LED_PIN             GPIO_Pin_15
#define FAN_PORT            GPIOB
#define FAN_PIN             GPIO_Pin_14
#define FAN_REV_PORT        GPIOB
#define FAN_REV_PIN         GPIO_Pin_13
#define BUZ_PORT            GPIOB
#define BUZ_PIN             GPIO_Pin_12

/* 输出有效电平：LED低电平点亮，风扇低电平启动/反转，蜂鸣器低电平响 */
#define LED_ON_LEVEL        0
#define FAN_ON_LEVEL        0
#define FAN_REV_ON_LEVEL    0
#define BUZ_ON_LEVEL        0

static uint8_t s_led = 0;
static uint8_t s_fan = 0;
static uint8_t s_buz = 0;

/***************************************************************************
 * 描  述 : 按有效电平写一个输出引脚
 **************************************************************************/
static void Board_WritePin(GPIO_TypeDef *GPIOx, uint16_t pin, uint8_t on, uint8_t onLevel)
{
  if(on)
  {
    if(onLevel) GPIO_SetBits(GPIOx, pin);
    else        GPIO_ResetBits(GPIOx, pin);
  }
  else
  {
    if(onLevel) GPIO_ResetBits(GPIOx, pin);
    else        GPIO_SetBits(GPIOx, pin);
  }
}

/***************************************************************************
 * 描  述 : 初始化PB15、PB14、PB13、PB12为推挽输出，并全部关闭
 **************************************************************************/
void Board_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStructure;

  RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

  GPIO_InitStructure.GPIO_Pin = LED_PIN | FAN_PIN | FAN_REV_PIN | BUZ_PIN;
  GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
  GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
  GPIO_Init(GPIOB, &GPIO_InitStructure);

  s_led = 0;
  s_fan = 0;
  s_buz = 0;
  Board_WritePin(LED_PORT, LED_PIN, s_led, LED_ON_LEVEL);
  Board_WritePin(FAN_PORT, FAN_PIN, 0, FAN_ON_LEVEL);
  Board_WritePin(FAN_REV_PORT, FAN_REV_PIN, 0, FAN_REV_ON_LEVEL);
  Board_WritePin(BUZ_PORT, BUZ_PIN, s_buz, BUZ_ON_LEVEL);
}

/***************************************************************************
 * 描  述 : 设置LED状态（PB15，低电平点亮）
 **************************************************************************/
void Board_SetLed(uint8_t on)
{
  s_led = (on != 0) ? 1 : 0;
  Board_WritePin(LED_PORT, LED_PIN, s_led, LED_ON_LEVEL);
}

/***************************************************************************
 * 描  述 : 设置风扇状态（0-停止，1-PB14正转，2-PB13反转）
 **************************************************************************/
void Board_SetFan(uint8_t mode)
{
  if(mode > 2)
  {
    return;
  }

  s_fan = mode;

  /* 先关闭两个方向，避免切换瞬间正反转同时导通 */
  Board_WritePin(FAN_PORT, FAN_PIN, 0, FAN_ON_LEVEL);
  Board_WritePin(FAN_REV_PORT, FAN_REV_PIN, 0, FAN_REV_ON_LEVEL);

  if(s_fan == 1)
  {
    Board_WritePin(FAN_PORT, FAN_PIN, 1, FAN_ON_LEVEL);
  }
  else if(s_fan == 2)
  {
    Board_WritePin(FAN_REV_PORT, FAN_REV_PIN, 1, FAN_REV_ON_LEVEL);
  }
}

/***************************************************************************
 * 描  述 : 设置蜂鸣器状态（PB12，低电平响）
 **************************************************************************/
void Board_SetBuz(uint8_t on)
{
  s_buz = (on != 0) ? 1 : 0;
  Board_WritePin(BUZ_PORT, BUZ_PIN, s_buz, BUZ_ON_LEVEL);
}

uint8_t Board_GetLed(void)
{
  return s_led;
}

uint8_t Board_GetFan(void)
{
  return s_fan;
}

uint8_t Board_GetBuz(void)
{
  return s_buz;
}
