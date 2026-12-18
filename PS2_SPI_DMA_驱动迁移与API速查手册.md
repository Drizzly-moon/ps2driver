# STM32F407 PS2 手柄硬件 SPI + TIM6 双 DMA 驱动总结、迁移指南与 API 速查手册

> **适用版本**：对应仓库提交 `351b8c8`（`Core/Inc/ps2_spi_dma.h`、`Core/Src/ps2_spi_dma.c`）  
> **实测结论**：在 STM32F407VGT6（168 MHz）上采用 **方案 B（TIM6 75 µs 硬件节拍 + DMA1 双通道联动）**，已通过 STM32CubeMonitor 实测验证：**误码率 0%（`rx_err_cnt = 0`）**、40 Hz 稳定采样、四轴精准钳位 `[-127, +127]`、200 ms 断连自动清零（Failsafe）、句柄位于 SRAM1（`0x20000020`）。

---

## 一、驱动架构与工作原理总览

本驱动采用**硬件外设联动 + 三段式异步消费者**架构，全程**零 GPIO 模拟（Bit-Bang）**、**零 CPU 阻塞延时**：

```mermaid
flowchart LR
    A["主循环每 25 ms\nPS2_Startpoll_DMA()"] --> B["拉低 CS + 启 RX DMA\n预置 TIM6->CNT = ARR - 15"]
    B --> C["15 us 后 TIM6 首次溢出\n每 75 us 触发 DMA1_Stream1\n往 SPI2->DR 写 1 字节"]
    C --> D["SPI2 (164 kHz) 发 1 字节耗时 48.8 us\n硬件自动留出 ~26.2 us 字节间隙\nDMA1_Stream3 自动收满 9 字节"]
    D --> E["DMA1_Stream3 完成中断\n停 TIM6, 等 BSY=0, 拉高 CS\n置 frame_ready = true"]
    E --> F["主循环 PS2_Process()\n拷贝快照, 帧头校验, 16 键边沿\n摇杆归一化, 200 ms 超时清零"]
```

### 双模式对比（由 `ps2_spi_dma.h` 中 `PS2_USE_TIM6_DMA` 切换）

| 维度 | 方案 B（默认推荐：`PS2_USE_TIM6_DMA = 1`） | 方案 A（备用：`PS2_USE_TIM6_DMA = 0`） |
| :--- | :--- | :--- |
| **发送方式** | `TIM6` 每 75 µs 触发 `DMA1_Stream1 (Ch7)` 写 `SPI2->DR` | `HAL_SPI_TransmitReceive_DMA` 连续发 9 字节 |
| **字节间隔** | **~26.2 µs**（兼容响应偏慢的无线接收器） | `0 µs`（部分无线接收器会出现 `0xE7/0x68` 整帧错位） |
| **CS 建立延时** | 预置 `TIM6->CNT`，**0 µs CPU 阻塞** | 软件微秒循环 `PS2_DelayUs(10)` |
| **回调机制** | `PS2_Init` 内部自动注册 `hdmarx->XferCpltCallback` | 需在 `main.c` 手动重写 `HAL_SPI_TxRxCpltCallback` |

---

## 二、驱动迁移指南（移植到新 STM32 工程的完整 5 步）

### Step 1：硬件接线与电气约束

> **注意**：严禁依赖部分说明书的 9 针编号表，物理接线请以**接收器转接板背面 6 针丝印**为准。

