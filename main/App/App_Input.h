#ifndef __APP_INPUT_H
#define __APP_INPUT_H

#include <stdint.h>
#include "Com/Com_Config.h"

/**
 * @brief 阻塞读取用户通过触摸键盘输入的一串密码/指令（以 # 键确认结束）
 * @note  这里把参数类型定为 char* 并显式传入最大长度 max_len：
 *        1. 后续传给 strcmp 和 Dri_NVS 时不需要频繁强转 (char *)
 *        2. 防止数组越界写爆任务栈
 * @param out_buf  外部传入的字符缓冲区，用于存放输入的数字字符串（自动补 '\0'）
 * @param max_len  out_buf 的总容量（字节数），实际最多存入 max_len - 1 个字符
 * @return Com_Status
 *         - Com_OK      : 用户按下 '#' 键正常结束输入
 *         - Com_ERROR   : 用户按下 'M' 键取消/触发非法操作
 *         - Com_TIMEOUT : 超过设定时间无任何按键操作，自动超时退出
 */
Com_Status App_Input_ReadString(char *out_buf, uint8_t max_len);

#endif