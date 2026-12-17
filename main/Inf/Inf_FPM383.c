#include "Inf/Inf_FPM383.h"
#include "Inf/Inf_WTN6170.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

static const char *TAG = "INF_FPM383";

#define FPM383_RX_BUF_SIZE 1024   // 接收缓冲区大小
#define FPM383_SLEEP_MAX_RETRY 30 // 休眠最大重试次数
#define FPM383_CANCEL_MAX_RETRY 5 // 取消注册最大重试次数
#define FPM383_ENROLL_NUM 2       // 注册按压次数（常见为 2~4 次）

static volatile bool s_fpm383_pressed = false;
static uint8_t s_rx_buf[256] = {0};

/* ---------------------------- 内部通用函数 ------------------------------- */
/**
 * @brief 计算 FPM383 数据包校验和（从包标识到校验和前所有字节累加，忽略超过 2 字节的进位）
 */
static uint16_t Inf_FPM383_CheckSum(const uint8_t *data, size_t size)
{
    uint16_t sum = 0;
    for (size_t i = 6; i < size - 2; i++)
    {
        sum += data[i];
    }
    return sum;
}

/* --------------------------- FPM383串口通信函数 ---------------------------- */
/**
 * @brief FPM383 触摸唤醒引脚（TOUCH_OUT）上升沿中断服务函数
 * @note  中断内仅置位按压标志位，耗时串口通信交由后台任务处理
 * @param arg 中断注册时传入的用户参数（未使用）
 */
static void Inf_FPM383_GPIO_Intr_Handler(void *arg)
{
    s_fpm383_pressed = true; // 触摸唤醒引脚中断触发，置位标志位
}

/**
 * @brief 通过 UART1 向 FPM383 发送指令数据包
 * @note  发送前先清空接收缓冲区残留杂字节，避免后续应答帧错位
 * @param data 待发送的指令字节数组指针
 * @param size 待发送的数据字节长度
 * @return Com_OK 完整发送所有字节；Com_ERROR 发送失败或长度不符
 */
static Com_Status Inf_FPM383_SendData(const uint8_t *data, size_t size)
{
    uart_flush_input(UART_NUM_1); // 清空残留杂字节，避免应答帧错位
    int ret = uart_write_bytes(UART_NUM_1, data, size);
    return (ret == (int)size) ? Com_OK : Com_ERROR;
}

/**
 * @brief 从 UART1 阻塞接收 FPM383 返回的应答数据包
 * @note  接收前将 s_rx_buf 统一填充为 0xFF，既防残留 0x00 误判成功，也便于区分协议错误码 0x01
 * @param size    期望接收的应答包字节长度
 * @param timeout 接收超时时间（单位：ms）
 * @return Com_OK 成功收满指定字节数；Com_ERROR 接收超时或字节数不足
 */
static Com_Status Inf_FPM383_RecvData(uint8_t size, uint16_t timeout)
{
    memset(s_rx_buf, 0xFF, sizeof(s_rx_buf)); // 填 0xFF，既防误判 0x00，又能与协议错误码 0x01 区分
    int ret = uart_read_bytes(UART_NUM_1, s_rx_buf, size, pdMS_TO_TICKS(timeout));
    if (ret == size && s_rx_buf[0] == 0xEF && s_rx_buf[1] == 0x01)
    {
        return Com_OK;
    }
    return Com_ERROR;
}

/* --------------------------- FPM383功能函数 ---------------------------- */

