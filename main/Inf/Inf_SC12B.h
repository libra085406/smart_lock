#ifndef __INF_SC12B_H
#define __INF_SC12B_H

#include "driver/i2c.h"
#include "driver/gpio.h"
#include "esp_intr_alloc.h"

#define I2C_SC12B_ADDR 0x42
#define I2C_MASTER_FREQ_HZ 400000
#define I2C_SC12B_SCL_PIN GPIO_NUM_1
#define I2C_SC12B_SDA_PIN GPIO_NUM_2
#define I2C_SC12B_INTR_PIN GPIO_NUM_0

#define SENCH0_ADDR 0x00 // 灵敏度控制寄存器：CIN4的灵敏度设置
#define SENCOM_ADDR 0x01 // 灵敏度控制寄存器：其余通道的灵敏度设置

typedef enum
{
    KEY_0,
    KEY_1,
    KEY_2,
    KEY_3,
    KEY_4,
    KEY_5,
    KEY_6,
    KEY_7,
    KEY_8,
    KEY_9,
    KEY_SHARP,
    KEY_M,
    KEY_NO
} Touch_Key;

void Inf_SC12B_Init(void);

void Inf_SC12B_WriteRegister(uint8_t reg_addr, uint8_t data);

uint8_t Inf_SC12B_ReadRegister(uint8_t reg_addr);

Touch_Key Inf_SC12B_GetKey(void);

Touch_Key Inf_SC12B_GetKeyClick(void);

#endif