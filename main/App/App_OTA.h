#ifndef __APP_OTA_H
#define __APP_OTA_H

/**
 * @brief 同步执行一次完整 HTTP OTA 升级流程（供 App_BLE 直接调用）
 * @param custom_ip 可选参数：电脑局域网 IP（如 "192.168.43.100"）；
 *                  传 NULL 时使用代码里的默认 OTA URL
 * @note  流程：亮灯提示 -> Dri_Wifi_Connect -> esp_https_ota -> 成功直接重启 / 失败断网亮红灯返回
 */
void App_OTA_Start(const char *custom_ip);

#endif