| 转接板丝印 | 信号含义 | 推荐引脚（以 SPI2 为例） | 电气与布线硬要求 |
| :--- | :--- | :--- | :--- |
| `VCC` | 电源输入 | 干净的 **`3.3V`** | 接独立 3.3V LDO，勿与电机/舵机共用易跌落电源 |
| `GND` | 共地 | `GND` | 与主控严格共地 |
| `DAT` (`DI`) | 手柄 → MCU (`MISO`) | `PB14` (`SPI2_MISO`) | **必须开启上拉 (`Pull-up`)**，输出速度 `Low` |
| `CMD` (`DO`) | MCU → 手柄 (`MOSI`) | `PB15` (`SPI2_MOSI`) | 开启上拉，输出速度 `Low` |
| `CLK` | 时钟 (`SCK`) | `PB13` (`SPI2_SCK`) | 开启上拉（Mode 3 空闲高），输出速度 `Low` |
| `CS` (`ATT`) | 片选（低有效） | 任意普通 GPIO（如 `PB12`） | 软件推挽输出，**初始电平 `High`**，输出速度 `Low` |

- **外设选型铁律（为何选 `SPI2`/`SPI3` 而非 `SPI1`）**：
  - STM32F4 的 SPI 最大分频为 `/256`。`SPI1` 挂在 `APB2 (84 MHz)`，最低波特率 `328.125 kHz` 超出 PS2 常规上限（250 kHz）极易误码；
  - `SPI2`/`SPI3` 挂在 `APB1 (42 MHz)`，`/256` 分频为 **`164.0625 kHz`**（单字节 `48.76 µs`），最稳。
- **跨系列芯片移植提示**：若迁移到其他时钟频率的 STM32（如 F103/H7/G4），确保选用的 SPI 实际波特率落在 **`50 ~ 250 kHz`**，且单字节传输时间 `< TIM 周期 - 20 µs`。

---

### Step 2：STM32CubeMX 完整配置清单（默认方案 B）

#### 1. 时钟树（以 F407 168 MHz 为例）
- `HCLK = 168 MHz`，`APB1 = 42 MHz`（`/4`），`APB1 Timer = 84 MHz`，`APB2 = 84 MHz`。

#### 2. GPIO（片选引脚）
- 任选一个空闲引脚（如 `PB12`）设为 **`GPIO_Output`**：
  - `GPIO output level`：**`High`**（低有效片选，上电必须空闲为高）
  - `GPIO mode`：`Output Push Pull`
  - `GPIO Pull-up/Pull-down`：`Pull-up`
  - `Maximum output speed`：`Low`
  - `User Label`：建议填 `PS2_CS`（实际宏名以 `main.h` 生成的为准）

#### 3. SPI 外设（以 `SPI2` 为例）
- **Parameter Settings**：
  - `Mode`：`Full-Duplex Master`
  - `Hardware NSS Signal`：`Disable`（即 `SPI_NSS_SOFT`）
  - `Data Size`：`8 Bits`
  - `First Bit`：**`LSB First`**（最容易漏改！）
  - `Prescaler`：`256`（确认 `Baud Rate = 164.0625 KBits/s`）
  - `Clock Polarity (CPOL)`：**`High`**
  - `Clock Phase (CPHA)`：**`2 Edge`**（即 **SPI Mode 3**）
- **GPIO Settings**：将 `SCK / MISO / MOSI` 三个引脚全部改为 **`Pull-up`**、速度 **`Low`**。
- **DMA Settings**（方案 B）：
  - **仅添加 `SPI2_RX`**（F407 为 `DMA1 Stream 3, Channel 0`），**不要添加 `SPI2_TX`**：
    - `Direction`：`Peripheral To Memory`
    - `Mode`：`Normal`
    - `Increment Address`：**只勾选 `Memory`**（不勾 Peripheral）
    - `Data Width`：`Byte` / `Byte`
- **NVIC Settings**：勾选 `SPI2 global interrupt` 与 `DMA1 stream3 global interrupt`。

#### 4. 基本定时器 `TIM6`（方案 B 必配）
- 勾选 **`Activated`**
- **Parameter Settings**（按 `APB1 Timer = 84 MHz` 计算，通用公式：`PSC = TIMxCLK / 1MHz - 1`）：
  - `Prescaler (PSC)`：**`83`**（得到 `1 MHz` 计数，即 `1 µs / tick`）
  - `Counter Period (ARR)`：**`74`**（周期 **`75 µs`**；若更换更慢的接收器出现错位，可调大至 `89` 即 `90 µs`）
  - **NVIC**：**无需勾选** `TIM6` 全局中断（更新事件直接硬触发 DMA）。
