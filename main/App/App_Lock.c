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

/* ==================== 特殊操作指令宏定义 ==================== */
#define CMD_REG_ADMIN "00" // 00#: 注册管理员
#define CMD_DEL_ADMIN "01" // 01#: 删除管理员
#define CMD_REG_USER "10"  // 10#: 注册普通用户
#define CMD_DEL_USER "11"  // 11#: 删除普通用户
#define CMD_DEL_ALL "99"   // 99#: 删除所有账号

/* 密码缓冲区与长度约束（NVS Key 最大支持 15 字节） */
#define LOCK_PWD_BUF_SIZE 16 // 最多存 15 位密码 + 1 位 '\0'
#define LOCK_PWD_MIN_LEN 6   // 建议限制密码最短位数（如 6 位，可按需调整）

/* ==================== 内部私有函数声明（全部 static 隐藏） ==================== */
// 通用子流程（提取公共逻辑，避免重复写代码）
static bool Auth_VerifyAdmin(void);
static Com_Status Input_PwdDoubleCheck(char *out_pwd, uint8_t max_len);
static void Feedback_ShowAndOff(uint8_t color[], uint32_t hold_ms);

// 6 大核心业务处理流程
static void Process_RegAdmin(void);
static void Process_DelAdmin(void);
static void Process_RegUser(void);
static void Process_DelUser(void);
static void Process_DelAll(void);
static void Process_Unlock(const char *pwd);

/* ==================== 对外唯一暴露的指令总路由 ==================== */
void App_Lock_CmdHandler(const char *cmd)
{
    char *cmd_ptr = (char *)cmd;
    if (cmd_ptr == NULL || strlen(cmd_ptr) == 0) // 判空保护（如果 cmd == NULL 或 strlen(cmd) == 0 直接返回）
    {
        ESP_LOGW(TAG, "无效 cmd: NULL or empty!");
        return;
    }
    else if (strcmp(cmd_ptr, CMD_REG_ADMIN) == 0) // 00#: 注册管理员
    {
        ESP_LOGW(TAG, "收到注册管理员指令!");
        Process_RegAdmin();
    }
    else if (strcmp(cmd_ptr, CMD_DEL_ADMIN) == 0) // 01#: 删除管理员
    {
        ESP_LOGW(TAG, "收到删除管理员指令!");
        Process_DelAdmin();
    }
    else if (strcmp(cmd_ptr, CMD_REG_USER) == 0) // 10#: 注册普通用户
    {
        ESP_LOGW(TAG, "收到注册普通用户指令!");
        Process_RegUser();
    }
    else if (strcmp(cmd_ptr, CMD_DEL_USER) == 0) // 11#: 删除普通用户
    {
        ESP_LOGW(TAG, "收到删除普通用户指令!");
        Process_DelUser();
    }
    else if (strcmp(cmd_ptr, CMD_DEL_ALL) == 0) // 99#: 删除所有账号
    {
        ESP_LOGW(TAG, "收到删除所有账号指令!");
        Process_DelAll();
    }
    else // 以上都不是，走普通密码开锁校验
    {
        ESP_LOGW(TAG, "收到密码开锁指令!");
        Process_Unlock(cmd);
    }
}

/* ==================== 通用辅助子流程实现 ==================== */

/**
 * @brief 管理员鉴权拦截器（供 01#、10#、11#、99# 四个流程复用）
 * @return true  管理员密码验证通过
 * @return false 无管理员账号 / 输入超时取消 / 密码不匹配
 */
