#ifndef __DRI_NVS_H
#define __DRI_NVS_H

#include <stdio.h>
#include <inttypes.h>
#include "nvs.h"
#include "nvs_flash.h"

/**
 * @brief 初始化 NVS Flash 存储并打开默认的 "storage" 读写命名空间
 * @note  必须在调用本模块其他读写/查询/删除接口之前执行一次
 */
void Dri_NVS_Init(void);

/**
 * @brief 向 NVS 写入字符串键值对并立即提交落盘（nvs_commit）
 * @param key    键名字符串（最大长度 15 字节，不含 '\0'）
 * @param value  要写入的字符串内容（不能为 NULL，空值请传 ""）
 * @return esp_err_t
 *         - ESP_OK : 写入并提交成功
 *         - 其他   : NVS 写入或提交失败错误码
 */
esp_err_t Dri_NVS_WriteString(const char *key, const char *value);

/**
 * @brief 从 NVS 中读取指定键名对应的字符串
 * @param key    要读取的键名
 * @param value  外部传入的接收缓冲区（可读可写）
 * @param len    value 缓冲区的总字节容量
 * @return esp_err_t
 *         - ESP_OK              : 读取成功
 *         - ESP_ERR_NVS_NOT_FOUND : 指定键名不存在
 *         - 其他                : 缓冲区不足或其他 NVS 错误
 */
esp_err_t Dri_NVS_ReadString(const char *key, char *value, size_t len);

/**
 * @brief 从 NVS 中删除指定的键值对并提交落盘
 * @param key  要删除的键名
 * @return esp_err_t
 *         - ESP_OK              : 删除并提交成功
 *         - ESP_ERR_NVS_NOT_FOUND : 指定键名不存在
 *         - 其他                : 删除失败错误码
 */
esp_err_t Dri_NVS_DeleteKey(const char *key);

/**
 * @brief 清空当前命名空间（"storage"）下的所有键值对并提交落盘
 * @note  用于门锁恢复出厂设置（99# 清空所有管理员与普通用户密码）
 * @return esp_err_t
 *         - ESP_OK : 清空并提交成功
 *         - 其他   : 清空失败错误码
 */
esp_err_t Dri_NVS_DeleteAll(void);

/**
 * @brief 检查指定键名是否存在于 NVS 中（不读取具体 Value 内容）
 * @note  常用于校验管理员是否存在（key="admin"）以及普通用户密码开锁匹配
 * @param key  要检索的键名
 * @return esp_err_t
 *         - ESP_OK              : 键名存在
 *         - ESP_ERR_NVS_NOT_FOUND : 键名不存在
 */
esp_err_t Dri_NVS_KeyExists(const char *key);

#endif