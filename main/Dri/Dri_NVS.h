#ifndef __DRI_NVS_H
#define __DRI_NVS_H

#include <stdio.h>
#include <inttypes.h>
#include "nvs.h"
#include "nvs_flash.h"

void Dri_NVS_Init(void);

esp_err_t Dri_NVS_WriteString(char *key, char *value);

esp_err_t Dri_NVS_ReadString(char *key, char *value, size_t len);

esp_err_t Dri_NVS_DeleteKey(char *key);

esp_err_t Dri_NVS_DeleteAll(void);

esp_err_t Dri_NVS_KeyExists(char *key);

#endif