- **DMA Settings**：点击 `Add` 添加 **`TIM6_UP`**（F407 为 `DMA1 Stream 1, Channel 7`）：
  - `Direction`：**`Memory To Peripheral`**（务必核对，切勿选反！）
  - `Mode`：`Normal`
  - `Increment Address`：**只勾选 `Memory`**（目标寄存器始终是固定的 `&SPI2->DR`）
  - `Data Width`：`Byte` / `Byte`
  - 确认 `DMA1 stream1 global interrupt` 在 NVIC 中已勾选（用于 `HAL_DMA_Start_IT` 自动将 TX DMA 状态复位回 `HAL_DMA_STATE_READY`）。

#### 5. Project Manager 检查
- `Code Generator` 勾选 **"Generate peripheral initialization as a pair of '.c/.h' files per peripheral"**；
- 生成后确认 `main.c` 中 **`MX_DMA_Init()` 排在 `MX_SPI2_Init()` 和 `MX_TIM6_Init()` 之前**。

---

### Step 3：拷贝驱动文件与工程设置

1. 将以下两个文件复制到新工程：
   - `ps2_spi_dma.h` → 放入头文件包含路径（如 `Core/Inc/` 或自定义 `BSP/Inc/`，并在 Keil/CMake 添加对应 Include Path）。
   - `ps2_spi_dma.c` → 放入源文件目录（如 `Core/Src/`），**务必添加到 Keil 工程树（或 CMakeLists）中参与编译**。
2. **编译器与跨芯片检查**：
   - Keil AC5 需在 `Options for Target → C/C++` 中勾选 **C99 Mode**（支持 `static inline` 与 `bool`）；
   - 若迁移到非 STM32F4 系列（如 F1/G4/H7），把 `ps2_spi_dma.h` 第 4 行 `#include "stm32f4xx_hal.h"` 改为对应系列 HAL 头文件，并核对 SPI 数据寄存器名（F4 为 `Instance->DR`，部分新系列如 H7/G0 为 `TXDR`/`RXDR`）。
3. **内存域安全（极其重要！）**：
   - 定义 `PS2_Handle_t` 全局变量时，必须保证其位于 **DMA 可访问的普通 SRAM**（F407 为 `0x20000000 ~ 0x2001FFFF`），**严禁放入 F407 的 CCM RAM（`0x10000000`）**；
   - 若未来迁移到带 D-Cache 的 STM32F7/H7，需将 `tx_buf/rx_buf` 放入非 Cache 区（MPU 配置）或做好 Cache 清理/失效。

---

### Step 4：初始化与主循环接入流程

#### 1. 全局变量声明（`main.c` 的 `USER CODE BEGIN PV`）
```c
PS2_Handle_t PS2_Struct;
uint32_t PS2_Last_poll_tick = 0U;
```

#### 2. 外设与驱动初始化（`main.c` 的 `USER CODE BEGIN 2`，必须在 `MX_SPI2_Init()` 和 `MX_TIM6_Init()` 之后）
```c
PS2_Init(
#if PS2_USE_TIM6_DMA
    &htim6,
#endif
    &PS2_Struct, &hspi2, PS2_CS_GPIO_Port, PS2_CS_Pin);
```
> **注意参数顺序**：当前 `PS2_USE_TIM6_DMA = 1` 时，`TIM_HandleTypeDef *htim_in` 为**第 1 个参数**；`PS2_Init` 内部会自动清零句柄、拉高 `CS`，并注册 `hspi->hdmarx->XferCpltCallback` 与 `XferErrorCallback`。

