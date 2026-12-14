#ifndef __USER_ADC_H
#define __USER_ADC_H

#include "stm32f10x.h"

//初始化ADC1，PB0作为模拟输入（ADC1通道8）
//返回TRUE表示初始化成功
uint8_t ADC1_Init(void);

//ADC是否初始化成功
uint8_t ADC_IsReady(void);

//启动ADC连续转换
void StartADC(void);

//停止ADC
void StopADC(void);

//读取PB0电压，单位mV
uint16_t ADC_ReadVoltageMv(void);

//使能/关闭ADC的EOC中断，读取DHT11期间临时关闭，避免高频中断干扰时序
void ADC_SetEocInterrupt(uint8_t enable);

//通过串口1发送电压、温湿度、光照合并JSON
void ADC_SendEnvJson(uint8_t dht_ok, uint8_t temp, uint8_t humi, uint8_t gy30_ok, uint16_t lux);

//按需读取额外ADC1通道（用于土壤湿度传感器）
uint16_t ADC_ReadChannel(uint8_t channel);

#endif
