#include "App/App_Input.h"

#include <string.h>
#include "freertos/FreeRTOS.h" // 必须放在 task.h 之前
#include "freertos/task.h"
#include "esp_log.h"

#include "Inf/Inf_SC12B.h"
#include "Inf/Inf_WS2812.h"
#include "Inf/Inf_WTN6170.h"

static const char *TAG = "APP_INPUT";

/* 按键扫描周期与超时参数配置 */
#define KEY_SCAN_PERIOD_MS 15 // 15ms 扫一次，兼顾灵敏跟手与低 CPU 占用
#define KEY_TIMEOUT_COUNT 330 // 330 * 15ms ≈ 5 秒无操作自动超时

Com_Status App_Input_ReadString(char *out_buf, uint8_t max_len)
{
    if (out_buf == NULL || max_len < 2)
    {
        ESP_LOGE(TAG, "输入缓冲区参数非法!");
        return Com_ERROR;
    }
    memset(out_buf, 0, max_len);

    uint8_t idx = 0;
    Touch_Key key = KEY_NO;
    uint16_t no_key_cnt = 0;

    while (1)
    {
        key = Inf_SC12B_GetKeyClick();
        if (key == KEY_NO)
        {
            no_key_cnt++;
            if (no_key_cnt >= KEY_TIMEOUT_COUNT)
            {
                ESP_LOGE(TAG, "两次按键间隔超过 5 秒，自动超时!");
                return Com_TIMEOUT;
            }
        }
        else
        {
            no_key_cnt = 0;
            Inf_WS2812_LightKeyLed(key, purple); // 优先点亮按键背光，保证触控跟手感
            sayWaterDrop();

            switch (key)
            {
            case KEY_SHARP: // '#' 键确认结束，补字符串结束符
                out_buf[idx] = '\0';
                ESP_LOGI(TAG, "# 确认键按下, out_buf: %s", out_buf);
                return Com_OK;

            case KEY_M: // 'M' 键取消当前输入
                ESP_LOGE(TAG, "M 取消键按下!");
                return Com_ERROR;

            default: // 数字键 0~9 追加写入缓冲区（预留 1 字节给 '\0'）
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

        vTaskDelay(pdMS_TO_TICKS(KEY_SCAN_PERIOD_MS));
    }
}