#### 3. 主循环周期轮询与状态消费（`main.c` 的 `USER CODE BEGIN WHILE`）
```c
uint32_t now = HAL_GetTick();

/* 1. 每 25 ms (40 Hz) 发起一次非阻塞 DMA 轮询，严禁死循环无间隔狂发 */
if ((uint32_t)(now - PS2_Last_poll_tick) >= 25U)
{
    PS2_Last_poll_tick = now;
    PS2_Startpoll_DMA(&PS2_Struct);
}

/* 2. 主循环持续调用 PS2_Process：有新帧则解析，无新帧或坏帧则执行 200 ms 超时保护 */
if (PS2_Process(&PS2_Struct))
{
    /* 在此消费按键事件与摇杆值（参见下方 API 速查表） */
}
```

#### 4. 方案 A 回调说明（仅在 `PS2_USE_TIM6_DMA = 0` 时需要）
- **方案 B（默认）**：`PS2_Init` 已自动接管 `hdmarx` 回调，**无需**在 `main.c` 重写任何回调；
- **方案 A**：需在 `main.c` 的 `USER CODE BEGIN 4` 重写 `void HAL_SPI_TxRxCpltCallback(SPI_HandleTypeDef *hspi)` 和 `void HAL_SPI_ErrorCallback(SPI_HandleTypeDef *hspi)`，判断 `if (hspi == PS2_Struct.hspi)` 后分别转发给 `PS2_DMA_RxCpltHandler(&PS2_Struct)` 和 `PS2_DMA_ErrorHandler(&PS2_Struct)`。

---

### Step 5：推荐调试与验收流程（STM32CubeMonitor）

1. 编译确认 `0 Error(s), 0 Warning(s)`，在 `.map` 文件中确认 `PS2_Struct` 地址位于 `0x2000xxxx`。
2. 退出 Keil Debug（释放 ST-Link），在 **STM32CubeMonitor** 的 `variables` 节点中指向 `MDK-ARM\<工程名>\<工程名>.axf`，勾选 **`Expand structures`**。
3. 勾选观测 `PS2_Struct.state` 下的 `lx / ly / rx / ry`、`btn_state`、`connected`、`rx_ok_cnt`、`rx_err_cnt`：
   - 红灯静止：`rx_buf[0..8]` 应为 `FF 73 5A FF FF 80 7F 80 7F`，四轴稳在 `0`，`rx_err_cnt` 保持 `0`；
   - 推满摇杆：四轴精准钳位 `±127`；
   - 断电保护：推满摇杆时关闭手柄电源，≤ 250 ms 内 `connected` 变 `0` 且输出全归 `0`。

---

## 三、业务 API 速查表

### 1. 可调配置宏（位于 `ps2_spi_dma.h`）

| 宏名 | 当前值 | 含义与调参建议 |
| :--- | :---: | :--- |
| `PS2_USE_TIM6_DMA` | `1` | `1` = 方案 B（TIM6 硬件节拍，默认推荐）；`0` = 方案 A（连续 SPI DMA） |
| `PS2_FRAME_LENGTH` | `9` | PS2 单次轮询固定字节数，勿修改 |
| `PS2_DEATH_ZONE` | `2` | 摇杆中心软件死区（`\|val\| < 死区` 归 `0`）。建议 `2 ~ 6`（设为 `1` 时 Y 轴静止 `0x7F` 会残留 `+1`） |
| `PS2_TIMEOUT` | `200` | 失控断连超时阈值（ms），建议保持 `200` 以保证总响应时间 `≤ 250 ms` |

---

### 2. 驱动生命周期 API

