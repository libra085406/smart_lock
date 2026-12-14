#ifndef __INF_BDR6120_H
#define __INF_BDR6120_H

#include "driver/gpio.h"
#include "esp_task.h"

#define BDR6120_INA_PIN GPIO_NUM_5
#define BDR6120_INB_PIN GPIO_NUM_4

// 初始化BDR6120
void Inf_BDR6120_Init(void);

// 电机正转
void Inf_BDR6120_Forward(void);

// 电机反转
void Inf_BDR6120_Backward(void);

// 电机刹车
void Inf_BDR6120_Brake(void);

// 电机开锁
void Inf_BDR6120_Unlock(void);

#endif