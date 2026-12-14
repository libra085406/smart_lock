#include "Inf_WS2812.h"

/* -------------------------G R B -------------------------- */
uint8_t red[3] = {0, 255, 0};       /* 红色 */
uint8_t black[3] = {0, 0, 0};       /* 黑色 */
uint8_t blue[3] = {0, 0, 255};      /* 蓝色 */
uint8_t green[3] = {255, 0, 0};     /* 绿色 */
uint8_t cyan[3] = {255, 0, 255};    /* 青色 */
uint8_t purple[3] = {0, 255, 255};  /* 紫色 */
uint8_t white[3] = {255, 255, 255}; /* 白色 */

// 是否启用 DMA 驱动 LED 灯带（1：启用，0：禁用；注：RMT DMA 功能仅 ESP32-S3/P4 等芯片支持）
#define LED_STRIP_USE_DMA 0

#define LED_STRIP_LED_COUNT 12         // 开发板载 WS2812 灯珠数量（共12颗）
#define LED_STRIP_GPIO_PIN GPIO_NUM_6  // WS2812 灯带控制引脚定义
#define LED_STRIP_MEMORY_BLOCK_WORDS 0 // 设为 0 由驱动自动分配合适的内存块大小

// RMT 定时器分辨率设为 10MHz（1 tick = 0.1us，满足 WS2812 单总线高精度时序要求）
#define LED_STRIP_RMT_RES_HZ (10 * 1000 * 1000)

led_strip_handle_t led_strip_handle; // LED 灯带设备句柄

void Inf_WS2812_Init(void)
{
    // 1. 配置灯带基础硬件参数
    led_strip_config_t strip_config = {
        .strip_gpio_num = LED_STRIP_GPIO_PIN,                        // 灯带数据线连接的 GPIO 引脚
        .max_leds = LED_STRIP_LED_COUNT,                             // 灯珠总数
        .led_model = LED_MODEL_WS2812,                               // 灯珠型号为 WS2812
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB, // 色彩分量排列顺序为 GRB
        .flags = {
            .invert_out = false, // 不反转输出信号电平
        },
    };

    // 2. 配置 RMT 驱动后端参数
    led_strip_rmt_config_t rmt_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,                    // 使用默认时钟源
        .resolution_hz = LED_STRIP_RMT_RES_HZ,             // RMT 计数器时钟频率 (10MHz)
        .mem_block_symbols = LED_STRIP_MEMORY_BLOCK_WORDS, // RMT 通道占用的内存块大小
        .flags = {
            .with_dma = LED_STRIP_USE_DMA, // 是否开启 DMA（驱动大量灯珠时可提升性能）
        },
    };

    // 3. 创建并注册 RMT 灯带设备实例
    led_strip_new_rmt_device(&strip_config, &rmt_config, &led_strip_handle);

    // 4.将所有灯珠设置为黑色
    Inf_WS2812_LightAllKeyLeds(black);
}

void Inf_WS2812_LightKeyLed(Touch_Key key, uint8_t color[])
{
    // 1.上来先关闭所有灯珠
    led_strip_clear(led_strip_handle);
    // 2.点亮指定灯珠
    if (key != KEY_NO)
    {
        led_strip_set_pixel(led_strip_handle, key, color[1], color[0], color[2]);
        led_strip_refresh(led_strip_handle);
    }
}

void Inf_WS2812_LightAllKeyLeds(uint8_t color[])
{
    for (int i = 0; i < LED_STRIP_LED_COUNT; i++)
    {
        led_strip_set_pixel(led_strip_handle, i, color[1], color[0], color[2]);
    }
    led_strip_refresh(led_strip_handle);
}
