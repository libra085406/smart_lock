#include "Inf_SC12B.h"

// 定义案件是否被按下标志位，中断只进行赋值，处理逻辑交给主循环
static bool key_pressed = false;

void Inf_SC12B_IntrHandler(void *arg)
{
    key_pressed = true;
}

void Inf_SC12B_Init(void)
{
    // 1.准备配置信息
    i2c_config_t conf = {
        .mode = I2C_MODE_MASTER,
        .scl_io_num = I2C_SC12B_SCL_PIN,
        .sda_io_num = I2C_SC12B_SDA_PIN,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = I2C_MASTER_FREQ_HZ,
    };

    // 让配置信息生效
    i2c_param_config(I2C_NUM_0, &conf);

    // 3.安装驱动
    i2c_driver_install(I2C_NUM_0, conf.mode, 0, 0, 0);

    // 4.设置灵敏度(16档，0x25为倒数第三档)
    Inf_SC12B_WriteRegister(SENCH0_ADDR, 0x25);
    Inf_SC12B_WriteRegister(SENCOM_ADDR, 0x25);

    // 5.配置GPIO中断
    // 5.1配置中断引脚信息并让其生效
    gpio_config_t io_conf = {
        .intr_type = GPIO_INTR_POSEDGE,
        .mode = GPIO_MODE_INPUT,
        .pin_bit_mask = (1ULL << I2C_SC12B_INTR_PIN),
        .pull_down_en = 1,
        .pull_up_en = 0};
    gpio_config(&io_conf);

    // 5.2安装中断服务
    gpio_install_isr_service(ESP_INTR_FLAG_LEVEL3);

    // 5.3配置中断触发方式
    gpio_isr_handler_add(I2C_SC12B_INTR_PIN, Inf_SC12B_IntrHandler, NULL);
}

void Inf_SC12B_WriteRegister(uint8_t reg_addr, uint8_t data)
{
    uint8_t write_buf[2] = {reg_addr, data};

    i2c_master_write_to_device(I2C_NUM_0,
                               I2C_SC12B_ADDR,
                               write_buf,
                               sizeof(write_buf),
                               1000);
}

uint8_t Inf_SC12B_ReadRegister(uint8_t reg_addr)
{
    uint8_t reg_data; // 读取寄存器数据
    i2c_master_write_read_device(I2C_NUM_0,
                                 I2C_SC12B_ADDR,
                                 &reg_addr,
                                 1,
                                 &reg_data,
                                 1,
                                 1000);
    return reg_data;
}

Touch_Key Inf_SC12B_GetKey(void)
{
    // 1.读取08H和09H寄存器数据,拼成一个16位数据
    uint16_t key_data = (Inf_SC12B_ReadRegister(0x08) << 8) | Inf_SC12B_ReadRegister(0x09);

    // 根据读取到的数据，返回对应的按键
    Touch_Key key;
    switch (key_data)
    {
    case 0x8000:
        key = KEY_0;
        break;
    case 0x4000:
        key = KEY_1;
        break;
    case 0x2000:
        key = KEY_2;
        break;
    case 0x1000:
        key = KEY_3;
        break;
    case 0x0800:
        key = KEY_7;
        break;
    case 0x0400:
        key = KEY_5;
        break;
    case 0x0200:
        key = KEY_6;
        break;
    case 0x0100:
        key = KEY_4;
        break;
    case 0x0080:
        key = KEY_M;
        break;
    case 0x0040:
        key = KEY_8;
        break;
    case 0x0020:
        key = KEY_9;
        break;
    case 0x0010:
        key = KEY_SHARP;
        break;
    default:
        key = KEY_NO;
        break;
    }
    return key;
}

Touch_Key Inf_SC12B_GetKeyClick(void)
{
    Touch_Key touchkey = KEY_NO;
    if (key_pressed)
    {
        key_pressed = false;
        touchkey = Inf_SC12B_GetKey();
    }
    return touchkey;
}