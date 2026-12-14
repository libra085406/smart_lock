#ifndef __APP_TASK_H
#define __APP_TASK_H

#include "Com/Com_Debug.h"
#include "Inf/Inf_BDR6120.h"
#include "Inf/Inf_WTN6170.h"
#include "Inf/Inf_SC12B.h"
#include "Inf/Inf_WS2812.h"
#include "Dri/Dri_NVS.h"

/**
 * @brief 初始化所有板级外设驱动与 NVS 存储，并创建 FreeRTOS 业务任务
 */
void App_Task_StartAll_Tasks(void);

#endif