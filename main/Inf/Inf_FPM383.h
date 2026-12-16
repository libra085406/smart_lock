#ifndef __INF_FPM383_H
#define __INF_FPM383_H

#include <stdint.h>
#include <stdbool.h>
#include "driver/uart.h"
#include "driver/gpio.h"
#include "Com/Com_Config.h"

#define INF_FPM383_UART_TX_PIN GPIO_NUM_21
#define INF_FPM383_UART_RX_PIN GPIO_NUM_20
#define INF_FPM383_GPIO_INTR_PIN GPIO_NUM_10

/**
 * @brief 初始化 FPM383 串口 (57600bps)、唤醒中断引脚并使其进入休眠
 */
void Inf_FPM383_Init(void);

/**
 * @brief 发送休眠指令 (0x33)，休眠成功后重新开启上升沿唤醒中断
 */
Com_Status Inf_FPM383_Sleep(void);

/**
 * @brief 读取并打印 32 字节模组唯一序列号 (0x34)
 */
Com_Status Inf_FPM383_ReadID(void);

/**
 * @brief 读取索引表 (0x1F)，自动查找最小的可用空指纹 ID
 * @param out_id 返回找到的空 ID (0 ~ 255)
 */
Com_Status Inf_FPM383_GetMinEmptyID(uint8_t *out_id);

/**
 * @brief 扫描第 0 页索引表 (0x1F)，打印所有已被占用的指纹 ID 及总数（调试用）
 */
Com_Status Inf_FPM383_PrintUsedIDs(void);

/**
 * @brief 检测是否有手指按压唤醒（读取后自动清零标志位并临时屏蔽中断）
 * @return true 检测到按压；false 无按压
 */
bool Inf_FPM383_IsPressed(void);

/**
 * @brief 主动屏蔽 FPM383 触摸唤醒引脚（TOUCH_OUT）中断并清除残留按压标志
 * @note  在键盘指令触发注册、删除或清空操作前调用，防止操作期间手指按压误触发验证流程；
 *        操作结束后需调用 Inf_FPM383_Sleep() 重新开启上升沿唤醒中断
 */
void Inf_FPM383_DisableIntr(void);

/**
 * @brief 取消模组当前正在执行的自动注册或自动验证操作 (0x30)
 * @note  驱动内部私有函数，在 AutoEnroll / AutoIdentify 超时或异常时自动调用兜底
 * @return Com_OK 取消成功；Com_ERROR 重试耗尽仍失败
 */
Com_Status Inf_FPM383_Cancel(void);

/**
 * @brief 一站式自动注册指纹 (0x31)，内部自动联动语音提示按压与抬手
 * @param id 要写入的指纹库编号
 */
Com_Status Inf_FPM383_AutoEnroll(uint16_t id);

/**
 * @brief 一站式 1:N 自动验证指纹 (0x32)
 * @param out_id 若验证通过且 out_id 非 NULL，返回匹配到的指纹 ID
 */
Com_Status Inf_FPM383_AutoIdentify(uint16_t *out_id);

/**
 * @brief 删除指定 ID 的指纹模板 (0x0C)
 */
Com_Status Inf_FPM383_Delete(uint16_t id);

/**
 * @brief 清空指纹库中的所有指纹模板 (0x0D)
 */
Com_Status Inf_FPM383_Empty(void);

#endif