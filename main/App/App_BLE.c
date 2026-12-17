#include "App/App_BLE.h"
#include "App/App_OTA.h"

#include <string.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"

#include "Dri/Dri_NVS.h"
#include "Dri/Dri_BLE.h"
#include "Inf/Inf_BDR6120.h"
#include "Inf/Inf_WS2812.h"
#include "Inf/Inf_WTN6170.h"

static const char *TAG = "APP_BLE";

/* ==================== 常量与宏定义 ==================== */
#define BLE_MSG_MAX_LEN 64  // 单条蓝牙指令最大字节数
#define BLE_QUEUE_LEN 4     // 接收队列深度
#define BLE_LED_HOLD_MS 800 // 默认状态灯效保持时间（ms）

#define NVS_KEY_ADMIN "admin" // 与 App_Lock.c 保持一致的管理员 Key
#define BLE_PWD_BUF_SIZE 16   // 密码缓冲区大小（NVS Key 最长 15 字节 + '\0'）
#define BLE_PWD_MIN_LEN 6     // 密码最短位数限制

/* 语音 + 日志同步封装 */
#define BLE_SAY(voice_call, msg)         \
    do                                   \
    {                                    \
        ESP_LOGI(TAG, "[语音] %s", msg); \
        sayWithoutInt();                 \
        voice_call;                      \
    } while (0)

/* ==================== 内部类型与静态变量 ==================== */
typedef struct
{
    uint8_t data[BLE_MSG_MAX_LEN]; // 存放补齐 '\0' 后的指令字符串
    uint16_t len;                  // 有效数据长度
} Ble_Msg_t;

static QueueHandle_t s_ble_queue = NULL;

/* ==================== 内部私有函数声明 ==================== */
static void App_BLE_HandleCmd(const char *raw_cmd);

static void BLE_ProcessAddPwd(const char *admin_pwd, const char *target_pwd);
static void BLE_ProcessDelPwd(const char *target_pwd);
static void BLE_ProcessUnlock(const char *admin_pwd, const char *target_pwd);

static void BLE_ShowLedAndOff(uint8_t color[], uint32_t hold_ms, const char *color_name);
static bool BLE_VerifyAdmin(const char *input_admin_pwd);
static bool BLE_IsValidUserPwd(const char *pwd);

/* ==================== 对外接口与回调实现 ==================== */

void App_BLE_Init(void)
{
    s_ble_queue = xQueueCreate(BLE_QUEUE_LEN, sizeof(Ble_Msg_t));
    if (s_ble_queue == NULL)
    {
        ESP_LOGE(TAG, "创建 BLE 消息队列失败");
        return;
    }

    // 队列就绪后再启动底层 BLE 协议栈，防止启动瞬间收到回调时队列未初始化
    Dri_BLE_Init();
}

void App_BLE_Process(void)
{
    if (s_ble_queue == NULL)
    {
        vTaskDelay(pdMS_TO_TICKS(100)); // 防御：队列未初始化时让出 CPU
        return;
    }

    Ble_Msg_t msg;
    if (xQueueReceive(s_ble_queue, &msg, portMAX_DELAY) == pdTRUE)
    {
        ESP_LOGI(TAG, "收到蓝牙指令 (%u bytes): %s", msg.len, (char *)msg.data);
        App_BLE_HandleCmd((const char *)msg.data);
    }
}

/**
 * @brief 覆盖 Dri_BLE.c 中的 weak 回调函数（运行在蓝牙协议栈上下文，快进快出）
 * @param data    手机发来的原始字节流（无 '\0' 结束符）
 * @param dataLen 数据长度
 */
void App_Communication_RecvDataCb(uint8_t *data, uint16_t dataLen)
{
    if (s_ble_queue == NULL || data == NULL || dataLen == 0)
    {
        return;
    }

    Ble_Msg_t msg = {0};
    uint16_t copy_len = (dataLen < BLE_MSG_MAX_LEN - 1) ? dataLen : (BLE_MSG_MAX_LEN - 1);
    memcpy(msg.data, data, copy_len);
    msg.data[copy_len] = '\0';
    msg.len = copy_len;

    if (xQueueSend(s_ble_queue, &msg, 0) != pdTRUE)
    {
        ESP_LOGW(TAG, "BLE 接收队列已满，丢弃本次指令");
    }
}

/* ==================== 指令总路由 ==================== */

/**
 * @brief 解析完整蓝牙报文并按指令码分发业务
 *        报文格式：<管理员密码>+<指令码>[+<目标密码>]
 *        示例：123456+1+888888 / 123456+4
 */
