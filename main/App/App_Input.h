#ifndef __APP_INPUT_H
#define __APP_INPUT_H

#include <stdint.h>
#include "Com/Com_Config.h"

/**
 * @brief 阻塞读取用户通过触摸键盘输入的一串密码或指令（以 '#' 键确认结束）
 * @note  1. 扫描期间会自动触发按键背光与水滴提示音；函数退出时不会自动熄灭残留背光，
 *           调用方需根据返回值自行处理关灯或状态灯效。
 *        2. 缓冲区必须预留至少 1 字节存放字符串结束符 '\0'，若 out_buf 为 NULL 或
 *           max_len < 2 将直接返回 Com_ERROR。
 * @param out_buf  外部传入的字符缓冲区，用于存放输入的数字字符串（自动补 '\0'）
 * @param max_len  out_buf 的总字节容量，实际最多接收 max_len - 1 个有效字符
 * @return Com_Status
 *         - Com_OK      : 用户按下 '#' 键正常结束输入
 *         - Com_ERROR   : 用户按下 'M' 键主动取消，或传入参数非法
 *         - Com_TIMEOUT : 按键间隔超过 5 秒无操作，自动超时退出
 */
Com_Status App_Input_ReadString(char *out_buf, uint8_t max_len);

#endif