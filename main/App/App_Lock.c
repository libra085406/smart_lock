#include "App/App_Lock.h"
#include "App/App_Input.h"
#include "App/App_FP.h"

#include <string.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_err.h"

#include "Dri/Dri_NVS.h"
#include "Inf/Inf_BDR6120.h"
#include "Inf/Inf_WS2812.h"
#include "Inf/Inf_WTN6170.h"

static const char *TAG = "APP_LOCK";

/* ==================== 特殊管理指令与常量定义 ==================== */
#define CMD_REG_ADMIN "00" // 00#: 注册管理员
#define CMD_DEL_ADMIN "01" // 01#: 删除管理员
#define CMD_REG_USER  "10" // 10#: 注册普通用户
#define CMD_DEL_USER  "11" // 11#: 删除普通用户
#define CMD_REG_FP    "20" // 20#: 注册用户指纹
#define CMD_DEL_FP    "21" // 21#: 删除指定指纹
#define CMD_EMPTY_FP  "22" // 22#: 清空所有指纹
#define CMD_DEL_ALL   "99" // 99#: 清空所有密码账号

#define NVS_KEY_ADMIN     "admin" // 管理员在 NVS 中的固定 Key
#define LOCK_PWD_BUF_SIZE 16      // NVS Key 最大 15 字节 + '\0'
#define LOCK_PWD_MIN_LEN  6       // 密码最短位数限制

// ==================== 语音 + 日志同步封装 ==================== 
/**
 * @brief 统一播报语音并输出串口日志（拆掉扬声器时靠串口查看完整交互流）
 *        统一前置 sayWithoutInt()，避免打断按键音或上一句提示音
 */
#define LOCK_SAY(voice_call, msg)        \
    do                                   \
    {                                    \
        ESP_LOGI(TAG, "[语音] %s", msg); \
        sayWithoutInt();                 \
        voice_call;                      \
    } while (0)

//  ==================== 内部私有函数声明 ==================== 
static bool Auth_VerifyAdmin(void);
static Com_Status Input_PwdDoubleCheck(char *out_pwd, uint8_t max_len, bool is_admin);
static void Handle_InputAbort(Com_Status status, const char *stage);
static void Feedback_ShowAndOff(uint8_t color[], uint32_t hold_ms, const char *color_name);

static void Process_RegAdmin(void);
static void Process_DelAdmin(void);
static void Process_RegUser(void);
static void Process_DelUser(void);
static void Process_RegFp(void);
static void Process_DelFp(void);
static void Process_EmptyFp(void);
static void Process_DelAll(void);
static void Process_Unlock(const char *pwd);

//  ==================== 对外指令总路由 ==================== 
void App_Lock_CmdHandler(const char *cmd)
{
    if (cmd == NULL || strlen(cmd) == 0)
    {
        ESP_LOGW(TAG, "[路由] 收到无效指令 (NULL 或空串)，已忽略");
        return;
    }

    // 调试期打印原始指令；量产发布时可改为仅打印长度以脱敏
    ESP_LOGI(TAG, "========== [路由] 收到指令: \"%s\" (len=%u) ==========", cmd, (unsigned)strlen(cmd));

    if (strcmp(cmd, CMD_REG_ADMIN) == 0)
    {
        ESP_LOGI(TAG, "[路由] -> 00# 注册管理员");
        Process_RegAdmin();
    }
    else if (strcmp(cmd, CMD_DEL_ADMIN) == 0)
    {
        ESP_LOGI(TAG, "[路由] -> 01# 删除管理员");
        Process_DelAdmin();
    }
    else if (strcmp(cmd, CMD_REG_USER) == 0)
    {
        ESP_LOGI(TAG, "[路由] -> 10# 注册普通用户");
        Process_RegUser();
    }
    else if (strcmp(cmd, CMD_DEL_USER) == 0)
    {
        ESP_LOGI(TAG, "[路由] -> 11# 删除普通用户");
        Process_DelUser();
    }
    else if (strcmp(cmd, CMD_REG_FP) == 0)
    {
        ESP_LOGI(TAG, "[路由] -> 20# 注册用户指纹");
        Process_RegFp();
    }
    else if (strcmp(cmd, CMD_DEL_FP) == 0)
    {
        ESP_LOGI(TAG, "[路由] -> 21# 删除指定指纹");
        Process_DelFp();
    }
    else if (strcmp(cmd, CMD_EMPTY_FP) == 0)
    {
        ESP_LOGI(TAG, "[路由] -> 22# 清空所有指纹");
        Process_EmptyFp();
    }
    else if (strcmp(cmd, CMD_DEL_ALL) == 0)
    {
        ESP_LOGI(TAG, "[路由] -> 99# 清空所有密码账号");
        Process_DelAll();
    }
    else
    {
        ESP_LOGI(TAG, "[路由] -> 密码开锁校验");
        Process_Unlock(cmd);
    }

    ESP_LOGI(TAG, "========== [路由] 指令流程结束 ==========");
}

