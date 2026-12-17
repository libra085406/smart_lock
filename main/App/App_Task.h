#ifndef __APP_TASK_H
#define __APP_TASK_H

/**
 * @brief 初始化所有板级外设驱动与 NVS 存储，并创建 FreeRTOS 业务任务
 */
void App_Task_StartAll_Tasks(void);

#endif