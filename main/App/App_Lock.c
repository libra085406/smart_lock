#include "App/App_Lock.h"
#include "App/App_Input.h"

#include <string.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "Dri/Dri_NVS.h"
#include "Inf/Inf_BDR6120.h"
#include "Inf/Inf_WS2812.h"
#include "Inf/Inf_WTN6170.h"

static const char *TAG = "APP_LOCK";

/* ==================== 特殊管理指令定义 ==================== */
#define CMD_REG_ADMIN "00" // 00#: 注册管理员
#define CMD_DEL_ADMIN "01" // 01#: 删除管理员
#define CMD_REG_USER "10"  // 10#: 注册普通用户
#define CMD_DEL_USER "11"  // 11#: 删除普通用户
#define CMD_DEL_ALL "99"   // 99#: 清空所有账号

/* 密码长度约束（NVS Key 最大支持 15 字节） */
#define LOCK_PWD_BUF_SIZE 16 // 最多存 15 位密码 + 1 位 '\0'
#define LOCK_PWD_MIN_LEN 6   // 密码最短位数限制

/* ==================== 内部私有函数声明 ==================== */
static bool Auth_VerifyAdmin(void);
static Com_Status Input_PwdDoubleCheck(char *out_pwd, uint8_t max_len);
static void Feedback_ShowAndOff(uint8_t color[], uint32_t hold_ms);

static void Process_RegAdmin(void);
static void Process_DelAdmin(void);
static void Process_RegUser(void);
static void Process_DelUser(void);
static void Process_DelAll(void);
static void Process_Unlock(const char *pwd);

/* ==================== 对外指令总路由 ==================== */
void App_Lock_CmdHandler(const char *cmd)
{
    if (cmd == NULL || strlen(cmd) == 0)
    {
        ESP_LOGW(TAG, "无效指令: NULL or empty!");
        return;
    }

    if (strcmp(cmd, CMD_REG_ADMIN) == 0)
    {
        ESP_LOGI(TAG, "进入注册管理员流程");
        Process_RegAdmin();
    }
    else if (strcmp(cmd, CMD_DEL_ADMIN) == 0)
    {
        ESP_LOGI(TAG, "进入删除管理员流程");
        Process_DelAdmin();
    }
    else if (strcmp(cmd, CMD_REG_USER) == 0)
    {
        ESP_LOGI(TAG, "进入注册普通用户流程");
        Process_RegUser();
    }
    else if (strcmp(cmd, CMD_DEL_USER) == 0)
    {
        ESP_LOGI(TAG, "进入删除普通用户流程");
        Process_DelUser();
    }
    else if (strcmp(cmd, CMD_DEL_ALL) == 0)
    {
        ESP_LOGI(TAG, "进入清空所有账号流程");
        Process_DelAll();
    }
    else
    {
        ESP_LOGI(TAG, "执行普通密码开锁校验");
        Process_Unlock(cmd);
    }
}

/* ==================== 通用辅助子流程 ==================== */

/**
 * @brief 管理员身份鉴权（供 01#、10#、11#、99# 高危操作复用）
 * @return true  管理员密码校验通过
 * @return false 管理员不存在 / 输入取消超时 / 密码不匹配
 */
static bool Auth_VerifyAdmin(void)
{
    if (Dri_NVS_KeyExists("admin") != ESP_OK)
    {
        ESP_LOGW(TAG, "无管理员账号，请先注册!");
        sayWithoutInt();
        sayIllegalOperation();
        Feedback_ShowAndOff(red, 800);
        return false;
    }

    ESP_LOGW(TAG, "危险操作，请输入管理员密码进行提权");
    sayWithoutInt();
    sayInputAdminPassword();

    char admin_input[LOCK_PWD_BUF_SIZE] = {0};
    Com_Status status = App_Input_ReadString(admin_input, sizeof(admin_input));
    if (status != Com_OK)
    {
        if (status == Com_ERROR)
        {
            sayIllegalOperation();
        }
        Inf_WS2812_LightAllKeyLeds(black); // 退出前必须熄灭残留背光
        ESP_LOGW(TAG, "输入超时或取消，管理员验证中止");
        return false;
    }

    char saved_admin_pwd[LOCK_PWD_BUF_SIZE] = {0};
    esp_err_t err = Dri_NVS_ReadString("admin", saved_admin_pwd, sizeof(saved_admin_pwd));
    if (err == ESP_OK && strcmp(admin_input, saved_admin_pwd) == 0)
    {
        ESP_LOGI(TAG, "管理员鉴权通过!");
        sayWithoutInt();
        sayVerifySucc();
        Feedback_ShowAndOff(green, 1000);
        return true;
    }
    else
    {
        ESP_LOGW(TAG, "管理员密码错误，鉴权失败!");
        sayWithoutInt();
        sayPasswordVerifyFail();
        Feedback_ShowAndOff(red, 1000);
        return false;
    }
}

