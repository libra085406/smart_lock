# ESP32-C3 智能门锁 (Smart Lock)

![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v6.1.1-blue?logo=espressif)
![Chip](https://img.shields.io/badge/MCU-ESP32--C3%20(4MB)-red)
![RTOS](https://img.shields.io/badge/OS-FreeRTOS-orange)
![Connectivity](https://img.shields.io/badge/Wireless-BLE%20%2B%20Wi--Fi%20OTA-009688)

基于 **ESP32-C3 (4MB Flash)** 与 **ESP-IDF v6.1.1 (FreeRTOS)** 开发的模块化多因子智能门锁固件。项目采用 `App / Dri / Inf / Com` 四层解耦架构，全系统收敛为 **3 个常驻 FreeRTOS 任务入口**，完整集成**电容触摸密码开锁**、**FPM383 指纹识别**、**加密 BLE 蓝牙远程管理**及**按需拉起 Wi-Fi 的双分区 HTTP OTA 空中升级**，兼顾低资源占用与高可维护性。

---

## 目录

- [一、 核心特性与应用场景](#一-核心特性与应用场景)
- [二、 系统架构与三任务并发设计](#二-系统架构与三任务并发设计)
- [三、 仓库目录结构](#三-仓库目录结构)
- [四、 硬件清单与 GPIO 引脚映射](#四-硬件清单与-gpio-引脚映射)
- [五、 `menuconfig` 关键配置与原理说明](#五-menuconfig-关键配置与原理说明)
- [六、 操作指令与通信协议](#六-操作指令与通信协议)
- [七、 官方案例移植与架构复盘（复习笔记）](#七-官方案例移植与架构复盘复习笔记)
- [八、 编译烧录与本地 OTA 联调流程](#八-编译烧录与本地-ota-联调流程)
- [九、 常见问题排查 (FAQ)](#九-常见问题排查-faq)
- [十、 功能完成度与后续规划](#十-功能完成度与后续规划)

---

## 一、 核心特性与应用场景

1. **多因子开锁与管理员提权**：支持**数字密码**、**FPM383 指纹**、**BLE 加密蓝牙**三种开锁方式；删除管理员、增删用户密码、录入/删除指纹、恢复出厂设置及触发 OTA 均需先通过管理员密码鉴权。
2. **$O(1)$ 级 NVS 密码检索模型**：管理员账号固定存储于 Key `"admin"`；普通用户直接以密码本身作为 NVS Key（Value 置 `""`），开锁匹配与注册查重仅需判断 Key 是否存在，无需遍历数组或链表。
3. **加密 BLE 远程控制 + 长包拼装**：采用 `SC + MITM + Bond` 安全配对，通过 `weak` 回调 + FreeRTOS 队列实现协议栈与业务解耦；同时支持大 MTU（500B）与 `Prepare Write / Exec Write` 分片重组，兼容任意手机调试客户端的超 20 字节长指令。
4. **按需 Wi-Fi 与双分区 HTTP OTA**：日常待机仅运行 BLE（规避 ESP32-C3 单核内存与射频共存压力），仅在收到蓝牙 `+4` 指令时按需连接 2.4GHz Wi-Fi 拉取固件写入备用分区；支持“固定服务器默认地址 + 蓝牙动态覆盖局域网 IP”双模式。

---

## 二、 系统架构与三任务并发设计

### 1. 四层解耦与核心数据流拓扑

```text
┌─────────────────────────────────────────────────────────────────────────────────┐
│                          ESP32-C3 智能门锁四层软件架构                             │
├─────────────────────────────────────────────────────────────────────────────────┤
│  [本地交互入口]  SC12B 触摸(GPIO0 ISR+I2C0) ──▶ App_Task_Key_Read (4KB, Pri 5)   │
│                                                  └─▶ App_Input ─▶ App_Lock      │
│                                                       ├─▶ Dri_NVS (密码存取)     │
│                                                       ├─▶ Inf_BDR6120 (开锁)     │
│                                                       └─▶ 切换 App_FP 状态机     │
│                                                                                 │
│  [指纹交互入口]  FPM383 模组(TOUCH ISR+UART1) ─▶ App_Task_Fingerprint (4KB,Pri 5)│
│                                                  └─▶ App_FP (独占 UART1)         │
│                                                       └─▶ VERIFY/ENROLL/DEL/EMP │
│                                                                                 │
│  [无线交互入口]  手机 BLE ──▶ Dri_BLE (协议栈上下文: MTU500 + Prepare/Exec拼包)   │
│                                 │ weak 强覆盖回调 App_Communication_RecvDataCb() │
│                                 ▼ (xQueueSend 非阻塞入队，快进快出)               │
│                               s_ble_queue (深度 4, 64B/条)                       │
│                                 │ xQueueReceive(portMAX_DELAY)                  │
│                                 ▼                                               │
│                               App_Task_BLE (6KB, Pri 5) ──▶ App_BLE (鉴权拆包)   │
│                                 ├─ '1'/'2'/'3' ──▶ 增删密码 / 远程开锁           │
│                                 └─ '4' ──────────▶ App_OTA_Start() (同步阻塞)    │
│                                                      ├─ Dri_Wifi_Connect()      │
│                                                      ├─ esp_https_ota() (4KB缓冲)│
│                                                      └─ 成功重启 / 失败断网返回   │
└─────────────────────────────────────────────────────────────────────────────────┘
```

### 2. FreeRTOS 三任务调度分工

全工程仅在 `App_Task.c` 中统一安装一次全局中断服务 `gpio_install_isr_service(ESP_INTR_FLAG_LEVEL3)` 并创建 **3 个业务任务**，其余 `App_*` 模块均为纯同步业务函数，杜绝“任务套任务”：

| 常驻任务入口 | 优先级 / 栈空间 | 触发方式 | 核心职责 |
| :--- | :---: | :--- | :--- |
| **`App_Task_Key_Read`** | `5` / `4096 B` | 15ms 轮询触摸标志 | 调用 `App_Input` 采集按键并路由至 `App_Lock` 处理密码管理、开锁与指纹模式切换。 |
| **`App_Task_Fingerprint`** | `5` / `4096 B` | 50ms 轮询状态机 | 独占 UART1 执行 `App_FP_Process()`，统一调度验证、录入、删除与清空，防止多任务抢占串口。 |
| **`App_Task_BLE`** | `5` / `6144 B` | 队列阻塞（事件驱动） | 消费 `s_ble_queue`；收到 `+4` 后同步执行 `App_OTA_Start()`，天然防止 OTA 期间并发重入。 |

---

## 三、 仓库目录结构

```text
smart_lock/
├── CMakeLists.txt              # 顶层 CMake 工程配置
├── partitions.csv              # 自定义 4MB 双 OTA 分区表（ota_0 / ota_1 各 1800K）
├── sdkconfig.defaults          # 精简系统底盘配置（4MB Flash、BLE、自定义分区、Allow HTTP OTA）
├── dependencies.lock           # ESP-IDF 组件依赖版本锁定文件
├── .gitignore                  # 忽略 build/、managed_components/ 与含本地密码的 sdkconfig
└── main/
    ├── CMakeLists.txt          # 主组件源文件与头文件路径注册
    ├── Kconfig.projbuild       # menuconfig 自定义菜单（Wi-Fi SSID/密码/重试次数/默认 OTA URL）
    ├── idf_component.yml       # 托管组件依赖清单（espressif/led_strip）
    ├── main.c                  # 程序入口，启动 App_Task_StartAll_Tasks()
    ├── App/                    # 应用业务层
    │   ├── App_Task.c / .h     # 外设统一初始化与 3 个核心任务创建调度
    │   ├── App_Input.c / .h    # 阻塞式键盘采集、5 秒超时管理与字符拼接
    │   ├── App_Lock.c / .h     # 键盘指令路由、管理员鉴权与密码/指纹业务入口
    │   ├── App_FP.c / .h       # 指纹业务状态机（VERIFY / ENROLL / DELETE / EMPTY）
    │   ├── App_BLE.c / .h      # BLE 队列消费者、报文拆包、鉴权与远程业务分发
    │   └── App_OTA.c / .h      # 同步 HTTP OTA 升级流程（供 App_BLE 直接调用）
    ├── Dri/                    # 片上外设与无线协议驱动层
    │   ├── Dri_NVS.c / .h      # NVS Flash "storage" 命名空间读写/查重/清空封装
    │   ├── Dri_BLE.c / .h      # Bluedroid GATT Server、安全配对、MTU 协商与长写拼包
    │   └── Dri_Wifi.c / .h     # Wi-Fi STA 按需连接（防重复初始化/防断网回连/15s 超时）
    ├── Inf/                    # 板级外设接口层
    │   ├── Inf_SC12B.c / .h    # SC12B 触摸芯片 I2C0 读写与外部中断驱动
    │   ├── Inf_WS2812.c / .h   # WS2812 RMT 灯带初始化与按键背光控制
    │   ├── Inf_WTN6170.c / .h  # WTN6170 单总线模拟时序与语音指令宏封装
    │   ├── Inf_BDR6120.c / .h  # BDR6120 H 桥 GPIO 控制与开锁动作序列
    │   └── Inf_FPM383.c / .h   # FPM383 指纹模组 UART1 协议与休眠唤醒驱动
    └── Com/                    # 公共基础层
        ├── Com_Config.h        # 全局统一状态码枚举（Com_OK / Com_ERROR / Com_TIMEOUT）
        └── Com_Debug.c / .h    # 带文件名与行号定位的分级调试日志宏
```

---

## 四、 硬件清单与 GPIO 引脚映射

- **主控芯片**：ESP32-C3（RISC-V 单核 160MHz，4MB Flash）

| 外设模块 | 芯片/型号 | 通信接口 | ESP32-C3 引脚定义 | 关键驱动参数 |
| :--- | :--- | :--- | :--- | :--- |
| **触摸键盘** | SC12B (12键) | I2C0 + 中断 | `INTR: GPIO0` (上升沿)<br>`SCL: GPIO1`, `SDA: GPIO2` | `400 kHz`, 7 位地址 `0x42`<br>灵敏度寄存器 `0x00/0x01` 写 `0x25` |
| **门锁电机** | BDR6120 | GPIO H桥 | `INB: GPIO4`, `INA: GPIO5` | 正转 `1s` $\rightarrow$ 刹车 `1s` $\rightarrow$ 反转 `1s` $\rightarrow$ 刹车 |
| **按键背光** | WS2812 × 12 | RMT TX | `DIN: GPIO6` | `10 MHz` 分辨率，禁用 DMA，GRB 格式 |
| **语音播报** | WTN6170 | 单总线 | `DATA: GPIO9` | LSB 先行（`1`: 600/200µs, `0`: 200/600µs）<br>连码前发 `0xF3` 不打断前序语音 |
| **指纹模组** | FPM383 | UART1 + 中断 | 见 `Inf_FPM383.h` | 空闲休眠 + 触摸上升沿唤醒<br>`AutoIdentify (0x32)` 快速识别 |
| **调试串口** | Console | UART0 | `RX: GPIO20`, `TX: GPIO21` | 系统启动与运行时分级日志输出 |

---

## 五、 `menuconfig` 关键配置与原理说明

仓库已通过 `sdkconfig.defaults` 锁定非敏感底盘配置，克隆后首次编译会自动生效；仅需在 `menuconfig` 中填入本地 Wi-Fi 凭证即可。

| 菜单路径 | 设置项与对应宏 | 设置原因 |
| :--- | :--- | :--- |
| `Serial flasher config → Flash size` | **`4 MB`** (`CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y`) | 匹配 ESP32-C3 开发板 4MB Flash 容量，支撑双 OTA 分区。 |
| `Partition Table → Partition Table` | **`Custom partition table CSV`** (`partitions.csv`) | BLE + Wi-Fi + OTA 合并固件约 `1.51 MB`，超出默认双 1MB 分区上限，自定义划出双 `1800K` 分区。 |
| `Component config → Bluetooth` | **`Bluedroid - Dual-mode`** (`CONFIG_BT_BLUEDROID_ENABLED=y`) | 支撑 `Dri_BLE.c` 的 GATT Server 与 `SC + MITM + Bond` 加密配对。 |
| `Component config → ESP HTTPS OTA` | 勾选 **`Allow HTTP for OTA`** (`CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP=y`) | 允许局域网明文 HTTP 下载固件，避免未配证书时 `esp_https_ota()` 直接报 `ESP_ERR_INVALID_ARG`。 |
| `Smart Lock Wifi & OTA Configuration` | `ESP_WIFI_SSID` / `ESP_WIFI_PASSWORD` / `ESP_OTA_DEFAULT_URL` | 自定义 `Kconfig.projbuild` 菜单，统一管理 2.4GHz 热点参数与默认固件地址（如宿舍 R76S 固定 IP）。 |

---

## 六、 操作指令与通信协议

### 1. 本地触摸键盘指令（`#` 确认，`M` 取消，密码长度 6~15 位）

| 输入指令 | 功能描述 | 管理员鉴权 | 说明 |
| :--- | :--- | :---: | :--- |
| `00#` | 注册管理员 | 否 | NVS 不存在 `"admin"` 时二次录入写入；已存在则拒绝覆盖 |
| `01#` | 删除管理员 | 是 | 校验管理员密码后删除 `"admin"` |
| `10#` | 注册普通用户 | 是 | 二次录入并查重，以密码本身为 Key 写入 NVS |
| `11#` | 删除普通用户 | 是 | 输入目标密码并从 NVS 删除 |
| `20#` / `21#` / `22#` | 录入 / 删除 / 清空指纹 | 是 | 鉴权通过后切入 `App_FP` 对应工作模式 |
| `99#` | 恢复出厂设置 | 是 | 清空 NVS `"storage"` 命名空间内全部密码 |
| `<密码>#` | 密码开锁 | 否 | 兼容普通用户密码与管理员密码 |

### 2. BLE 蓝牙控制协议

- **设备名称**：`SMART_LOCK_BLE`（静态配对码 `123456`）
- **报文格式**：UTF-8 纯文本，**不带末尾换行符**：`<管理员密码>+<指令码>[+<附加参数>]`

| 指令示例 | 功能 | 说明 |
| :--- | :--- | :--- |
| `123456+1+888888` | 添加普通用户密码 | 校验 6~15 位，禁止与管理员重复或使用保留字 `"admin"` |
| `123456+2+888888` | 删除普通用户密码 | 自动拦截 `"admin"` 防止误删管理员 |
| `123456+3+888888` | 蓝牙远程开锁 | 校验普通用户或管理员密码通过后驱动电机开锁 |
| `123456+4` | 触发默认地址 OTA | 拉取 `Kconfig` 默认 URL（如宿舍 R76S 固定地址） |
| `123456+4+10.174.38.202` | 触发指定 IP OTA | 动态拼装 `http://<IP>:8080/smart_lock.bin`，适配手机热点临时调试 |

### 3. 声光状态反馈矩阵

| 交互场景 | WS2812 背光表现 | WTN6170 语音表现 |
| :--- | :--- | :--- |
| 单次按键按下 | 对应键位点亮**紫色** | 水滴音（`sayWaterDrop`） |
| 鉴权通过 / 增删成功 / 开锁 / OTA 完成 | 全键盘亮**绿色**（`800~1000 ms`） | 播报对应成功 / 门已开语音 |
| 密码错误 / 非法指令 / OTA 失败 | 全键盘亮**红色**（`800~1000 ms`） | 播报对应失败 / 非法操作语音 |
| 正在联网与下载 OTA 固件 | 全键盘常亮**蓝色** | 串口实时输出联网与下载事件 |
| 连续 5 秒无键盘操作 | 自动熄灭全部背光 | 无打断语音 |

---

## 七、 官方案例移植与架构复盘（复习笔记）

本项目参考了 ESP-IDF 的 3 个官方案例，以下是落地进真实工程时**“删什么、加什么、为什么这么改”**的核心复盘：

### 1. `gatt_security_server` $\rightarrow$ `Dri_BLE + App_BLE`
- **为什么用 `weak` 回调 + 队列解耦？**
  - `Dri_BLE.c` 运行在蓝牙协议栈回调上下文，严禁直接执行 NVS 写入、语音播报、电机延时或 OTA 下载（会卡死协议栈触发看门狗）。
  - `App_BLE.c` 强覆盖 `App_Communication_RecvDataCb()`，仅做 `memcpy` + 补 `'\0'` + 非阻塞 `xQueueSend(..., 0)`，耗时业务全交由 `App_Task_BLE` 串行消费。
  - **链接注意**：必须在 `App_Task.c` 中显式调用 `App_BLE_Init()`，否则链接器可能丢弃整个 `App_BLE.o` 导致强回调失效。
- **为什么必须加 `MTU 500` 和 `Prepare Write / Exec Write` 拼包？**
  - 默认 ATT MTU=23 时单次普通写上限仅 `20` 字节；发 `123456+4+10.174.38.202`（22 字节）会被拆成 `18B`（`is_prep=1, offset=0`）+ `4B`（`is_prep=1, offset=18`），最后触发 `EXEC_WRITE_EVT`。
  - 改造点：属性表 `HRS_IDX_HR_CTNL_PT_VAL` 最大长度从 `1` 改为 `0x40 (64)`；初始化加 `esp_ble_gatt_set_local_mtu(500)`；在 `WRITE_EVT` 按 `is_prep` 分流缓存，直到 `EXEC_WRITE_EVT` 才整包回调；在 `DISCONNECT_EVT` 清空残留缓存 `s_prep_len`。

### 2. `wifi/getting_started/station` $\rightarrow$ `Dri_Wifi`
- **精简项**：砍掉未使用的 WPA3 SAE / 扫描认证阈值条件编译宏，删掉与 `Dri_NVS_Init()` 重复的 `nvs_flash_init()`。
- **新增 4 个工程防坑机制**：
  1. **按需启动**：开机不初始化 Wi-Fi，仅 OTA 时拉起，缓解 ESP32-C3 内存与射频共存压力。
  2. **`s_wifi_inited` 单次初始化守卫**：防止第一次 OTA 失败重试时重复调用 `esp_netif_init()` / `esp_event_loop_create_default()` 触发 `ESP_ERR_INVALID_STATE` 崩溃。
  3. **`s_allow_retry` 断网防回连标志**：`Dri_Wifi_Disconnect()` 先置 `s_allow_retry = false` 再断开，防止 `WIFI_EVENT_STA_DISCONNECTED` 回调自动重连与断网打架。
  4. **15 秒连接超时**：将 `portMAX_DELAY` 改为 `pdMS_TO_TICKS(15000)`，防止热点异常卡死 `App_Task_BLE`。

### 3. `system/ota/simple_ota_example` $\rightarrow$ `App_OTA`
- **精简项**：删掉 `protocol_examples_common.h` / `example_connect()`、HTTPS 证书校验代码、多余的 `xTaskCreate` 和结尾死循环。
- **关键避坑**：**严禁照搬 `esp_wifi_set_ps(WIFI_PS_NONE)`**——ESP32-C3 上 BLE + Wi-Fi 共存必须依赖 Wi-Fi 省电机制做单天线射频分时复用，强关省电会触发共存异常。
- **栈空间与同步策略**：明文 HTTP 不跑 TLS，将 `BLE_TASK_STACK_SIZE` 从 `4096` 调至 `6144` 即可直接在 `App_Task_BLE` 里同步跑完 OTA，省去额外任务与互斥锁。

### 4. 分区表设计与 OTA 实测性能调优
- **4MB 双分区布局**：`partitions.csv` 将 `Offset` 留空由工具链自动按 64KB 对齐，`ota_0 (0x10000)` 与 `ota_1 (0x1E0000)` 各占 `1800K`（`1,843,200 B`），容纳 `1.51 MB` 固件后每区仍余约 249KB，4MB Flash 末尾余 376KB。
- **吞吐调优实测（1.51 MB 固件，手机热点中转 + BLE 保持在线）**：

| 配置项 | OTA 下载 + 写 Flash 耗时 | 平均有效速率 | BLE/Wi-Fi 共存休眠占比 |
| :--- | :---: | :---: | :---: |
| 默认 `buffer_size`（512 B） | `37.8 s` | ~41 KB/s | 38.8%（15.6s / 40.2s） |
| 调优 `buffer_size = 4096` | **`26.7 s`**（提速 ~30%） | **~58 KB/s** | 34.4%（10.1s / 29.3s） |

---

## 八、 编译烧录与本地 OTA 联调流程

### 1. 编译与首次烧录
```bash
git clone [https://github.com/libra085406/smart_lock.git](https://github.com/libra085406/smart_lock.git)
cd smart_lock
idf.py set-target esp32c3

# 填入本地 2.4GHz Wi-Fi 名称、密码与默认 OTA URL（其余底盘配置已由 sdkconfig.defaults 自动加载）
idf.py menuconfig

# 首次切换分区表建议先清片，避免旧 NVS/otadata 地址错位
idf.py -p /dev/ttyACM0 erase-flash
idf.py -p /dev/ttyACM0 build flash monitor
```
> 擦除 Flash 后，先在触摸键盘上按 `00#` 注册管理员密码，再进行蓝牙指令测试。

### 2. 本地 Python HTTP 固件服务器联调
```bash
# 1. 修改版本号或日志后仅编译（不烧录），拷贝新固件到服务目录
idf.py build && mkdir -p ~/ota_server && cp build/smart_lock.bin ~/ota_server/

# 2. 启动 8080 端口 HTTP 服务器（绑定全网卡 IPv4）
cd ~/ota_server && python3 -m http.server 8080 --bind 0.0.0.0

# 3. 另开终端查询无线网卡 IP 并绕过代理自测
ip -4 addr show | grep -E "wl|inet "
curl --noproxy '*' -I http://<本机IP>:8080/smart_lock.bin
```
手机与电脑连同一热点，蓝牙发送 `123456+4+<本机IP>`（固定服务器直接发 `123456+4`），电脑终端刷出 `"GET /smart_lock.bin HTTP/1.1" 200` 且开发板重启切入另一分区即升级成功。

---

## 九、 常见问题排查 (FAQ)

- **Q1：OTA 连上 Wi-Fi 后立刻报 `No option for server verification is enabled` / `ESP_ERR_INVALID_ARG`？**
  - 未开启明文 HTTP OTA 权限。在 `menuconfig` 中勾选 `Component config → ESP HTTPS OTA → Allow HTTP for OTA` 并重新编译。
- **Q2：蓝牙发送带 IP 的长指令被截断成 18 字节 + 尾片？**
  - 默认 BLE MTU=23 触发了 Prepare Write 分包。确认 `Dri_BLE.c` 已调用 `esp_ble_gatt_set_local_mtu(500)`、属性表最大长度已改为 `0x40`，且实现了 `WRITE_EVT / EXEC_WRITE_EVT` 分片拼接。
- **Q3：本机浏览器测试 `http://<IP>:8080/smart_lock.bin` 报 `HTTP 503`，或手机连电脑超时？**
  - `503` 通常是电脑系统代理拦截了内网 IP，需在代理软件中开启“绕过局域网”或用 `curl --noproxy '*'` 测试；手机/板子超时则检查 Linux 防火墙（`sudo ufw allow 8080/tcp`）。
- **Q4：OTA 重启后串口出现 `WARNING: Checksum mismatch between flashed and built applications`？**
  - **正常现象**，说明开发板已成功切换到服务器下发的另一版本固件，核对启动日志中的 `Compile time` 与 `offset (0x10000 / 0x1e0000)` 即可。
- **Q5：修改 `partitions.csv` 后编译报错？**
  - `partitions.csv` 仅支持 `#` 独占一整行注释，切勿在分区数据行末尾写行内注释。

---

## 十、 功能完成度与后续规划

- [x] **SC12B + WS2812 + WTN6170 + BDR6120 + NVS** 本地密码门锁闭环
- [x] **FPM383 指纹模组接入**：触摸中断唤醒、识别开锁、录入/删除/清空
- [x] **BLE 加密蓝牙控制**：增删用户密码、远程开锁与长包指令重组
- [x] **按需 Wi-Fi + 双分区 HTTP OTA**：默认地址与动态 IP 覆盖双模式升级
- [ ] **防暴力破解锁定**：连续输错密码达阈值（如 5 次）触发报警音（`sayAlarm`）并锁定输入 60 秒
- [ ] **低功耗 Light-sleep 待机**：熄灯后进入轻度睡眠，通过 `GPIO 0` / 指纹触摸引脚唤醒
- [ ] **接入宿舍 NanoPi R76S 网关**：常态托管固件服务，并基于 `Dri_Wifi` 扩展 MQTT 开锁日志与异常告警上报