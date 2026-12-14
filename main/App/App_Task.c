#include "App/App_Task.h"
#include "App/App_Input.h"
#include "App/App_Lock.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

/* 统一初始化阶段需要引入的底层模块 */
#include "Dri/Dri_NVS.h"
#include "Inf/Inf_BDR6120.h"
#include "Inf/Inf_SC12B.h"
#include "Inf/Inf_WS2812.h"
#include "Inf/Inf_WTN6170.h"

static const char *TAG = "APP_TASK"; // 日志标签

#define KEY_TASK_PRIORITY 5
#define KEY_TASK_STACK_SIZE 4096
static TaskHandle_t app_task_key_read;
static void App_Task_Key_Read(void *pvParameters);

void App_Task_StartAll_Tasks()
{
    /* ------------------------ 0.初始化所有外设- Start ------------------------ */
    Inf_BDR6120_Init(); // 初始化BDR6120
    Inf_WTN6170_Init(); // 初始化WTN6170
    Inf_SC12B_Init();   // 初始化SC12B
    Inf_WS2812_Init();  // 初始化WS2812
    Dri_NVS_Init();     // 初始化NVS

    /* ------------------------ 2.创建业务任务- Start ------------------------ */
    // 2.1创建一个读取按键的任务
    xTaskCreate(App_Task_Key_Read,
                "App_Task_Key_Read",
                KEY_TASK_STACK_SIZE,
                NULL,
                KEY_TASK_PRIORITY,
                &app_task_key_read);
}

static void App_Task_Key_Read(void *pvParameters)
{
    // 定义一个存储密码的数组
    uint8_t pwd[100] = {0};
    while (1)
    {
        // 循环等待用户输入的指令
        Com_Status ComStatus = App_Input_ReadString((char *)pwd, 100);
        // 根据返回值状态进行处理
        switch (ComStatus)
        {
        case Com_OK: // 指令以 # 键结束
            ESP_LOGI(TAG, "收到指令,交给 App_Lock_CmdHandler 路由处理!");
            App_Lock_CmdHandler((char *)pwd); // 处理密码
            break;
        case Com_ERROR: // 指令以 M 键结束
            ESP_LOGE(TAG, "指令获取错误!");
            sayIllegalOperation(); // 播放非法操作
            break;
        case Com_TIMEOUT: // 超时
            ESP_LOGE(TAG, "指令获取超时!");
            Inf_WS2812_LightAllKeyLeds(black); // 关闭所有按键灯
            break;
        case Com_OTHER: // 其他错误
            ESP_LOGE(TAG, "其他错误!");
            break;
        default:
            break;
        }
        memset(pwd, 0, sizeof(pwd)); // 清空密码数组
        vTaskDelay(30);
    }
}