//  ==================== 通用辅助子流程 ==================== 

/**
 * @brief 统一处理输入取消 / 超时的日志、语音与熄灯
 */
static void Handle_InputAbort(Com_Status status, const char *stage)
{
    if (status == Com_ERROR)
    {
        ESP_LOGW(TAG, "[%s] 用户取消输入或触发非法按键", stage);
        LOCK_SAY(sayIllegalOperation(), "非法操作");
    }
    else
    {
        ESP_LOGW(TAG, "[%s] 等待输入超时，中止当前流程", stage);
        LOCK_SAY(sayOperateFail(), "操作失败(输入超时)");
    }
    Inf_WS2812_LightAllKeyLeds(black);
    ESP_LOGI(TAG, "[灯效] 熄灭全部按键背光");
}

/**
 * @brief 管理员身份鉴权（供 01#、10#、11#、20#、21#、22#、99# 高危操作复用）
 */
static bool Auth_VerifyAdmin(void)
{
    if (Dri_NVS_KeyExists(NVS_KEY_ADMIN) != ESP_OK)
    {
        ESP_LOGW(TAG, "[鉴权] NVS 中尚无管理员账号，请先执行 00# 注册");
        LOCK_SAY(sayIllegalOperation(), "非法操作(无管理员)");
        Feedback_ShowAndOff(red, 800, "红灯");
        return false;
    }

    ESP_LOGW(TAG, "[鉴权] 高危操作，等待输入管理员密码...");
    LOCK_SAY(sayVerifyAdmin(), "请验证管理员");
    LOCK_SAY(sayInputAdminPassword(), "请输入管理员密码");

    char admin_input[LOCK_PWD_BUF_SIZE] = {0};
    Com_Status status = App_Input_ReadString(admin_input, sizeof(admin_input));
    if (status != Com_OK)
    {
        if (status == Com_ERROR)
        {
            ESP_LOGW(TAG, "[鉴权] 管理员输入取消或非法按键");
            LOCK_SAY(sayIllegalOperation(), "非法操作");
        }
        else
        {
            ESP_LOGW(TAG, "[鉴权] 管理员输入超时");
        }
        LOCK_SAY(sayVerifyFail(), "验证失败");
        Inf_WS2812_LightAllKeyLeds(black);
        ESP_LOGI(TAG, "[灯效] 熄灭全部按键背光");
        return false;
    }

    char saved_admin_pwd[LOCK_PWD_BUF_SIZE] = {0};
    esp_err_t err = Dri_NVS_ReadString(NVS_KEY_ADMIN, saved_admin_pwd, sizeof(saved_admin_pwd));
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "[鉴权] 读取 NVS 管理员密码失败: %s", esp_err_to_name(err));
        LOCK_SAY(sayVerifyFail(), "验证失败(读取异常)");
        Feedback_ShowAndOff(red, 1000, "红灯");
        return false;
    }

    if (strcmp(admin_input, saved_admin_pwd) == 0)
    {
        ESP_LOGI(TAG, "[鉴权] 管理员密码校验通过");
        LOCK_SAY(sayVerifySucc(), "验证成功");
        Feedback_ShowAndOff(green, 1000, "绿灯");
        return true;
    }
    else
    {
        ESP_LOGW(TAG, "[鉴权] 管理员密码不匹配，拒绝提权 (输入: \"%s\")", admin_input);
        LOCK_SAY(sayPasswordVerifyFail(), "密码验证失败");
        Feedback_ShowAndOff(red, 1000, "红灯");
        return false;
    }
}

