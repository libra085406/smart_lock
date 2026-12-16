#include "App/App_FP.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "Inf/Inf_FPM383.h"
#include "Inf/Inf_BDR6120.h"
#include "Inf/Inf_WS2812.h"
#include "Inf/Inf_WTN6170.h"

static const char *TAG = "APP_FP";
static volatile Fp_Mode_t s_fp_mode = FP_MODE_VERIFY;

void App_FP_SetMode(Fp_Mode_t mode)
{
    s_fp_mode = mode;
}

void App_FP_Process(void)
{
    switch (s_fp_mode)
    {
    case FP_MODE_VERIFY:
        // 平时只在检测到手指按压时打印，避免 50ms 周期刷屏
        if (Inf_FPM383_IsPressed())
        {
            ESP_LOGI(TAG, "[验证模式] 检测到手指按压，准备执行 1:N 验证 (TODO)");
            // TODO: 1:N 验证 -> 开锁/声光反馈
            Inf_FPM383_Sleep(); // 重新休眠并打开中断，方便继续测试下一次按压
        }
        break;

    case FP_MODE_ENROLL:
        ESP_LOGI(TAG, "[注册模式] 收到 20# 切换指令，准备录入新指纹 (TODO)");
        // TODO: 关中断 -> 找空 ID -> AutoEnroll -> 反馈 -> Sleep
        s_fp_mode = FP_MODE_VERIFY;
        break;

    case FP_MODE_DELETE:
        ESP_LOGI(TAG, "[删除模式] 收到 21# 切换指令，准备删除指定指纹 (TODO)");
        // TODO: 关中断 -> AutoIdentify 拿 ID -> Delete -> 反馈 -> Sleep
        s_fp_mode = FP_MODE_VERIFY;
        break;

    case FP_MODE_EMPTY:
        ESP_LOGI(TAG, "[清空模式] 收到 22# 指令，准备清空指纹库 (TODO)");
        // TODO: 关中断 -> Inf_FPM383_Empty() -> 成功绿灯+sayDelSucc / 失败红灯+sayDelFail -> Sleep
        s_fp_mode = FP_MODE_VERIFY;
        break;

    default:
        ESP_LOGW(TAG, "未知指纹模式: %d, 已重置为验证模式", s_fp_mode);
        s_fp_mode = FP_MODE_VERIFY;
        break;
    }
}