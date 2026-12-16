#include "Inf_BDR6120.h"

#include "esp_task.h"

void Inf_BDR6120_Init(void)
{
    // 配置GRIO
    gpio_config_t io_conf = {};
    io_conf.mode = GPIO_MODE_OUTPUT;
    io_conf.intr_type = GPIO_INTR_DISABLE;
    io_conf.pull_up_en = GPIO_PULLUP_DISABLE;
    io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io_conf.pin_bit_mask = (1ULL << BDR6120_INA_PIN) | (1ULL << BDR6120_INB_PIN);

    // 让配置生效
    gpio_config(&io_conf);

    // 配置电机为刹车状态
    Inf_BDR6120_Brake();
}

void Inf_BDR6120_Forward(void)
{
    gpio_set_level(BDR6120_INA_PIN, 1);
    gpio_set_level(BDR6120_INB_PIN, 0);
}

void Inf_BDR6120_Backward(void)
{
    gpio_set_level(BDR6120_INA_PIN, 0);
    gpio_set_level(BDR6120_INB_PIN, 1);
}

void Inf_BDR6120_Brake(void)
{
    gpio_set_level(BDR6120_INA_PIN, 1);
    gpio_set_level(BDR6120_INB_PIN, 1);
}

void Inf_BDR6120_Unlock(void)
{
    // 正转1s
    Inf_BDR6120_Forward();
    vTaskDelay(1000);
    // 停止1s
    Inf_BDR6120_Brake();
    vTaskDelay(1000);
    // 反转1s
    Inf_BDR6120_Backward();
    vTaskDelay(1000);
    // 停止
    Inf_BDR6120_Brake();
}