/**
 * @brief 引导用户连续输入两次密码并校验长度与一致性（供 00#、10# 复用）
 * @param out_pwd  校验通过后输出的最终密码
 * @param max_len  out_pwd 缓冲区容量
 * @param is_admin true: 播报管理员密码提示音；false: 播报普通用户密码提示音
 */
static Com_Status Input_PwdDoubleCheck(char *out_pwd, uint8_t max_len, bool is_admin)
{
    if (out_pwd == NULL || max_len == 0)
    {
        ESP_LOGE(TAG, "[录入密码] 参数非法 (out_pwd=%p, max_len=%u)", out_pwd, max_len);
        return Com_ERROR;
    }

    const char *role_str = is_admin ? "管理员" : "普通用户";
    char pwd1[LOCK_PWD_BUF_SIZE] = {0};
    char pwd2[LOCK_PWD_BUF_SIZE] = {0};

    /* 1. 第一次输入密码 */
    ESP_LOGI(TAG, "[录入%s密码] 等待第 1 次输入...", role_str);
    if (is_admin)
    {
        LOCK_SAY(sayInputAdminPassword(), "请输入管理员密码");
    }
    else
    {
        LOCK_SAY(sayInputUserPassword(), "请输入用户密码");
    }

    Com_Status status = App_Input_ReadString(pwd1, sizeof(pwd1));
    if (status != Com_OK)
    {
        Handle_InputAbort(status, "第1次输入密码");
        return status;
    }

    size_t len1 = strlen(pwd1);
    ESP_LOGI(TAG, "[录入%s密码] 第 1 次输入完成: \"%s\" (len=%u)", role_str, pwd1, (unsigned)len1);

    if (len1 < LOCK_PWD_MIN_LEN)
    {
        ESP_LOGW(TAG, "[录入%s密码] 长度不足 %d 位 (实际 %u 位)", role_str, LOCK_PWD_MIN_LEN, (unsigned)len1);
        LOCK_SAY(saySetFail(), "设置失败(长度不足)");
        Feedback_ShowAndOff(red, 1000, "红灯");
        return Com_ERROR;
    }

    /* 2. 第二次确认密码 */
    ESP_LOGI(TAG, "[录入%s密码] 等待第 2 次确认输入...", role_str);
    if (is_admin)
    {
        LOCK_SAY(sayInputAdminPasswordAgain(), "请再次输入管理员密码");
    }
    else
    {
        LOCK_SAY(sayInputUserPasswordAgain(), "请再次输入用户密码");
    }

    status = App_Input_ReadString(pwd2, sizeof(pwd2));
    if (status != Com_OK)
    {
        Handle_InputAbort(status, "第2次确认密码");
        return status;
    }
    ESP_LOGI(TAG, "[录入%s密码] 第 2 次输入完成: \"%s\"", role_str, pwd2);

    /* 3. 比对一致性并安全拷贝 */
    if (strcmp(pwd1, pwd2) == 0)
    {
        strncpy(out_pwd, pwd1, max_len - 1);
        out_pwd[max_len - 1] = '\0';
        ESP_LOGI(TAG, "[录入%s密码] 两次输入一致，校验通过", role_str);
        Inf_WS2812_LightAllKeyLeds(black);
        return Com_OK;
    }
    else
    {
        ESP_LOGW(TAG, "[录入%s密码] 两次输入不一致 (pwd1=\"%s\", pwd2=\"%s\")", role_str, pwd1, pwd2);
        LOCK_SAY(saySetFail(), "设置失败(两次密码不一致)");
        Feedback_ShowAndOff(red, 1000, "红灯");
        return Com_ERROR;
    }
}

