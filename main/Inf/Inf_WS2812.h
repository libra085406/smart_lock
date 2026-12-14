#ifndef __INF_WS2812_H
#define __INF_WS2812_H

#include <math.h>
#include <string.h>
#include "esp_task.h"
#include "led_strip.h"
#include "Inf_SC12B.h"
#include "driver/rmt_tx.h"

extern uint8_t black[3];  /* 黑色 */
extern uint8_t white[3];  /* 白色 */
extern uint8_t red[3];    /* 红色 */
extern uint8_t green[3];  /* 绿色 */
extern uint8_t blue[3];   /* 蓝色 */
extern uint8_t cyan[3];   /* 青色 */
extern uint8_t purple[3]; /* 紫色 */

/**
 * @brief 初始化板载 WS2812 RGB 灯带（基于 RMT 外设后端）
 */
void Inf_WS2812_Init(void);

void Inf_WS2812_LightKeyLed(Touch_Key key, uint8_t color[]);

void Inf_WS2812_LightAllKeyLeds(uint8_t color[]);

#endif