/**
 * @brief 引导用户连续输入两次密码并校验长度与一致性（供 00#、10# 注册流程复用）
 * @param out_pwd 校验通过后输出的最终密码
 * @param max_len out_pwd 缓冲区容量
 * @return Com_OK 校验通过；Com_ERROR 长度不足/两次不一致/取消；Com_TIMEOUT 输入超时
 */
static Com_Status Input_PwdDoubleCheck(char *out_pwd, uint8_t max_len)
{
    char pwd1[LOCK_PWD_BUF_SIZE] = {0};
    char pwd2[LOCK_PWD_BUF_SIZE] = {0};

    // 1. 第一次输入密码（加 sayWithoutInt 防止掐断上一句“验证通过”语音）
    sayWithoutInt();
    sayInputAdminPassword();
    Com_Status status = App_Input_ReadString(pwd1, sizeof(pwd1));
    if (status != Com_OK)
    {
        ESP_LOGW(TAG, "第一次密码输入超时或取消");
        if (status == Com_ERROR)
        {
            sayIllegalOperation();
        }
        Inf_WS2812_LightAllKeyLeds(black);
        return status;
    }

    if (strlen(pwd1) < LOCK_PWD_MIN_LEN)
    {
        ESP_LOGW(TAG, "密码长度不足 %d 位!", LOCK_PWD_MIN_LEN);
        sayWithoutInt();
        saySetFail();
        Feedback_ShowAndOff(red, 1000);
        return Com_ERROR;
    }
    ESP_LOGD(TAG, "第一次输入密码: %s", pwd1);

    // 2. 第二次确认密码
    sayWithoutInt();
    sayInputAdminPasswordAgain();
    status = App_Input_ReadString(pwd2, sizeof(pwd2));
    if (status != Com_OK)
    {
        ESP_LOGW(TAG, "第二次密码输入超时或取消");
        if (status == Com_ERROR)
        {
            sayIllegalOperation();
        }
        Inf_WS2812_LightAllKeyLeds(black);
        return status;
    }
    ESP_LOGD(TAG, "第二次输入密码: %s", pwd2);

    // 3. 比对一致性并安全拷贝
    if (strcmp(pwd1, pwd2) == 0)
    {
        strncpy(out_pwd, pwd1, max_len);
        out_pwd[max_len - 1] = '\0';
        Inf_WS2812_LightAllKeyLeds(black);
        return Com_OK;
    }
    else
    {
        ESP_LOGW(TAG, "两次输入密码不一致!");
        sayWithoutInt();
        saySetFail();
        Feedback_ShowAndOff(red, 1000);
        return Com_ERROR;
    }
}

/**
 * @brief 统一的键盘全灯状态反馈（亮灯保持指定时间后自动熄灭）
 */
static void Feedback_ShowAndOff(uint8_t color[], uint32_t hold_ms)
{
    Inf_WS2812_LightAllKeyLeds(color);
    vTaskDelay(pdMS_TO_TICKS(hold_ms));
    Inf_WS2812_LightAllKeyLeds(black);
}

/* ==================== 6 大核心业务流程 ==================== */

/**
 * @brief 00# 注册管理员账号（NVS 中以 "admin" 为 Key，密码为 Value）
 */
static void Process_RegAdmin(void)
{
    if (Dri_NVS_KeyExists("admin") == ESP_OK)
    {
        ESP_LOGW(TAG, "管理员已存在，禁止重复注册!");
        sayIllegalOperation();
        Feedback_ShowAndOff(red, 1000);
        return;
    }

    char new_pwd[LOCK_PWD_BUF_SIZE] = {0};
    if (Input_PwdDoubleCheck(new_pwd, sizeof(new_pwd)) != Com_OK)
    {
        return;
    }

    if (Dri_NVS_WriteString("admin", new_pwd) == ESP_OK)
    {
        ESP_LOGI(TAG, "管理员注册成功!");
        sayWithoutInt();
        saySetSucc();
        Feedback_ShowAndOff(green, 1000);
    }
    else
    {
        ESP_LOGE(TAG, "管理员写入 NVS 失败!");
        sayWithoutInt();
        saySetFail();
        Feedback_ShowAndOff(red, 1000);
    }
}

