#ifndef __APP_BLE_H
#define __APP_BLE_H

/**
 * @brief 初始化 BLE 应用层（创建消息队列并启动底层 Dri_BLE_Init）
 * @note  由 App_Task 调用，确保 App_BLE.c 参与链接以覆盖 weak 回调
 */
void App_BLE_Init(void);

/**
 * @brief 阻塞等待并处理单条蓝牙指令（供 App_Task_BLE 循环调用）
 */
void App_BLE_Process(void);

#endif