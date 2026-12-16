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

#define FP_SAY(voice_call, msg)          \
    do                                   \
    {                                    \
        ESP_LOGI(TAG, "[语音] %s", msg); \
        sayWithoutInt();                 \
        voice_call;                      \
    } while (0)

static void Feedback_ShowAndOff(uint8_t color[], uint32_t hold_ms, const char *color_name)
{
    ESP_LOGI(TAG, "[灯效] 全键盘亮%s (%lu ms)", color_name, (unsigned long)hold_ms);
    Inf_WS2812_LightAllKeyLeds(color);
    vTaskDelay(pdMS_TO_TICKS(hold_ms));
    Inf_WS2812_LightAllKeyLeds(black);
}

void App_FP_SetMode(Fp_Mode_t mode)
{
    s_fp_mode = mode;
}

void App_FP_Process(void)
{
    switch (s_fp_mode)
    {
    case FP_MODE_VERIFY:
        if (Inf_FPM383_IsPressed())
        {
            uint16_t match_id = 0;
            ESP_LOGI(TAG, "[验证模式] 检测到手指按压，开始 1:N 验证");

            if (Inf_FPM383_AutoIdentify(&match_id) == Com_OK)
            {
                ESP_LOGI(TAG, "[验证模式] 验证成功，匹配 ID: %u, 执行开锁", match_id);
                Inf_WS2812_LightAllKeyLeds(green);
                ESP_LOGI(TAG, "[灯效] 全键盘亮绿灯");
                FP_SAY(sayFingerprintVerifySucc(), "指纹验证成功");
                FP_SAY(sayDoorOpen(), "门已开");

                // Inf_BDR6120_Unlock 内部已包含电机动作延时，执行完直接熄灯
                Inf_BDR6120_Unlock();

                Inf_WS2812_LightAllKeyLeds(black);
                ESP_LOGI(TAG, "[灯效] 熄灭全部按键背光");
            }
            else
            {
                ESP_LOGW(TAG, "[验证模式] 指纹验证未通过");
                FP_SAY(sayFingerprintVerifyFail(), "指纹验证失败");
                Feedback_ShowAndOff(red, 1000, "红灯");
            }

            Inf_FPM383_Sleep(); // 无论成功与否，重新休眠并开启唤醒中断
        }
        break;

    case FP_MODE_ENROLL:
    {
        uint8_t empty_id = 0;
        ESP_LOGI(TAG, "[注册模式] 收到 20# 指令，准备录入新指纹");

        Inf_FPM383_DisableIntr(); // 屏蔽唤醒中断，防止按压过程误触发验证

        if (Inf_FPM383_GetMinEmptyID(&empty_id) == Com_OK &&
            Inf_FPM383_AutoEnroll(empty_id) == Com_OK)
        {
            ESP_LOGI(TAG, "[注册模式] 新指纹录入成功，分配 ID: %u", empty_id);
            FP_SAY(sayFingerprintAddSucc(), "指纹添加成功");
            Feedback_ShowAndOff(green, 1000, "绿灯");
        }
        else
        {
            ESP_LOGE(TAG, "[注册模式] 新指纹录入失败或指纹库已满");
            FP_SAY(sayFingerprintAddFail(), "指纹添加失败");
            Feedback_ShowAndOff(red, 1000, "红灯");
        }

        Inf_FPM383_Sleep();
        s_fp_mode = FP_MODE_VERIFY; // 操作结束自动切回日常验证模式
        break;
    }

    case FP_MODE_DELETE:
    {
        uint16_t target_id = 0;
        ESP_LOGI(TAG, "[删除模式] 收到 21# 指令，请放置要删除的手指");

        Inf_FPM383_DisableIntr();

        // AutoIdentify 内部无语音提示，删除模式下需主动提示用户按压目标手指
        FP_SAY(sayPlaceFinger(), "请放置手指");

        if (Inf_FPM383_AutoIdentify(&target_id) == Com_OK &&
            Inf_FPM383_Delete(target_id) == Com_OK)
        {
            ESP_LOGI(TAG, "[删除模式] 已成功删除指纹 ID: %u", target_id);
            FP_SAY(sayDelSucc(), "删除成功");
            Feedback_ShowAndOff(green, 1000, "绿灯");
        }
        else
        {
            ESP_LOGE(TAG, "[删除模式] 识别超时、未匹配或删除失败");
            FP_SAY(sayDelFail(), "删除失败");
            Feedback_ShowAndOff(red, 1000, "红灯");
        }

        Inf_FPM383_Sleep();
        s_fp_mode = FP_MODE_VERIFY;
        break;
    }

    case FP_MODE_EMPTY:
        ESP_LOGI(TAG, "[清空模式] 收到 22# 指令，准备清空指纹库");

        Inf_FPM383_DisableIntr();

        if (Inf_FPM383_Empty() == Com_OK)
        {
            ESP_LOGI(TAG, "[清空模式] 指纹库已全部清空");
            FP_SAY(sayDelSucc(), "删除成功");
            Feedback_ShowAndOff(green, 1000, "绿灯");
        }
        else
        {
            ESP_LOGE(TAG, "[清空模式] 清空指纹库失败");
            FP_SAY(sayDelFail(), "删除失败");
            Feedback_ShowAndOff(red, 1000, "红灯");
        }

        Inf_FPM383_Sleep();
        s_fp_mode = FP_MODE_VERIFY;
        break;

    default:
        ESP_LOGW(TAG, "未知指纹模式: %d, 已重置为验证模式", s_fp_mode);
        s_fp_mode = FP_MODE_VERIFY;
        break;
    }
}