#include "App/App_Task.h"

void app_main(void)
{
    App_Task_StartAll_Tasks();

    // 主循环
    // while (1)
    // {
    //     Touch_Key key_light = Inf_SC12B_GetKeyClick();
    //     if (key_light != KEY_NO)
    //     {
    //         printf(" key_light: %d\n", key_light);
    //         Inf_WS2812_LightKeyLed(key_light, purple);
    //     }
    //     vTaskDelay(10);
    // }
}