/**
 * @brief 01# 删除管理员账号
 */
static void Process_DelAdmin(void)
{
    if (!Auth_VerifyAdmin())
    {
        return;
    }

    if (Dri_NVS_DeleteKey("admin") == ESP_OK)
    {
        ESP_LOGI(TAG, "管理员删除成功!");
        sayWithoutInt();
        sayDelSucc();
        Feedback_ShowAndOff(green, 1000);
    }
    else
    {
        ESP_LOGE(TAG, "管理员删除失败!");
        sayWithoutInt();
        sayDelFail();
        Feedback_ShowAndOff(red, 1000);
    }
}

/**
 * @brief 10# 注册普通用户账号（直接以用户密码为 NVS Key，实现 O(1) 存在性查重与开锁检索）
 */
static void Process_RegUser(void)
{
    if (!Auth_VerifyAdmin())
    {
        return;
    }

    char user_pwd[LOCK_PWD_BUF_SIZE] = {0};
    if (Input_PwdDoubleCheck(user_pwd, sizeof(user_pwd)) != Com_OK)
    {
        return;
    }

    if (Dri_NVS_KeyExists(user_pwd) == ESP_OK)
    {
        ESP_LOGW(TAG, "该用户密码已存在!");
        sayIllegalOperation();
        Feedback_ShowAndOff(red, 1000);
        return;
    }

    // nvs_set_str 不允许传 NULL，Value 传入空字符串 "" 占位
    if (Dri_NVS_WriteString(user_pwd, "") == ESP_OK)
    {
        ESP_LOGI(TAG, "普通用户注册成功!");
        sayWithoutInt();
        sayAddSucc();
        Feedback_ShowAndOff(green, 1000);
    }
    else
    {
        ESP_LOGE(TAG, "普通用户写入 NVS 失败!");
        sayWithoutInt();
        sayAddFail();
        Feedback_ShowAndOff(red, 1000);
    }
}

/**
 * @brief 11# 删除指定普通用户密码
 */
static void Process_DelUser(void)
{
    if (!Auth_VerifyAdmin())
    {
        return;
    }

    // TODO: 若 Inf_WTN6170.h 中有“请输入要删除的用户密码”语音宏，可在此处播报引导
    char target_pwd[LOCK_PWD_BUF_SIZE] = {0};
    Com_Status status = App_Input_ReadString(target_pwd, sizeof(target_pwd));
    if (status != Com_OK)
    {
        if (status == Com_ERROR)
        {
            sayIllegalOperation();
        }
        Inf_WS2812_LightAllKeyLeds(black);
        ESP_LOGW(TAG, "输入超时或取消，中止删除用户");
        return;
    }

    if (Dri_NVS_DeleteKey(target_pwd) == ESP_OK)
    {
        ESP_LOGI(TAG, "指定用户删除成功!");
        sayWithoutInt();
        sayDelSucc();
        Feedback_ShowAndOff(green, 1000);
    }
    else
    {
        ESP_LOGW(TAG, "目标密码不存在，删除失败!");
        sayWithoutInt();
        sayDelFail();
        Feedback_ShowAndOff(red, 1000);
    }
}

/**
 * @brief 99# 清空 NVS 命名空间下所有账号（恢复出厂密码状态）
 */
static void Process_DelAll(void)
{
    if (!Auth_VerifyAdmin())
    {
        return;
    }

    if (Dri_NVS_DeleteAll() == ESP_OK)
    {
        ESP_LOGI(TAG, "所有账号已清空!");
        sayWithoutInt();
        sayDelSucc();
        Feedback_ShowAndOff(green, 1000);
    }
    else
    {
        ESP_LOGE(TAG, "清空所有账号失败!");
        sayWithoutInt();
        sayDelFail();
        Feedback_ShowAndOff(red, 1000);
    }
}

/**
 * @brief 校验普通用户密码并驱动 BDR6120 电机开锁
 */
static void Process_Unlock(const char *pwd)
{
    if (Dri_NVS_KeyExists(pwd) == ESP_OK)
    {
        ESP_LOGI(TAG, "密码验证通过，执行开锁!");
        Inf_BDR6120_Unlock();
        sayWithoutInt();
        sayDoorOpen();
        Feedback_ShowAndOff(green, 1000);
    }
    else
    {
        ESP_LOGW(TAG, "密码错误，拒绝开锁!");
        sayWithoutInt();
        sayVerifyFail();
        Feedback_ShowAndOff(red, 1000);
    }
}