| 函数原型 | 调用位置 | 返回值 | 作用说明 |
| :--- | :--- | :--- | :--- |
| `void PS2_Init([TIM_HandleTypeDef *htim_in,] PS2_Handle_t *hps2_in, SPI_HandleTypeDef *hspi_in, GPIO_TypeDef *cs_port_in, uint16_t cs_pin_in)` | `main()` 初始化区 | `void` | 清零句柄、绑定外设与 CS 引脚、拉高 CS；方案 B 下自动注册 RX DMA 回调 |
| `HAL_StatusTypeDef PS2_Startpoll_DMA(PS2_Handle_t *hps2)` | 主循环每 `20~50 ms`（推荐 `25 ms`） | `HAL_OK` / `HAL_BUSY` / `HAL_ERROR` | 非阻塞发起一次 9 字节轮询；若上一帧未完成返回 `HAL_BUSY`；启动失败自动回滚 |
| `bool PS2_Process(PS2_Handle_t *hps2)` | 主循环高频调用 | `true` = 本次解出新合法帧<br>`false` = 无新帧或坏帧 | 拷贝快照防撕裂、帧头校验、更新按键边沿与摇杆值、执行 200 ms 断连清零 |
| `void PS2_DMA_RxCpltHandler(PS2_Handle_t *hps2)` | DMA RX 完成中断 | `void` | 停 TIM6/DMA 请求、等 `BSY=0`、拉高 CS、置 `frame_ready=true`、清 `dma_busy=false` |
| `void PS2_DMA_ErrorHandler(PS2_Handle_t *hps2)` | SPI/DMA 错误中断 | `void` | 急停 TIM6 与双 DMA、拉高 CS、清 `dma_busy=false`、递增 `rx_err_cnt`（不置 `frame_ready`） |

---

### 3. 按键状态查询内联 API（`static inline`，可在业务 `.c` 直接调用）

| 函数原型 | 触发特性 | 适用业务场景 |
| :--- | :--- | :--- |
| `bool PS2_IsButtonDown(const PS2_Handle_t *hps2, uint16_t mask)` | **持续电平**：已连接且按住期间每帧返回 `true` | 持续动作（如按住加速、按住微调、组合键修饰键） |
| `bool PS2_IsButtonPressed(const PS2_Handle_t *hps2, uint16_t mask)` | **上升沿脉冲**：仅在按下那一帧返回 `true`（长按只触发 1 次） | 瞬态切换（如切换档位、开关灯、发射/抓取触发） |
| `bool PS2_IsButtonReleased(const PS2_Handle_t *hps2, uint16_t mask)` | **下降沿脉冲**：仅在松开那一帧返回 `true` | 松手触发动作（如松开急停、蓄力释放） |

> **组合键语义提醒**：上述 3 个函数内部判断为 `(bits & mask) != 0U`（**OR 语义：掩码中任一键满足即为真**）。  
> 实现“**按住 `L1` 再点按 `△`**”的组合键，推荐写法：
> ```c
> if (PS2_IsButtonDown(&PS2_Struct, PS2_BUTTON_L1) &&
>     PS2_IsButtonPressed(&PS2_Struct, PS2_BUTTON_TRIANGLE))
> {
>     /* 触发组合功能 */
> }
> ```
> 若需判断“同时持续按住两个键”，请用 `&&` 连接两次 `PS2_IsButtonDown(...)`，或判断 `(PS2_Struct.state.btn_state & mask) == mask`。

---

### 4. 16 位按键位掩码速查表

