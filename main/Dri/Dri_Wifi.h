#ifndef __DRI_WIFI_H
#define __DRI_WIFI_H

#include "Com/Com_Config.h"

/**
 * @brief 初始化 Wi-Fi STA 并阻塞连接指定热点（带超时，不死等）
 * @return Com_OK 成功拿到 IP；Com_ERROR 连接失败或超时
 */
Com_Status Dri_Wifi_Connect(void);

/**
 * @brief 断开并关闭 Wi-Fi（OTA 失败时调用，释放射频与内存）
 */
void Dri_Wifi_Disconnect(void);

#endif