void Inf_FPM383_Init(void)
{
    const uart_config_t uart_config = {
        .baud_rate = 57600,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    uart_driver_install(UART_NUM_1, FPM383_RX_BUF_SIZE * 2, 0, 0, NULL, 0);
    uart_param_config(UART_NUM_1, &uart_config);
    uart_set_pin(UART_NUM_1, INF_FPM383_UART_TX_PIN, INF_FPM383_UART_RX_PIN,
                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);

    gpio_config_t io_conf = {
        .intr_type = GPIO_INTR_DISABLE, // 初始化时先关中断，休眠成功后再开启
        .mode = GPIO_MODE_INPUT,
        .pin_bit_mask = (1ULL << INF_FPM383_GPIO_INTR_PIN),
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .pull_up_en = GPIO_PULLUP_DISABLE,
    };
    gpio_config(&io_conf);

    // 注册当前引脚的中断回调函数
    gpio_isr_handler_add(INF_FPM383_GPIO_INTR_PIN, Inf_FPM383_GPIO_Intr_Handler, NULL);

    // 上电先进入低功耗休眠
    Inf_FPM383_Sleep();
}

Com_Status Inf_FPM383_Sleep(void)
{
    static const uint8_t cmd[12] = {
        0xEF, 0x01,             // 包头
        0xFF, 0xFF, 0xFF, 0xFF, // 设备地址
        0x01,                   // 包标识
        0x00, 0x03,             // 包长度
        0x33,                   // 指令码：休眠
        0x00, 0x37              // 校验和
    };

    Com_Status status = Com_ERROR;
    for (uint8_t retry = 0; retry < FPM383_SLEEP_MAX_RETRY; retry++)
    {
        if (Inf_FPM383_SendData(cmd, sizeof(cmd)) == Com_OK &&
            Inf_FPM383_RecvData(12, 500) == Com_OK &&
            s_rx_buf[9] == 0x00)
        {
            status = Com_OK;
            break;
        }
        // 手指仍按在传感器上时模组会返回 0x01 拒绝休眠，等待 100ms 后重试
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    // 无论休眠是否成功，都清零标志位并重新开启上升沿中断，防止门锁失去指纹唤醒能力
    s_fpm383_pressed = false;
    gpio_set_intr_type(INF_FPM383_GPIO_INTR_PIN, GPIO_INTR_POSEDGE);

    if (status == Com_OK)
    {
        ESP_LOGW(TAG, "FPM383 休眠成功，重新开启上升沿中断");
    }
    else
    {
        ESP_LOGE(TAG, "FPM383 休眠失败，确认码: 0x%02X", s_rx_buf[9]);
    }
    return status;
}

Com_Status Inf_FPM383_ReadID(void)
{
    static const uint8_t cmd[13] = {
        0xEF, 0x01,             // 包头
        0xFF, 0xFF, 0xFF, 0xFF, // 设备地址
        0x01,                   // 包标识
        0x00, 0x04,             // 包长度
        0x34,                   // 指令码
        0x00,                   // 参数
        0x00, 0x39              // 校验和
    };

    if (Inf_FPM383_SendData(cmd, sizeof(cmd)) != Com_OK ||
        Inf_FPM383_RecvData(44, 2000) != Com_OK ||
        s_rx_buf[9] != 0x00)
    {
        ESP_LOGE(TAG, "读取芯片唯一序列号失败, 确认码: 0x%02X", s_rx_buf[9]);
        return Com_ERROR;
    }
    ESP_LOGI(TAG, "FPM383 芯片唯一序列号: %.32s", (const char *)&s_rx_buf[10]);
    return Com_OK;
}

Com_Status Inf_FPM383_GetMinEmptyID(uint8_t *out_id)
{
    if (out_id == NULL)
    {
        return Com_ERROR;
    }

    uint8_t cmd[13] = {
        0xEF, 0x01,             // 包头
        0xFF, 0xFF, 0xFF, 0xFF, // 设备地址
        0x01,                   // 包标识
        0x00, 0x04,             // 包长度
        0x1F,                   // 指令码：读索引表
        0x00,                   // 页码：第 0 页 (ID 0 ~ 255)
        0x00, 0x00              // 校验和占位
    };
    uint16_t checksum = Inf_FPM383_CheckSum(cmd, sizeof(cmd));
    cmd[11] = (uint8_t)(checksum >> 8);
    cmd[12] = (uint8_t)(checksum & 0xFF);

    if (Inf_FPM383_SendData(cmd, sizeof(cmd)) != Com_OK ||
        Inf_FPM383_RecvData(44, 2000) != Com_OK ||
        s_rx_buf[9] != 0x00)
    {
        ESP_LOGE(TAG, "获取索引表失败, 确认码: 0x%02X", s_rx_buf[9]);
        return Com_ERROR;
    }

    // s_rx_buf[10 ~ 41] 共 32 字节（256 bit），bit 为 0 表示对应 ID 空闲
    for (uint8_t i = 0; i < 32; i++)
    {
        uint8_t id_byte = s_rx_buf[10 + i];
        if (id_byte == 0xFF)
        {
            continue; // 当前 8 个 ID 已全满，直接跳过整字节
        }

        for (uint8_t j = 0; j < 8; j++)
        {
            if ((id_byte & (1U << j)) == 0)
            {
                *out_id = i * 8 + j;
                ESP_LOGI(TAG, "找到最小可用指纹 ID: %u", *out_id);
                return Com_OK;
            }
        }
    }

    ESP_LOGE(TAG, "FPM383 指纹库已满，无可用空 ID!");
    return Com_ERROR;
}

Com_Status Inf_FPM383_PrintUsedIDs(void)
{
    uint8_t cmd[13] = {
        0xEF, 0x01,             // 包头
        0xFF, 0xFF, 0xFF, 0xFF, // 设备地址
        0x01,                   // 包标识
        0x00, 0x04,             // 包长度
        0x1F,                   // 指令码：读索引表
        0x00,                   // 页码：第 0 页 (ID 0 ~ 255)
        0x00, 0x00              // 校验和占位
    };
    uint16_t checksum = Inf_FPM383_CheckSum(cmd, sizeof(cmd));
    cmd[11] = (uint8_t)(checksum >> 8);
    cmd[12] = (uint8_t)(checksum & 0xFF);

    if (Inf_FPM383_SendData(cmd, sizeof(cmd)) != Com_OK ||
        Inf_FPM383_RecvData(44, 2000) != Com_OK ||
        s_rx_buf[9] != 0x00)
    {
        ESP_LOGE(TAG, "读取索引表失败, 确认码: 0x%02X", s_rx_buf[9]);
        return Com_ERROR;
    }

    uint16_t used_count = 0; // 用 uint16_t 防止 256 个槽位全满时溢出归零
    for (uint8_t i = 0; i < 32; i++)
    {
        uint8_t id_byte = s_rx_buf[10 + i];
        if (id_byte == 0x00)
        {
            continue; // 当前 8 个槽位全空，直接跳过整字节
        }

        for (uint8_t j = 0; j < 8; j++)
        {
            if (id_byte & (1U << j))
            {
                uint8_t used_id = i * 8 + j;
                ESP_LOGW(TAG, "发现已占用指纹 ID: %u", used_id);
                used_count++;
            }
        }
    }

    ESP_LOGW(TAG, "索引表扫描完成，共占用 %u 个指纹槽位", used_count);
    return Com_OK;
}

bool Inf_FPM383_IsPressed(void)
{
    if (s_fpm383_pressed)
    {
        s_fpm383_pressed = false;                                        // 1. 消费标志位（读后即清）
        gpio_set_intr_type(INF_FPM383_GPIO_INTR_PIN, GPIO_INTR_DISABLE); // 2. 立即屏蔽中断，防抖动重入
        return true;
    }
    return false;
}

void Inf_FPM383_DisableIntr(void)
{
    // 1. 先关闭硬件引脚中断，阻止 ISR 继续置位标志
    gpio_set_intr_type(INF_FPM383_GPIO_INTR_PIN, GPIO_INTR_DISABLE);

    // 2. 再清零软件标志位（顺序不能反，防止关中断前最后一瞬间的边沿留下脏标志）
    s_fpm383_pressed = false;
}

Com_Status Inf_FPM383_Cancel(void)
{
    uint8_t cmd[12] = {
        0xEF, 0x01,             // 包头
        0xFF, 0xFF, 0xFF, 0xFF, // 设备地址
        0x01,                   // 包标识
        0x00, 0x03,             // 包长度
        0x30,                   // 指令码：取消
        0x00, 0x00              // 校验和占位
    };
    uint16_t checksum = Inf_FPM383_CheckSum(cmd, sizeof(cmd));
    cmd[10] = (uint8_t)(checksum >> 8);
    cmd[11] = (uint8_t)(checksum & 0xFF);

    for (uint8_t retry = 1; retry <= FPM383_CANCEL_MAX_RETRY; retry++)
    {
        if (Inf_FPM383_SendData(cmd, sizeof(cmd)) == Com_OK &&
            Inf_FPM383_RecvData(12, 500) == Com_OK &&
            s_rx_buf[9] == 0x00)
        {
            ESP_LOGI(TAG, "FPM383 取消指令执行成功");
            return Com_OK;
        }

        ESP_LOGW(TAG, "第 %u/%u 次取消指令失败, 确认码: 0x%02X",
                 retry, FPM383_CANCEL_MAX_RETRY, s_rx_buf[9]);
        vTaskDelay(pdMS_TO_TICKS(50)); // 给模组留出处理缓冲时间再重试
    }

    ESP_LOGE(TAG, "FPM383 取消指令连续 %u 次失败!", FPM383_CANCEL_MAX_RETRY);
    return Com_ERROR;
}

Com_Status Inf_FPM383_AutoEnroll(uint16_t id)
{
    // TODO(调试临时配置): 当前参数 0x000B 允许覆盖同 ID (bit3=1) 且允许重复指纹 (bit4=0)，方便单指反复测试
    // 调试完成后请改回 0x0013（禁止覆盖同 ID、禁止同一手指重复注册）
    uint8_t cmd[17] = {
        0xEF, 0x01,                               // 包头
        0xFF, 0xFF, 0xFF, 0xFF,                   // 设备地址
        0x01,                                     // 包标识
        0x00, 0x08,                               // 包长度
        0x31,                                     // 指令码：自动注册模板
        (uint8_t)(id >> 8), (uint8_t)(id & 0xFF), // ID 号
        0x02,                                     // 录入次数：2 次
        0x00,                                     // 参数高字节
        0x0B,                                     // 参数低字节 (调试: 0x0B | 正式上线改回: 0x13)
        0x00, 0x00                                // 校验和占位
    };
    uint16_t checksum = Inf_FPM383_CheckSum(cmd, sizeof(cmd));
    cmd[15] = (uint8_t)(checksum >> 8);
    cmd[16] = (uint8_t)(checksum & 0xFF);

    if (Inf_FPM383_SendData(cmd, sizeof(cmd)) != Com_OK)
    {
        ESP_LOGE(TAG, "发送串口数据失败");
        return Com_ERROR;
    }

    while (1)
    {
        if (Inf_FPM383_RecvData(14, 10000) != Com_OK)
        {
            ESP_LOGE(TAG, "等待手指超时，发送取消指令复位模组");
            Inf_FPM383_Cancel();
            return Com_ERROR;
        }

        uint8_t ack = s_rx_buf[9];    // 确认码
        uint8_t stage = s_rx_buf[10]; // 参数 1：阶段码
        uint8_t count = s_rx_buf[11]; // 参数 2：第 n 次（注意：stage=0x00 时此字节为 0x0A，非次数）

        // 1. 0x07 表示本次图像/特征质量不佳，模组会自动退回重新等采图，不能退出循环
        if (ack == 0x07)
        {
            ESP_LOGW(TAG, "图像质量不佳 (阶段: 0x%02X)，请抬起后重新按压手指", stage);
            sayWithoutInt();
            sayPlaceFinger();
            continue;
        }

        // 2. 其他非 0x00 异常（如 0x26 模组超时）复位并退出
        if (ack != 0x00)
        {
            ESP_LOGE(TAG, "指纹注册失败, 确认码: 0x%02X, 阶段: 0x%02X", ack, stage);
            Inf_FPM383_Cancel();
            return Com_ERROR;
        }

        // 3. 正常阶段引导：第 1 次放置 -> 抬手 -> 第 2 次放置 -> 存储完成
        if (stage == 0x00)
        {
            ESP_LOGI(TAG, "请放置手指 (第 1/2 次)");
            sayWithoutInt();
            sayPlaceFinger();
        }
        else if (stage == 0x02 && count == 1)
        {
            ESP_LOGI(TAG, "第 1 次采集成功，请抬起手指");
            sayWithoutInt();
            sayTakeAwayFinger(); // 若 Inf_WTN6170.h 中抬手语音宏名不同，替换为对应宏
        }
        else if (stage == 0x03 && count == 1)
        {
            ESP_LOGI(TAG, "请再次放置手指 (第 2/2 次)");
            sayWithoutInt();
            sayPlaceFinger();
        }
        else if (stage == 0x06)
        {
            ESP_LOGI(TAG, "指纹注册成功! ID: %u", id);
            return Com_OK;
        }
    }
}

Com_Status Inf_FPM383_AutoIdentify(uint16_t *out_id)
{
    uint8_t cmd[17] = {
        0xEF, 0x01,             // 包头
        0xFF, 0xFF, 0xFF, 0xFF, // 设备地址
        0x01,                   // 包标识
        0x00, 0x08,             // 包长度
        0x32,                   // 指令码：自动验证指纹
        0x03,                   // 分数等级
        0xFF, 0xFF,             // ID号 (0xFFFF 表示 1:N 全库搜索)
        0x00, 0x06,             // 参数：bit1=1 预处理，bit2=1 不返回中间步骤状态
        0x00, 0x00              // 校验和占位
    };
    uint16_t checksum = Inf_FPM383_CheckSum(cmd, sizeof(cmd));
    cmd[15] = (uint8_t)(checksum >> 8);
    cmd[16] = (uint8_t)(checksum & 0xFF);

    if (Inf_FPM383_SendData(cmd, sizeof(cmd)) != Com_OK)
    {
        ESP_LOGE(TAG, "发送串口数据失败");
        return Com_ERROR;
    }

    // 应答包总长度为 17 字节（包头2 + 地址4 + 标识1 + 长度2 + 确认码1 + 参数1 + ID2 + 得分2 + 校验和2）
    if (Inf_FPM383_RecvData(17, 12000) == Com_OK)
    {
        uint8_t confirm_code = s_rx_buf[9];
        uint8_t param = s_rx_buf[10];
        uint16_t match_id = ((uint16_t)s_rx_buf[11] << 8) | s_rx_buf[12];
        uint16_t score = ((uint16_t)s_rx_buf[13] << 8) | s_rx_buf[14];

        if (confirm_code == 0x00 && param == 0x05)
        {
            if (out_id != NULL)
            {
                *out_id = match_id;
            }
            ESP_LOGI(TAG, "指纹验证成功! ID: %u, 得分: %u", match_id, score);
            return Com_OK;
        }

        ESP_LOGW(TAG, "指纹验证未通过 (确认码: 0x%02X, 参数: 0x%02X)", confirm_code, param);
        return Com_ERROR;
    }

    ESP_LOGE(TAG, "自动验证指纹接收超时或异常，发送取消指令");
    Inf_FPM383_Cancel();
    return Com_ERROR;
}

Com_Status Inf_FPM383_Delete(uint16_t id)
{
    uint8_t cmd[16] = {
        0xEF, 0x01,                               // 包头
        0xFF, 0xFF, 0xFF, 0xFF,                   // 设备地址
        0x01,                                     // 包标识
        0x00, 0x07,                               // 包长度
        0x0C,                                     // 指令码：删除模板
        (uint8_t)(id >> 8), (uint8_t)(id & 0xFF), // 模板 ID 号
        0x00, 0x01,                               // 删除个数
        0x00, 0x00                                // 校验和占位
    };
    uint16_t checksum = Inf_FPM383_CheckSum(cmd, sizeof(cmd));
    cmd[14] = (uint8_t)(checksum >> 8);
    cmd[15] = (uint8_t)(checksum & 0xFF);

    if (Inf_FPM383_SendData(cmd, sizeof(cmd)) != Com_OK)
    {
        ESP_LOGE(TAG, "删除指纹发送串口数据失败");
        return Com_ERROR;
    }

    if (Inf_FPM383_RecvData(12, 1000) == Com_OK && s_rx_buf[9] == 0x00)
    {
        ESP_LOGI(TAG, "指纹删除成功! ID: %u", id);
        return Com_OK;
    }

    ESP_LOGE(TAG, "指纹删除失败! ID: %u, 确认码: 0x%02X", id, s_rx_buf[9]);
    return Com_ERROR;
}

Com_Status Inf_FPM383_Empty(void)
{
    uint8_t cmd[12] = {
        0xEF, 0x01,             // 包头
        0xFF, 0xFF, 0xFF, 0xFF, // 设备地址
        0x01,                   // 包标识
        0x00, 0x03,             // 包长度
        0x0D,                   // 指令码：清空指纹库
        0x00, 0x00              // 校验和占位
    };
    uint16_t checksum = Inf_FPM383_CheckSum(cmd, sizeof(cmd));
    cmd[10] = (uint8_t)(checksum >> 8);
    cmd[11] = (uint8_t)(checksum & 0xFF);

    if (Inf_FPM383_SendData(cmd, sizeof(cmd)) != Com_OK)
    {
        ESP_LOGE(TAG, "清空指纹库发送串口数据失败");
        return Com_ERROR;
    }

    if (Inf_FPM383_RecvData(12, 1000) == Com_OK && s_rx_buf[9] == 0x00)
    {
        ESP_LOGI(TAG, "指纹库清空成功");
        return Com_OK;
    }

    ESP_LOGE(TAG, "指纹库清空失败, 确认码: 0x%02X", s_rx_buf[9]);
    return Com_ERROR;
}