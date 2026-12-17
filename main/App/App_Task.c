#include "App/App_Task.h"
#include "App/App_Input.h"
#include "App/App_Lock.h"
#include "App/App_FP.h"
#include "App/App_BLE.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"

#include "Dri/Dri_NVS.h"
#include "Inf/Inf_BDR6120.h"
#include "Inf/Inf_SC12B.h"
#include "Inf/Inf_WS2812.h"
#include "Inf/Inf_WTN6170.h"
#include "Inf/Inf_FPM383.h"
#include "Dri/Dri_Wifi.h"

static const char *TAG = "APP_TASK";

#define INPUT_CMD_BUF_SIZE 16 // 与 NVS Key 最大长度（15 字节 + '\0'）对齐

/* ==================== 任务参数配置 ==================== */
#define KEY_TASK_PRIORITY 5
#define KEY_TASK_STACK_SIZE 4096
static TaskHandle_t app_task_key_read = NULL;
static void App_Task_Key_Read(void *pvParameters);

#define FP_TASK_PRIORITY 5
#define FP_TASK_STACK_SIZE 4096
static TaskHandle_t app_task_fingerprint = NULL;
static void App_Task_Fingerprint(void *pvParameters);

#define BLE_TASK_PRIORITY 5
#define BLE_TASK_STACK_SIZE 4096
static TaskHandle_t app_task_ble = NULL;
static void App_Task_BLE(void *pvParameters);

void App_Task_StartAll_Tasks(void)
{
    /* 0. 全局只安装一次 GPIO 中断服务（供 SC12B、FPM383 等外设共享） */
    ESP_ERROR_CHECK(gpio_install_isr_service(ESP_INTR_FLAG_LEVEL3));

    /* 1. 硬件外设与 NVS 存储初始化 */
    Inf_BDR6120_Init();
    Inf_WTN6170_Init();
    Inf_SC12B_Init();
    Inf_WS2812_Init();
    Dri_NVS_Init();
    Inf_FPM383_Init();
    Inf_FPM383_PrintUsedIDs(); // 等FM383初始化后再打印下那个ID被使用了
    App_BLE_Init();            // 最后初始化 BLE 消息队列与底层协议栈

    /* 2. 创建业务任务 */
    // 2.1 按键采集与指令调度任务
    xTaskCreate(App_Task_Key_Read,
                "App_Task_Key_Read",
                KEY_TASK_STACK_SIZE,
                NULL,
                KEY_TASK_PRIORITY,
                &app_task_key_read);

    // 2.2 指纹识别与管理任务（独占 UART1 / FPM383）
    xTaskCreate(App_Task_Fingerprint,
                "App_Task_Fingerprint",
                FP_TASK_STACK_SIZE,
                NULL,
                FP_TASK_PRIORITY,
                &app_task_fingerprint);

    // 2.3 蓝牙指令解析与执行任务（事件驱动阻塞）
    xTaskCreate(App_Task_BLE,
                "App_Task_BLE",
                BLE_TASK_STACK_SIZE,
                NULL,
                BLE_TASK_PRIORITY,
                &app_task_ble);
}

/* ==================== 业务任务实现 ==================== */

static void App_Task_Key_Read(void *pvParameters)
{
    char cmd_buf[INPUT_CMD_BUF_SIZE] = {0};

    while (1)
    {
        Com_Status status = App_Input_ReadString(cmd_buf, sizeof(cmd_buf));
        switch (status)
        {
        case Com_OK: // 用户按下 '#' 确认输入
            ESP_LOGI(TAG, "收到完整指令，交由 App_Lock_CmdHandler 路由处理");
            App_Lock_CmdHandler(cmd_buf);
            break;

        case Com_ERROR: // 用户按下 'M' 取消输入
            ESP_LOGW(TAG, "输入已取消");
            Inf_WS2812_LightAllKeyLeds(black); // 熄灭按下 'M' 时点亮的背光
            sayIllegalOperation();
            break;

        case Com_TIMEOUT: // 超过 5 秒无操作自动休眠熄灯
            ESP_LOGD(TAG, "按键等待超时，熄灭背光");
            Inf_WS2812_LightAllKeyLeds(black);
            break;

        default:
            ESP_LOGE(TAG, "未知输入状态: %d", status);
            break;
        }

        memset(cmd_buf, 0, sizeof(cmd_buf));
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}

static void App_Task_Fingerprint(void *pvParameters)
{
    while (1)
    {
        App_FP_Process();
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

static void App_Task_BLE(void *pvParameters)
{
    while (1)
    {
        App_BLE_Process();
    }
}