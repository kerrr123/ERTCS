#include "stm32f10x.h"
#include "user_json.h"
#include "user_board.h"
#include "user_usart.h"

/***************************************************************************
 * 描  述 : 从JSON字符串中查找"key":"0~9"字段
 * 入  参 : json - 命令字符串；key - 字段名（不含引号）；value - 解析结果
 * 返回值 : TRUE - 找到并解析成功；FALSE - 未找到或值无效
 **************************************************************************/
uint8_t Json_GetSwitch(const char *json, const char *key, uint8_t *value)
{
  const char *p = json;

  while(*p != '\0')
  {
    if(*p == '"')
    {
      const char *k = p + 1;
      const char *q = key;

      while((*q != '\0') && (*k == *q))
      {
        k++;
        q++;
      }

      if((*q == '\0') && (*k == '"'))
      {
        const char *v = k + 1;

        while((*v == ' ') || (*v == '\t')) v++;
        if(*v == ':')
        {
          v++;
          while((*v == ' ') || (*v == '\t')) v++;
          if(*v == '"') v++;

          if((*v >= '0') && (*v <= '9'))
          {
            *value = (uint8_t)(*v - '0');
            return TRUE;
          }
          return FALSE;
        }
      }
    }
    p++;
  }
  return FALSE;
}

/***************************************************************************
 * 描  述 : 通过串口1回显当前三路输出状态
 **************************************************************************/
static void Json_SendStatus(void)
{
  USART1_SendStr((uint8_t *)"{\"led\":\"");
  USART1_SendByte((uint8_t)('0' + Board_GetLed()));
  USART1_SendStr((uint8_t *)"\",\"fan\":\"");
  USART1_SendByte((uint8_t)('0' + Board_GetFan()));
  USART1_SendStr((uint8_t *)"\",\"buz\":\"");
  USART1_SendByte((uint8_t)('0' + Board_GetBuz()));
  USART1_SendStr((uint8_t *)"\"}\r\n");
}

/***************************************************************************
 * 描  述 : 解析并执行一帧JSON命令，然后回显当前状态
 *          输入示例：{"led":"1","fan":"2","buz":"0"}
 *          fan：0-停止，1-正转，2-反转
 **************************************************************************/
void Json_CommandProcess(const uint8_t *cmd)
{
  uint8_t value;

  if((Json_GetSwitch((const char *)cmd, "led", &value) == TRUE) && (value <= 1))
  {
    Board_SetLed(value);
  }
  if((Json_GetSwitch((const char *)cmd, "fan", &value) == TRUE) && (value <= 2))
  {
    Board_SetFan(value);
  }
  if((Json_GetSwitch((const char *)cmd, "buz", &value) == TRUE) && (value <= 1))
  {
    Board_SetBuz(value);
  }

  Json_SendStatus();
}