static bool Auth_VerifyAdmin(void)
{
    // TODO 1: 调用 Dri_NVS_KeyExists() 判断管理员是否存在
    if (Dri_NVS_KeyExists("admin") != ESP_OK)
    {
        // - 若不存在：播报提示音/打日志，返回 false
        ESP_LOGI(TAG, "无管理员账号，请先注册!");
        sayWithoutInt();
        sayIllegalOperation();
        Feedback_ShowAndOff(red, 800);
        return false;
    }

    // TODO 2: 播报语音提示“请输入管理员密码”
    ESP_LOGW(TAG, "危险操作,请输入管理员密码,进行提权!");
    sayWithoutInt();
    sayInputAdminPassword();

    // TODO 3: 定义临时数组 char admin_input[LOCK_PWD_BUF_SIZE]
    char admin_input[LOCK_PWD_BUF_SIZE] = {0};
    // 调用 App_Input_ReadString(admin_input, sizeof(admin_input))
    Com_Status status = App_Input_ReadString(admin_input, sizeof(admin_input));
    if (status != Com_OK)
    {
        // - 若返回值 != Com_OK：熄灯并返回 false
        if (status == Com_ERROR)
        {
            sayIllegalOperation();
        }
        Inf_WS2812_LightAllKeyLeds(black);
        ESP_LOGE(TAG, "输入超时 / M键被按下, 管理员验证取消!");
        return false;
    }

    // 4. 从 Flash 读取真实管理员密码并与输入进行比对
    char saved_admin_pwd[LOCK_PWD_BUF_SIZE] = {0};
    esp_err_t err = Dri_NVS_ReadString("admin", saved_admin_pwd, sizeof(saved_admin_pwd));
    if (err == ESP_OK && strcmp(admin_input, saved_admin_pwd) == 0)
    {
        ESP_LOGW(TAG, "管理员密码正确,身份验证通过!");
        sayWithoutInt();
        sayVerifySucc();
        Feedback_ShowAndOff(green, 1000);
        return true;
    }
    else
    {
        ESP_LOGW(TAG, "管理员密码错误,身份验证失败!");
        sayWithoutInt();
        sayPasswordVerifyFail();
        Feedback_ShowAndOff(red, 1000);
        return false;
    }
}

/**
 * @brief 引导用户连续输入两次密码并比对一致性（供 00#、10# 注册流程复用）
 * @param out_pwd 两次一致时，将最终密码拷贝到此处
 * @param max_len out_pwd 容量
 * @return Com_OK 两次一致且长度合法；Com_ERROR 两次不一致或取消；Com_TIMEOUT 超时
 */
static Com_Status Input_PwdDoubleCheck(char *out_pwd, uint8_t max_len)
{
    // 0. 定义两个临时缓冲区 pwd1[LOCK_PWD_BUF_SIZE]、pwd2[LOCK_PWD_BUF_SIZE]
    char pwd1[LOCK_PWD_BUF_SIZE] = {0};
    char pwd2[LOCK_PWD_BUF_SIZE] = {0};

    // 1. 第一次输入密码（加 sayWithoutInt 防止掐断上一句“验证通过”或按键音）
    sayWithoutInt();
    sayInputAdminPassword();
    Com_Status status = App_Input_ReadString(pwd1, sizeof(pwd1));
    if (status != Com_OK)
    {
        ESP_LOGE(TAG, "第一次输入超时或按M取消!");
        if (status == Com_ERROR)
        {
            sayIllegalOperation();
        }
        Inf_WS2812_LightAllKeyLeds(black); // 退出前必须熄灭残留背光
        return status;
    }

    // 防呆校验：防止用户直接按 # 注册空密码，或密码过短
    if (strlen(pwd1) < LOCK_PWD_MIN_LEN)
    {
        ESP_LOGE(TAG, "密码长度不足 %d 位!", LOCK_PWD_MIN_LEN);
        sayWithoutInt();
        saySetFail();
        Feedback_ShowAndOff(red, 1000);
        return Com_ERROR;
    }
    ESP_LOGW(TAG, "第一次输入密码: %s", pwd1);

    // 2. 第二次输入密码
    sayWithoutInt();
    sayInputAdminPasswordAgain();
    status = App_Input_ReadString(pwd2, sizeof(pwd2));
    if (status != Com_OK)
    {
        ESP_LOGE(TAG, "第二次输入超时或按M取消!");
        if (status == Com_ERROR)
        {
            sayIllegalOperation();
        }
        Inf_WS2812_LightAllKeyLeds(black);
        return status;
    }
    ESP_LOGW(TAG, "第二次输入密码: %s", pwd2);

    // 3. 比对两次输入结果
    if (strcmp(pwd1, pwd2) == 0)
    {
        strncpy(out_pwd, pwd1, max_len);
        out_pwd[max_len - 1] = '\0'; // 确保字符串严格以 '\0' 结尾
        Inf_WS2812_LightAllKeyLeds(black);
        return Com_OK;
    }
    else
    {
        ESP_LOGE(TAG, "两次密码不一致!");
        sayWithoutInt();
        saySetFail();
        Feedback_ShowAndOff(red, 1000);
        return Com_ERROR;
    }
}

/**
 * @brief 统一的灯效保持与自动熄灭小工具（避免到处写亮灯 + delay + 灭灯）
 */
static void Feedback_ShowAndOff(uint8_t color[], uint32_t hold_ms)
{
    // TODO: 点亮所有按键灯为 color -> vTaskDelay(pdMS_TO_TICKS(hold_ms)) -> 全灭 (black)
    Inf_WS2812_LightAllKeyLeds(color);
    vTaskDelay(pdMS_TO_TICKS(hold_ms));
    Inf_WS2812_LightAllKeyLeds(black);
}