| 掩码宏 | 位号 | 对应按键 | 说明 |
| :--- | :---: | :--- | :--- |
| `PS2_BUTTON_SELECT` | Bit 0 (`0x0001U`) | SELECT | 中间选择键 |
| `PS2_BUTTON_L3` | Bit 1 (`0x0002U`) | L3 | 左摇杆下压（仅红灯模式有效） |
| `PS2_BUTTON_R3` | Bit 2 (`0x0004U`) | R3 | 右摇杆下压（仅红灯模式有效） |
| `PS2_BUTTON_START` | Bit 3 (`0x0008U`) | START | 中间开始键（休眠唤醒键） |
| `PS2_BUTTON_UP` | Bit 4 (`0x0010U`) | 方向上 `↑` | 左侧十字键 |
| `PS2_BUTTON_RIGHT` | Bit 5 (`0x0020U`) | 方向右 `→` | 左侧十字键 |
| `PS2_BUTTON_DOWN` | Bit 6 (`0x0040U`) | 方向下 `↓` | 左侧十字键 |
| `PS2_BUTTON_LEFT` | Bit 7 (`0x0080U`) | 方向左 `←` | 左侧十字键 |
| `PS2_BUTTON_L2` | Bit 8 (`0x0100U`) | L2 | 左肩下键 |
| `PS2_BUTTON_R2` | Bit 9 (`0x0200U`) | R2 | 右肩下键 |
| `PS2_BUTTON_L1` | Bit 10 (`0x0400U`) | L1 | 左肩上键 |
| `PS2_BUTTON_R1` | Bit 11 (`0x0800U`) | R1 | 右肩上键 |
| `PS2_BUTTON_TRIANGLE` | Bit 12 (`0x1000U`) | `△` | 右侧功能键 上 |
| `PS2_BUTTON_CIRCLE` | Bit 13 (`0x2000U`) | `○` | 右侧功能键 右 |
| `PS2_BUTTON_CROSS` | Bit 14 (`0x4000U`) | `×` | 右侧功能键 下 |
| `PS2_BUTTON_SQUARE` | Bit 15 (`0x8000U`) | `□` | 右侧功能键 左 |

---

### 5. 状态结构体 `PS2_Struct.state`（`PS2_State_t`）字段速查

| 字段 | 类型 | 取值范围 / 含义 | 业务用途 |
| :--- | :--- | :--- | :--- |
| `connected` | `bool` | `true` / `false` | 控制环最高优先级安全使能；`false` 时执行器必须停机 |
| `mode` | `PS2_Mode_t` | `PS2_MODE_ANALOG (2)` 红灯<br>`PS2_MODE_DIGITAL (1)` 绿灯<br>`PS2_MODE_UNKNOWN (0)` 断连 | 判断是否处于模拟摇杆模式（绿灯模式下四轴强制输出 `0`） |
| `lx`, `ly`, `rx`, `ry` | `int8_t` | **`-127 ~ +127`**（中位 `0`） | 直接喂给控制环：X 轴右正左负，**Y 轴上正下负**（已防 `+128` 溢出） |
| `raw_lx/ly/rx/ry` | `uint8_t` | `0 ~ 255`（中位 `0x7F/0x80`） | 底层原始采样值，用于标定/排查硬件电位器行程 |
| `btn_state` | `uint16_t` | 16 位位图（`1`=按下） | 当前所有按住的按键集合 |
| `btn_pressed` / `btn_released` | `uint16_t` | 16 位单帧边沿位图 | 本帧刚按下 / 刚松开的按键集合 |
| `last_valid_tick` | `uint32_t` | `HAL_GetTick()` 毫秒时间戳 | 内部看门狗计时依据 |
| `rx_ok_cnt` / `rx_err_cnt` | `uint32_t` | 累计帧数 | 通信健康度监测（压测算误码率：`err / (ok + err)`） |

---

### 6. 典型上层业务接入范式（安全控制环模板）

```c
/* 1. 安全底线：未连接直接停机 */
if (!PS2_Struct.state.connected)
{
    Motor_StopAll();
    return;
}

/* 2. 读取四轴模拟量（归一化到 -1.0f ~ +1.0f） */
float throttle = (float)PS2_Struct.state.ly / 127.0f;  /* 左摇杆前后 */
float steering = (float)PS2_Struct.state.rx / 127.0f;  /* 右摇杆左右 */

/* 3. 瞬态开关动作（边沿触发） */
if (PS2_IsButtonPressed(&PS2_Struct, PS2_BUTTON_START))
{
    Toggle_RobotEnable();
}
```

