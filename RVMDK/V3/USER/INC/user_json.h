#ifndef __USER_JSON_H
#define __USER_JSON_H

#include "stm32f10x.h"

/* 从JSON字符串中查找 "key":"0~9" 字段 */
uint8_t Json_GetSwitch(const char *json, const char *key, uint8_t *value);

/* 解析并执行一帧JSON命令，然后回显当前状态
 * fan：0-停止，1-正转，2-反转 */
void Json_CommandProcess(const uint8_t *cmd);

#endif
