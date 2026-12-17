#include "Dri_Wifi.h"

#include <string.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"

#define WIFI_SSID               CONFIG_ESP_WIFI_SSID
#define WIFI_PASS               CONFIG_ESP_WIFI_PASSWORD
#define WIFI_MAX_RETRY          CONFIG_ESP_MAXIMUM_RETRY
#define WIFI_CONNECT_TIMEOUT_MS 15000 // 单次联网最长等待 15 秒，防止卡死业务任务

#define WIFI_SCAN_AUTH_THRESHOLD WIFI_AUTH_WPA2_PSK
#define WIFI_SAE_MODE            WPA3_SAE_PWE_BOTH
#ifdef CONFIG_ESP_WIFI_PW_ID
#define WIFI_H2E_IDENTIFIER CONFIG_ESP_WIFI_PW_ID
#else
#define WIFI_H2E_IDENTIFIER ""
#endif

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT      BIT1

static const char *TAG = "DRI_WIFI";

static EventGroupHandle_t s_wifi_event_group = NULL;
static esp_netif_t *s_sta_netif = NULL;
static bool s_wifi_inited = false;  // 网络栈与 Wi-Fi 驱动是否已完成一次性初始化
static bool s_wifi_started = false; // Wi-Fi 当前是否处于启动状态
static bool s_allow_retry = false;  // 仅在主动连接阶段允许断线重连，防止 Disconnect 触发回连
static int s_retry_num = 0;

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START)
    {
        esp_wifi_connect();
    }
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED)
    {
        if (!s_allow_retry)
        {
            return; // 主动断开或已超时，不再自动重连
        }

        if (s_retry_num < WIFI_MAX_RETRY)
        {
            s_retry_num++;
            ESP_LOGW(TAG, "连接 AP 失败，正在进行第 %d/%d 次重试...", s_retry_num, WIFI_MAX_RETRY);
            esp_wifi_connect();
        }
        else
        {
            ESP_LOGE(TAG, "超过最大重试次数 (%d)，连接失败", WIFI_MAX_RETRY);
            xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
        }
    }
    else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP)
    {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "获取 IP 成功: " IPSTR, IP2STR(&event->ip_info.ip));
        s_retry_num = 0;
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

/**
 * @brief 一次性初始化 TCP/IP 协议栈、事件循环与 Wi-Fi STA 驱动（防重试时重复初始化崩溃）
 */
static Com_Status wifi_init_once(void)
{
    if (s_wifi_inited)
    {
        return Com_OK;
    }

    if (s_wifi_event_group == NULL)
    {
        s_wifi_event_group = xEventGroupCreate();
        if (s_wifi_event_group == NULL)
        {
            ESP_LOGE(TAG, "创建 Wi-Fi 事件组失败");
            return Com_ERROR;
        }
    }

    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
    {
        ESP_LOGE(TAG, "esp_netif_init 失败: %s", esp_err_to_name(err));
        return Com_ERROR;
    }

    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
    {
        ESP_LOGE(TAG, "esp_event_loop_create_default 失败: %s", esp_err_to_name(err));
        return Com_ERROR;
    }

    if (s_sta_netif == NULL)
    {
        s_sta_netif = esp_netif_create_default_wifi_sta();
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&cfg);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "esp_wifi_init 失败 (可能是 BLE+WiFi 共存内存不足): %s", esp_err_to_name(err));
        return Com_ERROR;
    }

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT,
                                                        ESP_EVENT_ANY_ID,
                                                        &wifi_event_handler,
                                                        NULL,
                                                        NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT,
                                                        IP_EVENT_STA_GOT_IP,
                                                        &wifi_event_handler,
                                                        NULL,
                                                        NULL));

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = WIFI_SSID,
            .password = WIFI_PASS,
            .threshold.authmode = WIFI_SCAN_AUTH_THRESHOLD,
            .sae_pwe_h2e = WIFI_SAE_MODE,
            .sae_h2e_identifier = WIFI_H2E_IDENTIFIER,
            .disable_wpa3_compatible_mode = 0,
        },
    };

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));

    s_wifi_inited = true;
    ESP_LOGI(TAG, "Wi-Fi STA 驱动初始化完成");
    return Com_OK;
}

Com_Status Dri_Wifi_Connect(void)
{
    if (wifi_init_once() != Com_OK)
    {
        return Com_ERROR;
    }

    // 每次发起连接前清空上次残留的重试计数与事件位
    s_retry_num = 0;
    s_allow_retry = true;
    xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT);

    ESP_LOGI(TAG, "开始连接 Wi-Fi SSID: %s ...", WIFI_SSID);

    esp_err_t err;
    if (!s_wifi_started)
    {
        err = esp_wifi_start(); // 启动后会触发 WIFI_EVENT_STA_START 自动调用 esp_wifi_connect()
        if (err != ESP_OK)
        {
            ESP_LOGE(TAG, "esp_wifi_start 失败: %s", esp_err_to_name(err));
            s_allow_retry = false;
            return Com_ERROR;
        }
        s_wifi_started = true;
    }
    else
    {
        err = esp_wifi_connect();
        if (err != ESP_OK)
        {
            ESP_LOGE(TAG, "esp_wifi_connect 失败: %s", esp_err_to_name(err));
            s_allow_retry = false;
            return Com_ERROR;
        }
    }

    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group,
                                           WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
                                           pdTRUE,
                                           pdFALSE,
                                           pdMS_TO_TICKS(WIFI_CONNECT_TIMEOUT_MS));
    s_allow_retry = false;

    if (bits & WIFI_CONNECTED_BIT)
    {
        ESP_LOGI(TAG, "已成功连接到 AP: %s", WIFI_SSID);
        return Com_OK;
    }
    else if (bits & WIFI_FAIL_BIT)
    {
        ESP_LOGW(TAG, "连接 AP 失败: %s", WIFI_SSID);
        return Com_ERROR;
    }
    else
    {
        ESP_LOGW(TAG, "连接 AP 超时 (%d ms): %s", WIFI_CONNECT_TIMEOUT_MS, WIFI_SSID);
        return Com_ERROR;
    }
}

void Dri_Wifi_Disconnect(void)
{
    if (!s_wifi_inited || !s_wifi_started)
    {
        return;
    }

    // 先关重连标志，防止 disconnect 触发回调又把 Wi-Fi 连回去
    s_allow_retry = false;
    esp_wifi_disconnect();
    esp_wifi_stop();
    s_wifi_started = false;

    ESP_LOGI(TAG, "Wi-Fi 已断开并关闭");
}