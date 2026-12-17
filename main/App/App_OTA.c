#include "App/App_OTA.h"

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_http_client.h"
#include "esp_https_ota.h"

#include "Dri/Dri_Wifi.h"
#include "Inf/Inf_WS2812.h"
#include "Inf/Inf_WTN6170.h"

static const char *TAG = "APP_OTA";

#ifdef CONFIG_ESP_OTA_DEFAULT_URL
#define OTA_DEFAULT_URL CONFIG_ESP_OTA_DEFAULT_URL
#else
#define OTA_DEFAULT_URL "http://192.168.10.168:8080/smart_lock.bin"
#endif

#define OTA_URL_BUF_SIZE 128
#define OTA_LED_HOLD_MS 1000

#define OTA_SAY(voice_call, msg)         \
    do                                   \
    {                                    \
        ESP_LOGI(TAG, "[语音] %s", msg); \
        sayWithoutInt();                 \
        voice_call;                      \
    } while (0)

static void OTA_ShowLedAndOff(uint8_t color[], uint32_t hold_ms, const char *color_name)
{
    ESP_LOGI(TAG, "[灯效] 全键盘亮%s (%lu ms)", color_name, (unsigned long)hold_ms);
    Inf_WS2812_LightAllKeyLeds(color);
    vTaskDelay(pdMS_TO_TICKS(hold_ms));
    Inf_WS2812_LightAllKeyLeds(black);
}

static esp_err_t ota_http_event_handler(esp_http_client_event_t *evt)
{
    switch (evt->event_id)
    {
    case HTTP_EVENT_ERROR:
        ESP_LOGE(TAG, "HTTP 传输发生错误");
        break;
    case HTTP_EVENT_ON_CONNECTED:
        ESP_LOGI(TAG, "已连接到 OTA 固件服务器");
        break;
    case HTTP_EVENT_ON_FINISH:
        ESP_LOGI(TAG, "HTTP 固件数据接收完成");
        break;
    case HTTP_EVENT_DISCONNECTED:
        ESP_LOGI(TAG, "已断开与 OTA 服务器的连接");
        break;
    default:
        break;
    }
    return ESP_OK;
}

void App_OTA_Start(const char *custom_ip)
{
    char url[OTA_URL_BUF_SIZE] = {0};

    /* 1. 拼装固件 URL（蓝牙带了临时 IP 则优先覆盖默认地址） */
    if (custom_ip != NULL && strlen(custom_ip) > 0)
    {
        snprintf(url, sizeof(url), "http://%s:8080/smart_lock.bin", custom_ip);
    }
    else
    {
        strncpy(url, OTA_DEFAULT_URL, sizeof(url) - 1);
    }
    ESP_LOGI(TAG, "准备开始 OTA 升级，目标 URL: %s", url);

    /* 2. 全键盘常亮蓝灯，提示设备进入联网升级状态 */
    ESP_LOGI(TAG, "[灯效] 全键盘常亮蓝灯（正在联网与下载固件）");
    Inf_WS2812_LightAllKeyLeds(blue);

    /* 3. 按需拉起 Wi-Fi 连接热点或路由器 */
    if (Dri_Wifi_Connect() != Com_OK)
    {
        ESP_LOGE(TAG, "Wi-Fi 连接失败，中止 OTA");
        OTA_SAY(sayOperateFail(), "操作失败(Wi-Fi连接失败)");
        OTA_ShowLedAndOff(red, OTA_LED_HOLD_MS, "红灯");
        Dri_Wifi_Disconnect();
        return;
    }

    /* 4. 执行明文 HTTP OTA 下载并写入空闲 OTA 分区 */
    esp_http_client_config_t http_cfg = {
        .url = url,
        .event_handler = ota_http_event_handler,
        .keep_alive_enable = true,
        .timeout_ms = 5000,
        .buffer_size = 4096, // 增大 HTTP 接收缓冲，提升 OTA 下载与写 Flash 吞吐
    };
    esp_https_ota_config_t ota_cfg = {
        .http_config = &http_cfg,
    };

    esp_err_t ret = esp_https_ota(&ota_cfg);
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "OTA 固件写入成功，即将重启切换到新分区...");
        OTA_SAY(sayOperateSucc(), "操作成功(即将重启)");
        OTA_ShowLedAndOff(green, OTA_LED_HOLD_MS, "绿灯");
        esp_restart();
    }
    else
    {
        ESP_LOGE(TAG, "OTA 升级失败: %s", esp_err_to_name(ret));
        OTA_SAY(sayOperateFail(), "操作失败(OTA下载或写入异常)");
        OTA_ShowLedAndOff(red, OTA_LED_HOLD_MS, "红灯");
        Dri_Wifi_Disconnect(); // 失败时关掉 Wi-Fi，恢复日常 BLE 待机
    }
}