static void App_BLE_HandleCmd(const char *raw_cmd)
{
    if (raw_cmd == NULL)
    {
        return;
    }

    char buf[BLE_MSG_MAX_LEN] = {0};
    strncpy(buf, raw_cmd, sizeof(buf) - 1);

    /* 1. 拆出管理员密码（同时拦截 "+1+888888" 这类空管理员密码） */
    char *p1 = strchr(buf, '+');
    if (p1 == NULL || p1 == buf)
    {
        ESP_LOGW(TAG, "指令格式错误(缺少第 1 个 '+' 或管理员密码为空): %s", raw_cmd);
        BLE_SAY(sayIllegalOperation(), "非法操作");
        BLE_ShowLedAndOff(red, BLE_LED_HOLD_MS, "红灯");
        return;
    }
    *p1 = '\0';

    /* 2. 拆出可选的目标密码字段（兼容 "123456+4" 这类 2 段式指令） */
    char *cmd_str = p1 + 1;
    char *p2 = strchr(cmd_str, '+');
    const char *target_pwd = NULL;
    if (p2 != NULL)
    {
        *p2 = '\0';
        target_pwd = p2 + 1;
    }

    /* 3. 校验指令码必须严格为单个字符 */
    if (strlen(cmd_str) != 1)
    {
        ESP_LOGW(TAG, "指令格式错误(指令码长度非法): %s", raw_cmd);
        BLE_SAY(sayIllegalOperation(), "非法操作");
        BLE_ShowLedAndOff(red, BLE_LED_HOLD_MS, "红灯");
        return;
    }

    const char *admin_pwd = buf;
    char cmd_code = cmd_str[0];

    /* 4. 统一管理员身份鉴权 */
    if (!BLE_VerifyAdmin(admin_pwd))
    {
        ESP_LOGW(TAG, "管理员身份验证失败: %s", admin_pwd);
        BLE_SAY(sayPasswordVerifyFail(), "密码错误");
        BLE_ShowLedAndOff(red, BLE_LED_HOLD_MS, "红灯");
        return;
    }

    /* 5. 指令路由分发 */
    switch (cmd_code)
    {
    case '1': // 添加普通用户密码
        BLE_ProcessAddPwd(admin_pwd, target_pwd);
        break;

    case '2': // 删除普通用户密码
        BLE_ProcessDelPwd(target_pwd);
        break;

    case '3': // 验证密码并远程开锁
        BLE_ProcessUnlock(admin_pwd, target_pwd);
        break;

    case '4': // 预留：触发 OTA 远程升级（手机发送 "<管理员密码>+4"）
        ESP_LOGI(TAG, "收到蓝牙 OTA 升级指令 (TODO: 接入 App_OTA_Start)");
        App_OTA_Start(target_pwd);
        break;

    default:
        ESP_LOGW(TAG, "未知蓝牙指令码: '%c'", cmd_code);
        BLE_SAY(sayIllegalOperation(), "非法操作");
        BLE_ShowLedAndOff(red, BLE_LED_HOLD_MS, "红灯");
        break;
    }
}

/* ==================== 具体业务处理实现 ==================== */

/**
 * @brief 指令 '1'：蓝牙添加普通用户密码
 */
static void BLE_ProcessAddPwd(const char *admin_pwd, const char *target_pwd)
{
    if (!BLE_IsValidUserPwd(target_pwd))
    {
        ESP_LOGW(TAG, "用户密码格式错误: %s", target_pwd ? target_pwd : "(null)");
        BLE_SAY(sayIllegalOperation(), "非法操作");
        BLE_ShowLedAndOff(red, BLE_LED_HOLD_MS, "红灯");
        return;
    }

    if (strcmp(target_pwd, admin_pwd) == 0 || Dri_NVS_KeyExists(target_pwd) == ESP_OK)
    {
        ESP_LOGW(TAG, "用户密码已存在或与管理员密码重复: %s", target_pwd);
        BLE_SAY(sayPasswordAddFail(), "密码添加失败(已存在)");
        BLE_ShowLedAndOff(red, BLE_LED_HOLD_MS, "红灯");
        return;
    }

    if (Dri_NVS_WriteString(target_pwd, "") == ESP_OK)
    {
        ESP_LOGI(TAG, "用户密码添加成功: %s", target_pwd);
        BLE_SAY(sayPasswordAddSucc(), "密码添加成功");
        BLE_ShowLedAndOff(green, BLE_LED_HOLD_MS, "绿灯");
    }
    else
    {
        ESP_LOGE(TAG, "用户密码写入 NVS 失败: %s", target_pwd);
        BLE_SAY(sayPasswordAddFail(), "密码添加失败");
        BLE_ShowLedAndOff(red, BLE_LED_HOLD_MS, "红灯");
    }
}