/**
 * @brief 统一的键盘全灯状态反馈（亮灯保持指定时间后自动熄灭）
 */
static void Feedback_ShowAndOff(uint8_t color[], uint32_t hold_ms, const char *color_name)
{
    ESP_LOGI(TAG, "[灯效] 全键盘亮%s (%lu ms)", color_name, (unsigned long)hold_ms);
    Inf_WS2812_LightAllKeyLeds(color);
    vTaskDelay(pdMS_TO_TICKS(hold_ms));
    Inf_WS2812_LightAllKeyLeds(black);
}

//  ==================== 核心业务流程实现 ==================== 

/**
 * @brief 00# 注册管理员账号（NVS 中以 "admin" 为 Key，密码为 Value）
 */
static void Process_RegAdmin(void)
{
    if (Dri_NVS_KeyExists(NVS_KEY_ADMIN) == ESP_OK)
    {
        ESP_LOGW(TAG, "[注册管理员] 管理员已存在，禁止重复注册");
        LOCK_SAY(sayAdminFull(), "管理员已满");
        Feedback_ShowAndOff(red, 1000, "红灯");
        return;
    }

    LOCK_SAY(sayAddAdmin(), "添加管理员");

    char new_pwd[LOCK_PWD_BUF_SIZE] = {0};
    if (Input_PwdDoubleCheck(new_pwd, sizeof(new_pwd), true) != Com_OK)
    {
        return;
    }

    esp_err_t err = Dri_NVS_WriteString(NVS_KEY_ADMIN, new_pwd);
    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "[注册管理员] 写入 NVS 成功");
        LOCK_SAY(sayAddSucc(), "添加成功");
        Feedback_ShowAndOff(green, 1000, "绿灯");
    }
    else
    {
        ESP_LOGE(TAG, "[注册管理员] 写入 NVS 失败: %s", esp_err_to_name(err));
        LOCK_SAY(sayAddFail(), "添加失败");
        Feedback_ShowAndOff(red, 1000, "红灯");
    }
}

/**
 * @brief 01# 删除管理员账号
 */
static void Process_DelAdmin(void)
{
    LOCK_SAY(sayDelAdmin(), "删除管理员");

    if (!Auth_VerifyAdmin())
    {
        return;
    }

    esp_err_t err = Dri_NVS_DeleteKey(NVS_KEY_ADMIN);
    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "[删除管理员] 删除成功");
        LOCK_SAY(sayDelSucc(), "删除成功");
        Feedback_ShowAndOff(green, 1000, "绿灯");
    }
    else
    {
        ESP_LOGE(TAG, "[删除管理员] 删除失败: %s", esp_err_to_name(err));
        LOCK_SAY(sayDelFail(), "删除失败");
        Feedback_ShowAndOff(red, 1000, "红灯");
    }
}

/**
 * @brief 10# 注册普通用户账号（直接以用户密码为 NVS Key，实现 O(1) 查重与开锁检索）
 */
