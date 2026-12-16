#ifndef __APP_FP_H
#define __APP_FP_H

/**
 * @brief 指纹业务工作模式
 */
typedef enum
{
    FP_MODE_VERIFY = 0, // 默认：按压开锁
    FP_MODE_ENROLL,     // 20#：注册新指纹
    FP_MODE_DELETE,     // 21#：按压删除指纹
    FP_MODE_EMPTY       // 99#：清空指纹库
} Fp_Mode_t;

/**
 * @brief 切换指纹工作模式（供 App_Lock 鉴权通过后调用）
 */
void App_FP_SetMode(Fp_Mode_t mode);

/**
 * @brief 指纹业务单次状态机轮询（供 App_Task_Fingerprint 任务循环调用）
 */
void App_FP_Process(void);

#endif