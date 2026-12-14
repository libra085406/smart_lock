#include "App/App_Input.h"

#include <string.h>
#include "freertos/FreeRTOS.h" // 必须放在 task.h 之前
#include "freertos/task.h"
#include "esp_log.h"

#include "Inf/Inf_SC12B.h"
#include "Inf/Inf_WS2812.h"
#include "Inf/Inf_WTN6170.h"

static const char *TAG = "APP_INPUT";

/* 按键扫描周期与超时参数配置（单位：ms / 次数） */
#define KEY_SCAN_PERIOD_MS 15 // 15ms 扫一次，兼顾灵敏跟手与低 CPU 占用
#define KEY_TIMEOUT_COUNT 330 // 330 * 15ms ≈ 5 秒无操作自动超时

Com_Status App_Input_ReadString(char *out_buf, uint8_t max_len)
{
    // TODO 1: 参数合法性校验（防止外部误传 NULL 或 max_len < 2）
    if (out_buf == NULL || max_len < 2)
    {
        ESP_LOGE(TAG, "输入缓冲区参数非法!");
        return Com_ERROR;
    }
    memset(out_buf, 0, max_len); // 并先用 memset 清空 out_buf

    // TODO 2: 定义局部变量：
    uint8_t idx = 0;         // - 当前写入索引 (uint8_t idx = 0)
    Touch_Key key = KEY_NO;  // - 当前按键值   (Touch_Key key = KEY_NO)
    uint16_t no_key_cnt = 0; // - 无按键计数器 (uint16_t no_key_cnt = 0)

    // TODO 3: 进入 while (1) 循环扫描：
    while (1)
    {
        key = Inf_SC12B_GetKeyClick(); // 3.1 调用 Inf_SC12B_GetKeyClick() 获取按键
        if (key == KEY_NO)             // 3.2 如果 key == KEY_NO：
        {
            no_key_cnt++; // - no_key_cnt++
            if (no_key_cnt >= KEY_TIMEOUT_COUNT)
            {
                ESP_LOGE(TAG, "两次按键间隔超过 5 秒，自动超时!");
                return Com_TIMEOUT; // - 达到 KEY_TIMEOUT_COUNT 则返回 Com_TIMEOUT
            }
        }
        else // 3.3 如果有按键按下：
        {
            no_key_cnt = 0;                      // - 清零 no_key_cnt
            Inf_WS2812_LightKeyLed(key, purple); // - 优先点亮对应按键灯 Inf_WS2812_LightKeyLed(key, purple)（先亮灯更跟手）
            sayWaterDrop();                      // - 播放按键水滴音 sayWaterDrop()
            switch (key)                         // - switch (key) 分支处理：
            {
            case KEY_SHARP: // * KEY_SHARP: 在 out_buf[idx] 补 '\0'，返回 Com_OK
                out_buf[idx] = '\0';
                ESP_LOGI(TAG, "# 确认键按下, out_buf: %s", out_buf);
                return Com_OK;
                break;
            case KEY_M: // * KEY_M    : 返回 Com_ERROR
                ESP_LOGE(TAG, "M 错误键按下!");
                return Com_ERROR;
                break;
            default: // * KEY_0~9  : 判断 idx < max_len - 1 后，转成字符 (key + '0') 存入 out_buf[idx++]
                if (key >= KEY_0 && key <= KEY_9)
                {
                    if (idx < max_len - 1)
                    {
                        out_buf[idx++] = key + '0';
                    }
                    else
                    {
                        ESP_LOGW(TAG, "输入已达最大长度上限，忽略多余按键!");
                    }
                }
                break;
            }
        }

        // 3.4 循环末尾严格使用 vTaskDelay(pdMS_TO_TICKS(KEY_SCAN_PERIOD_MS))
        vTaskDelay(pdMS_TO_TICKS(KEY_SCAN_PERIOD_MS));
    }
}