#include "Dri_NVS.h"

static nvs_handle_t my_handle; // 定义一个句柄

void Dri_NVS_Init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    // 开辟一块空间
    ESP_ERROR_CHECK(nvs_open("storage", NVS_READWRITE, &my_handle));
}
esp_err_t Dri_NVS_WriteString(const char *key, const char *value)
{
    esp_err_t err = nvs_set_str(my_handle, key, value);
    if (err == ESP_OK)
    {
        err = nvs_commit(my_handle); // 必须提交，数据才会真正落盘到 Flash
    }
    return err;
}

esp_err_t Dri_NVS_ReadString(const char *key, char *value, size_t len)
{
    return nvs_get_str(my_handle, key, value, &len);
}

esp_err_t Dri_NVS_DeleteKey(const char *key)
{
    esp_err_t err = nvs_erase_key(my_handle, key);
    if (err == ESP_OK)
    {
        err = nvs_commit(my_handle);
    }
    return err;
}

esp_err_t Dri_NVS_DeleteAll(void)
{
    esp_err_t err = nvs_erase_all(my_handle);
    if (err == ESP_OK)
    {
        err = nvs_commit(my_handle);
    }
    return err;
}

esp_err_t Dri_NVS_KeyExists(const char *key)
{
    return nvs_find_key(my_handle, key, NULL);
}