/* ==================== 6 大独立业务流程实现 ==================== */

/**
 * @brief 00# 注册管理员账号
 */
static void Process_RegAdmin(void)
{
    // TODO 1: 检查是否已存在管理员 Dri_NVS_HasAdmin()
    //         - 若已存在：提示“管理员已存在，请先删除”，红灯返回（防止随意覆盖）
    if (Dri_NVS_KeyExists("admin") == ESP_OK)
    {
        ESP_LOGE(TAG, "管理员已存在，请先删除!");
        sayIllegalOperation();
        Feedback_ShowAndOff(red, 1000);
        return;
    }

    // TODO 2: 调用 Input_PwdDoubleCheck(new_pwd, sizeof(new_pwd)) 获取并确认密码
    //         - 若返回值 != Com_OK，直接结束返回
    char new_pwd[LOCK_PWD_BUF_SIZE] = {0};
    if (Input_PwdDoubleCheck(new_pwd, sizeof(new_pwd)) != Com_OK)
    {
        return;
    }

    // TODO 3: 调用 Dri_NVS_SetAdminPwd(new_pwd) 写入 Flash
    //         - 根据写入结果播报“注册成功/失败”并调用 Feedback_ShowAndOff(green/red, 1000)
    if (Dri_NVS_WriteString("admin", new_pwd) == ESP_OK)
    {
        ESP_LOGI(TAG, "管理员注册成功!");
        sayWithoutInt();
        saySetSucc();
        Feedback_ShowAndOff(green, 1000);
    }
    else
    {
        ESP_LOGE(TAG, "管理员注册失败!");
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
    // TODO 1: 调用 Auth_VerifyAdmin() 校验现有管理员身份（内部已含存在性检查）
    //         - 若返回 false，直接结束
    if (Auth_VerifyAdmin() != true)
    {
        return;
    }

    // TODO 2: 调用 Dri_NVS_DelAdmin() 删除 Flash 中的 "admin" Key
    //         - 根据结果播报“删除成功/失败”并给灯效反馈
    ESP_LOGI(TAG, "开始删除管理员...");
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
 * @brief 10# 注册普通用户账号
 */
static void Process_RegUser(void)
{
    // TODO 1: 调用 Auth_VerifyAdmin() 验证管理员身份
    //         - 不通过则提示注册失败并直接返回

    // TODO 2: 调用 Input_PwdDoubleCheck(user_pwd, sizeof(user_pwd)) 获取两次一致的用户密码
    //         - 不通过则直接返回

    // TODO 3: 调用 Dri_NVS_AddUserPwd(user_pwd) 写入 Flash（以密码本身为 Key）
    //         - 播报注册成功/失败 + 绿灯/红灯反馈
}

/**
 * @brief 11# 删除普通用户账号
 */
static void Process_DelUser(void)
{
    // TODO 1: 调用 Auth_VerifyAdmin() 验证管理员身份
    //         - 不通过则提示删除失败并直接返回

    // TODO 2: 播报“请输入要删除的用户密码”，调用 App_Input_ReadString 读取目标密码
    //         - 若返回值 != Com_OK，熄灯返回

    // TODO 3: 先用 Dri_NVS_VerifyUserPwd() 判断该用户密码是否存在（或直接删并看返回值）
    //         - 存在则调用 Dri_NVS_DelUserPwd() 删除，播报“删除成功”+ 绿灯
    //         - 不存在则播报“密码不存在/删除失败”+ 红灯
}

/**
 * @brief 99# 删除所有账号（清空密码命名空间）
 */
static void Process_DelAll(void)
{
    // TODO 1: 调用 Auth_VerifyAdmin() 验证管理员身份（高危操作必须鉴权）
    //         - 不通过则直接返回

    // TODO 2: 调用 Dri_NVS_EraseAllPwd() 清空整个密码命名空间
    //         - 播报“已恢复出厂/全部删除成功”+ 绿灯反馈
}

/**
 * @brief 验证普通用户密码并驱动电机开锁
 */
static void Process_Unlock(const char *pwd)
{
    // TODO 1: 调用 Dri_NVS_VerifyUserPwd(pwd) 查询密码是否存在于 Flash 中
    // - 验证失败：播报“密码错误，请重试” + Feedback_ShowAndOff(red, 1000)
    // - 验证成功：
    // 1) 播报“验证成功，门已打开” + 点亮绿灯
    // 2) 调用 Inf_BDR6120 开锁接口驱动电机正转开锁 -> 延时 -> 反转复位/停止
    // 3) 熄灭所有按键灯
}