#include "Inf_WTN6170.h"

void Inf_WTN6170_Init(void)
{
    // 配置GRIO
    gpio_config_t io_conf = {};
    io_conf.mode = GPIO_MODE_OUTPUT;
    io_conf.intr_type = GPIO_INTR_DISABLE;
    io_conf.pull_up_en = GPIO_PULLUP_DISABLE;
    io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io_conf.pin_bit_mask = (1ULL << WTN6170_DATA_PIN);

    // 让配置生效
    gpio_config(&io_conf);

    // 配置数据线初始为高电平
    WTN6170_DATA_HIGH;
}

void Inf_WTN6170_SendCmd(uint8_t cmd)
{
    // 拉低数据线10ms
    WTN6170_DATA_LOW;
    vTaskDelay(10);

    // 发送8位数据，先发送低位，再发送高位
    for (uint8_t i = 0; i < 8; i++)
    {
        if (cmd & 0x01)
        {
            // 发送数字1,高低电平 3：1
            WTN6170_DATA_HIGH;
            usleep(600);
            WTN6170_DATA_LOW;
            usleep(200);
        }
        else
        {
            // 发送数字0,高低电平 1：3
            WTN6170_DATA_HIGH;
            usleep(200);
            WTN6170_DATA_LOW;
            usleep(600);
        }
        cmd >>= 1;
    }

    // 拉高数据线10ms
    WTN6170_DATA_HIGH;
    vTaskDelay(10);
}