static void Process_RegUser(void)
{
    LOCK_SAY(sayAddUser(), "添加用户");

    if (!Auth_VerifyAdmin())
    {
        return;
    }

    char user_pwd[LOCK_PWD_BUF_SIZE] = {0};
    if (Input_PwdDoubleCheck(user_pwd, sizeof(user_pwd), false) != Com_OK)
    {
        return;
    }

    // 防止特殊输入与管理员 Key 冲突
    if (strcmp(user_pwd, NVS_KEY_ADMIN) == 0)
    {
        ESP_LOGW(TAG, "[注册用户] 密码不能与保留 Key 冲突");
        LOCK_SAY(sayIllegalOperation(), "非法操作");
        Feedback_ShowAndOff(red, 1000, "红灯");
        return;
    }

    // 禁止普通用户密码与管理员密码重复（管理员密码已可直接开锁）
    char admin_pwd[LOCK_PWD_BUF_SIZE] = {0};
    if (Dri_NVS_ReadString(NVS_KEY_ADMIN, admin_pwd, sizeof(admin_pwd)) == ESP_OK &&
        strcmp(user_pwd, admin_pwd) == 0)
    {
        ESP_LOGW(TAG, "[注册用户] 密码与管理员密码重复，拒绝添加");
        LOCK_SAY(sayPasswordAddFail(), "密码添加失败(与管理员重复)");
        Feedback_ShowAndOff(red, 1000, "红灯");
        return;
    }

    if (Dri_NVS_KeyExists(user_pwd) == ESP_OK)
    {
        ESP_LOGW(TAG, "[注册用户] 密码 \"%s\" 已存在，禁止重复添加", user_pwd);
        LOCK_SAY(sayPasswordAddFail(), "密码添加失败(已存在)");
        Feedback_ShowAndOff(red, 1000, "红灯");
        return;
    }

    // nvs_set_str 不允许传 NULL，Value 传入空字符串 "" 占位
    esp_err_t err = Dri_NVS_WriteString(user_pwd, "");
    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "[注册用户] 用户密码 \"%s\" 写入 NVS 成功", user_pwd);
        LOCK_SAY(sayPasswordAddSucc(), "密码添加成功");
        Feedback_ShowAndOff(green, 1000, "绿灯");
    }
    else
    {
        ESP_LOGE(TAG, "[注册用户] 写入 NVS 失败: %s", esp_err_to_name(err));
        LOCK_SAY(sayPasswordAddFail(), "密码添加失败");
        Feedback_ShowAndOff(red, 1000, "红灯");
    }
}

/**
 * @brief 11# 删除指定普通用户密码
 */
static void Process_DelUser(void)
{
    LOCK_SAY(sayDelUser(), "删除用户");

    if (!Auth_VerifyAdmin())
    {
        return;
    }

    ESP_LOGI(TAG, "[删除用户] 等待输入待删除的用户密码...");
    LOCK_SAY(sayInputUserPassword(), "请输入用户密码");

    char target_pwd[LOCK_PWD_BUF_SIZE] = {0};
    Com_Status status = App_Input_ReadString(target_pwd, sizeof(target_pwd));
    if (status != Com_OK)
    {
        Handle_InputAbort(status, "删除用户");
        return;
    }

    // 防护：禁止通过删除普通用户通道误删管理员 Key
    if (strcmp(target_pwd, NVS_KEY_ADMIN) == 0)
    {
        ESP_LOGW(TAG, "[删除用户] 拦截到试图删除保留 Key (admin)");
        LOCK_SAY(sayIllegalOperation(), "非法操作");
        Feedback_ShowAndOff(red, 1000, "红灯");
        return;
    }

    esp_err_t err = Dri_NVS_DeleteKey(target_pwd);
    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "[删除用户] 目标密码 \"%s\" 删除成功", target_pwd);
        LOCK_SAY(sayDelSucc(), "删除成功");
        Feedback_ShowAndOff(green, 1000, "绿灯");
    }
    else
    {
        ESP_LOGW(TAG, "[删除用户] 目标密码 \"%s\" 删除失败: %s", target_pwd, esp_err_to_name(err));
        LOCK_SAY(sayDelFail(), "删除失败");
        Feedback_ShowAndOff(red, 1000, "红灯");
    }
}

/**
 * @brief 20# 注册用户指纹（管理员鉴权后通知 App_FP 切入录入模式）
 */
static void Process_RegFp(void)
{
    LOCK_SAY(sayAddUserFingerprint(), "添加用户指纹");

    if (!Auth_VerifyAdmin())
    {
        return;
    }

    ESP_LOGI(TAG, "[指纹管理] 鉴权通过，通知 App_FP 切入 FP_MODE_ENROLL (录入模式)");
    App_FP_SetMode(FP_MODE_ENROLL);
}

/**
 * @brief 21# 删除用户指纹（管理员鉴权后通知 App_FP 切入删除模式）
 */