> **国产手柄手感优化小贴士（实战实测经验）**：  
> 实测发现部分第三方无线 PS2 手柄内部单片机自带约 `±16` 的中心硬件死区（推过死区直接从 `0` 跳到 `±17`），且在约 50%~60% 物理行程处达到满量程 `±127`。若用于精细控制小车/云台，可在业务层加两行**去台阶重映射 + Expo 曲线**：
> - 去台阶：`int16_t remapped = (abs(x) <= 16) ? 0 : (sign(x) * (abs(x) - 16) * 127 / 111);`
> - 二次 Expo 软化低速段：`int16_t expo = (remapped * abs(remapped)) / 127;`

---

## 四、进阶注意事项与高频排错表

### 1. 进阶扩展与架构边界提醒
- **严禁在方案 B 调用 `HAL_SPI_Receive_DMA`**：STM32F4 HAL 库在两线主机模式下会内部强行转调 `HAL_SPI_TransmitReceive_DMA` 并检查已被删除的 `hdmatx`，方案 B 必须坚持使用 `HAL_DMA_Start_IT` + 手动操作 `SPI_CR2_RXDMAEN` 与 `__HAL_SPI_ENABLE`。
- **单实例限制（方案 B）**：当前 `ps2_spi_dma.c` 使用文件内静态指针 `s_ps2_tim_handle` 将 `DMA_HandleTypeDef *` 回调桥接到 `PS2_Handle_t *`。单手柄完全够用；若未来同一块 MCU 需同时接 **2 个 PS2 手柄**，需把该指针扩展为小型数组按 `hdma == table[i]->hspi->hdmarx` 查找匹配。
- **FreeRTOS / 中断发起轮询扩展**：若未来把 `PS2_Startpoll_DMA` 放入定时器中断或独立高优先级任务，建议在 `PS2_Process` 中“拷贝 `rx_buf` 到 `raw[9]` + 清 `frame_ready = false`”这两行前后加关中断临界区（耗时 `< 0.5 µs`），彻底杜绝极小概率的并发打断。
- **判空加固**：当前内联查询函数 `PS2_IsButtonDown / Pressed / Released` 假设调用方传入非空句柄指针，调用时请确保传 `&PS2_Struct` 等有效地址。

### 2. 高频故障排错速查

| 现象 | 根因定位 | 解决动作 |
| :--- | :--- | :--- |
| `rx_buf` 全为 `0x00` | `VCC` 未供 3.3V、`MISO (PB14)` 未开上拉、或 `DAT` 断路 | 测 `VCC` 电压；检查 CubeMX `MISO` Pull-up 与接线 |
| `rx_buf` 全为 `0xFF` | 手柄未配对/休眠、`DAT/CMD` 接反、`CS` 未拉低或 `CLK` 无输出 | 确认接收器与手柄灯常亮；核对转接板丝印与 `CS` 引脚 |
| 方案 A 下 `rx_buf[1]=0xE7, [2]=0x68` 且按键错位到 `rx_buf[5]` | 无线接收器响应偏慢，不适应零字节间隔连续 DMA | 保持 **`PS2_USE_TIM6_DMA = 1`**（方案 B，TIM6 75 µs）；若仍偶发错位将 `TIM6 ARR` 调至 `89`（90 µs） |
| 一直返回 `HAL_BUSY` | 未开启 `DMA1_Stream3` 中断、句柄放在 CCM RAM、或 `PS2_Init` 漏注册回调 | 检查 `stm32f4xx_it.c`、`.map` 地址（须 `0x2000xxxx`）与 `PS2_Init` 是否返回提前 |
| Y 轴静止输出 `+1` 而非 `0` | `PS2_DEATH_ZONE` 设为 `1`，而静止原始值 `0x7F` 取反为 `+1` | 将 `PS2_DEATH_ZONE` 调回 `2 ~ 6` |
| 串口乱码但 SPI 正常 | 开发板实际外部晶振（如 25 MHz）与 CubeMX 配置（8 MHz）不匹配 | 核对板载晶振丝印并修正 `HSE_VALUE` 与 PLL `PLLM` 分频 |