/**
 * @brief 指令 '2'：蓝牙删除指定普通用户密码
 */
static void BLE_ProcessDelPwd(const char *target_pwd)
{
    if (!BLE_IsValidUserPwd(target_pwd))
    {
        ESP_LOGW(TAG, "待删除密码格式非法或为保留字: %s", target_pwd ? target_pwd : "(null)");
        BLE_SAY(sayIllegalOperation(), "非法操作");
        BLE_ShowLedAndOff(red, BLE_LED_HOLD_MS, "红灯");
        return;
    }

    if (Dri_NVS_DeleteKey(target_pwd) == ESP_OK)
    {
        ESP_LOGI(TAG, "用户密码删除成功: %s", target_pwd);
        BLE_SAY(sayDelSucc(), "删除成功");
        BLE_ShowLedAndOff(green, BLE_LED_HOLD_MS, "绿灯");
    }
    else
    {
        ESP_LOGW(TAG, "用户密码删除失败(可能不存在): %s", target_pwd);
        BLE_SAY(sayDelFail(), "删除失败");
        BLE_ShowLedAndOff(red, BLE_LED_HOLD_MS, "红灯");
    }
}

/**
 * @brief 指令 '3'：校验密码（支持普通用户与管理员密码）并执行远程开锁
 */
static void BLE_ProcessUnlock(const char *admin_pwd, const char *target_pwd)
{
    if (BLE_IsValidUserPwd(target_pwd) &&
        (Dri_NVS_KeyExists(target_pwd) == ESP_OK || strcmp(target_pwd, admin_pwd) == 0))
    {
        ESP_LOGI(TAG, "蓝牙密码校验通过 (%s)，执行开锁", target_pwd);
        Inf_WS2812_LightAllKeyLeds(green);
        ESP_LOGI(TAG, "[灯效] 全键盘亮绿灯");
        BLE_SAY(sayPasswordVerifySucc(), "密码验证成功");
        BLE_SAY(sayDoorOpen(), "门已开");

        // 电机开锁动作内部自带延时，执行完直接熄灯
        Inf_BDR6120_Unlock();

        Inf_WS2812_LightAllKeyLeds(black);
        ESP_LOGI(TAG, "[灯效] 熄灭全部按键背光");
    }
    else
    {
        ESP_LOGW(TAG, "蓝牙开锁密码校验失败: %s", target_pwd ? target_pwd : "(null)");
        BLE_SAY(sayPasswordVerifyFail(), "密码验证失败");
        BLE_ShowLedAndOff(red, BLE_LED_HOLD_MS, "红灯");
    }
}

/* ==================== 通用辅助函数实现 ==================== */

/**
 * @brief 全键盘状态灯反馈（亮指定颜色灯 -> 延时 -> 熄灯）
 */
static void BLE_ShowLedAndOff(uint8_t color[], uint32_t hold_ms, const char *color_name)
{
    ESP_LOGI(TAG, "[灯效] 全键盘亮%s (%lu ms)", color_name, (unsigned long)hold_ms);
    Inf_WS2812_LightAllKeyLeds(color);
    vTaskDelay(pdMS_TO_TICKS(hold_ms));
    Inf_WS2812_LightAllKeyLeds(black);
}

/**
 * @brief 校验手机发来的管理员密码是否与 NVS 中存储的 "admin" 一致
 * @return true 校验通过；false NVS 无管理员或密码不匹配
 */
static bool BLE_VerifyAdmin(const char *input_admin_pwd)
{
    char saved_admin_pwd[BLE_PWD_BUF_SIZE] = {0};
    if (Dri_NVS_ReadString(NVS_KEY_ADMIN, saved_admin_pwd, sizeof(saved_admin_pwd)) != ESP_OK)
    {
        ESP_LOGW(TAG, "NVS 中尚未设置管理员密码，拒绝蓝牙远程操作");
        return false;
    }
    return (strcmp(input_admin_pwd, saved_admin_pwd) == 0);
}

/**
 * @brief 校验目标用户密码是否合法（防 NULL、过短、超长或与保留字 "admin" 冲突）
 */
static bool BLE_IsValidUserPwd(const char *pwd)
{
    if (pwd == NULL)
    {
        return false;
    }

    size_t len = strlen(pwd);
    if (len < BLE_PWD_MIN_LEN || len >= BLE_PWD_BUF_SIZE)
    {
        return false;
    }

    if (strcmp(pwd, NVS_KEY_ADMIN) == 0)
    {
        return false;
    }

    return true;
}