static void Process_DelFp(void)
{
    LOCK_SAY(sayDelUserFingerprint(), "删除用户指纹");

    if (!Auth_VerifyAdmin())
    {
        return;
    }

    ESP_LOGI(TAG, "[指纹管理] 鉴权通过，通知 App_FP 切入 FP_MODE_DELETE (删除模式)");
    App_FP_SetMode(FP_MODE_DELETE);
}

/**
 * @brief 22# 清空所有指纹（管理员鉴权后通知 App_FP 清空指纹库）
 */
static void Process_EmptyFp(void)
{
    LOCK_SAY(sayDelUserFingerprint(), "删除用户指纹");
    LOCK_SAY(sayDelAll(), "全部删除");

    if (!Auth_VerifyAdmin())
    {
        return;
    }

    ESP_LOGI(TAG, "[指纹管理] 鉴权通过，通知 App_FP 切入 FP_MODE_EMPTY (清空指纹库)");
    App_FP_SetMode(FP_MODE_EMPTY);
}

/**
 * @brief 99# 清空 NVS 命名空间下所有密码账号（含管理员密码，不含指纹库）
 */
static void Process_DelAll(void)
{
    LOCK_SAY(sayDelAll(), "全部删除");

    if (!Auth_VerifyAdmin())
    {
        return;
    }

    esp_err_t err = Dri_NVS_DeleteAll();
    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "[清空密码] NVS 内所有密码账号已清空");
        LOCK_SAY(sayDelSucc(), "删除成功");
        Feedback_ShowAndOff(green, 1000, "绿灯");
    }
    else
    {
        ESP_LOGE(TAG, "[清空密码] 清空 NVS 失败: %s", esp_err_to_name(err));
        LOCK_SAY(sayDelFail(), "删除失败");
        Feedback_ShowAndOff(red, 1000, "红灯");
    }
}

/**
 * @brief 校验密码（支持普通用户与管理员）并驱动 BDR6120 电机开锁
 */
static void Process_Unlock(const char *pwd)
{
    // 防护：拦截保留 Key，避免误判
    if (strcmp(pwd, NVS_KEY_ADMIN) == 0)
    {
        ESP_LOGW(TAG, "[开锁] 拦截保留 Key 字符串");
        LOCK_SAY(sayPasswordVerifyFail(), "密码验证失败");
        Feedback_ShowAndOff(red, 1000, "红灯");
        return;
    }

    const char *unlock_role = NULL;

    if (Dri_NVS_KeyExists(pwd) == ESP_OK)
    {
        unlock_role = "普通用户";
    }
    else
    {
        char admin_pwd[LOCK_PWD_BUF_SIZE] = {0};
        if (Dri_NVS_ReadString(NVS_KEY_ADMIN, admin_pwd, sizeof(admin_pwd)) == ESP_OK &&
            strcmp(pwd, admin_pwd) == 0)
        {
            unlock_role = "管理员";
        }
    }

    if (unlock_role != NULL)
    {
        ESP_LOGI(TAG, "[开锁] %s密码校验通过, 先反馈声光再驱动电机开锁", unlock_role);
        Inf_WS2812_LightAllKeyLeds(green);
        ESP_LOGI(TAG, "[灯效] 全键盘亮绿灯");
        LOCK_SAY(sayPasswordVerifySucc(), "密码验证成功");
        LOCK_SAY(sayDoorOpen(), "门已开");

        // Inf_BDR6120_Unlock 内部已包含电机动作延时，执行完直接熄灯
        Inf_BDR6120_Unlock();

        Inf_WS2812_LightAllKeyLeds(black);
        ESP_LOGI(TAG, "[灯效] 熄灭全部按键背光");
    }
    else
    {
        ESP_LOGW(TAG, "[开锁] 密码 \"%s\" 校验失败，拒绝开锁", pwd);
        LOCK_SAY(sayPasswordVerifyFail(), "密码验证失败");
        Feedback_ShowAndOff(red, 1000, "红灯");
    }
}