#ifndef PS2_SPI_DMA_H
#define PS2_SPI_DMA_H

#include "stm32f4xx_hal.h"
#include <stdbool.h>
#include <stdint.h>

/* ----定义配置协议常量---- */
#define PS2_USE_TIM6_DMA 1 //是否启用TIM6延时对齐，true = 1
#define PS2_FRAME_LENGTH 9 // 数据包长度
#define PS2_DEATH_ZONE 2   // 摇杆死区范围
#define PS2_TIMEOUT 200    // 超时时间
#define PS2_HEADER_ACK 0xFFU
/* ----主机发送命令---- */

#define PS2_CMD_START 0x01U // 开始命令
#define PS2_CMD_RQST 0x42U   // 请求命令

/* ----手柄ID(byte1)---- */

#define PS2_ID_DIGITAL_GREEN 0x41U //标准数字手柄,亮绿灯
#define PS2_ID_ANALOG_RED 0x73U //模拟手柄，亮红灯
#define PS2_ID_ANALOG_CONFIG 0xF3U //配置模式
//#define PS2_NC_CMD 0x23U //ps2协议定义中的一种手柄类型，没有用

/* ----数据起始标识(byte2)---- */
#define PS2_DATA_READY_FLAG 0x5AU // 数据起始标识
/* ----16位按键掩码(byte3·byte4)---- */
#define PS2_BUTTON_SELECT       (1U << 0)  // 按键1
#define PS2_BUTTON_L3           (1U << 1)     
#define PS2_BUTTON_R3           (1U << 2)
#define PS2_BUTTON_START        (1U << 3)
#define PS2_BUTTON_UP           (1U << 4)
#define PS2_BUTTON_RIGHT        (1U << 5)
#define PS2_BUTTON_DOWN         (1U << 6)
#define PS2_BUTTON_LEFT         (1U << 7)

#define PS2_BUTTON_L2           (1U << 8)
#define PS2_BUTTON_R2           (1U << 9)
#define PS2_BUTTON_L1           (1U << 10)
#define PS2_BUTTON_R1           (1U << 11)
#define PS2_BUTTON_TRIANGLE     (1U << 12)
#define PS2_BUTTON_CIRCLE       (1U << 13)
#define PS2_BUTTON_CROSS        (1U << 14)
#define PS2_BUTTON_SQUARE       (1U << 15)
typedef enum 
{
    PS2_MODE_DIGITAL = 1, // 数字模式
    PS2_MODE_ANALOG = 2,  // 模拟模式
    PS2_MODE_CONFIG = 3,   // 配置模式 
    PS2_MODE_UNKNOWN = 0 // 未知模式
} PS2_Mode_t;



typedef struct {
    bool connected; // 手柄连接状态 true = 已连接
    PS2_Mode_t mode; // 手柄模式

/* ----按键状态（16bit掩码）---- */    

    uint16_t btn_state; // 按键当前状态
    uint16_t btn_prev; // 按键前一帧状态
    uint16_t btn_pressed; // 按键按下状态
    uint16_t btn_released; // 按键松开状态

/* ----摇杆原始值（8bit，0~255）---- */   

    uint8_t raw_rx;
    uint8_t raw_ry;
    uint8_t raw_lx;
    uint8_t raw_ly;

/* ----摇杆归一化结果（8bit，+-127）---- */   

    int8_t rx;
    int8_t ry;
    int8_t lx;
    int8_t ly;

    uint32_t last_valid_tick; // 上次接收到有效数据的时间戳
    uint32_t rx_ok_cnt; // 接收成功计数
    uint32_t rx_err_cnt; // 接收错误计数
} PS2_State_t;

typedef struct {
    SPI_HandleTypeDef *hspi; // SPI句柄,建议spi2/3 ，完全不建议spi1

    uint8_t tx_buf[PS2_FRAME_LENGTH]; // 发送缓冲区
    uint8_t rx_buf[PS2_FRAME_LENGTH]; // 接收缓冲区

    GPIO_TypeDef *cs_port; // CS引脚端口
    uint16_t cs_pin; // CS引脚编号

    PS2_State_t state; // 手柄状态结构体
    volatile bool dma_busy;
    volatile bool frame_ready;
    #if PS2_USE_TIM6_DMA
    TIM_HandleTypeDef *htim;
    #endif 
} PS2_Handle_t;



void PS2_Init
(  
    #if PS2_USE_TIM6_DMA
    TIM_HandleTypeDef *htim_in,
    #endif
    PS2_Handle_t *hps2_in, SPI_HandleTypeDef *hspi_in, GPIO_TypeDef *cs_port_in,  uint16_t cs_pin_in);

HAL_StatusTypeDef PS2_Startpoll_DMA(PS2_Handle_t *hps2);

bool PS2_Process(PS2_Handle_t *hps2);// 处理接收到的数据包，返回true表示有新数据包可用

void PS2_DMA_RxCpltHandler(PS2_Handle_t *hps2);//spi dma接收完成回调函数中使用

void PS2_DMA_ErrorHandler(PS2_Handle_t *hps2);//spi HAL_SPI_ErrorCallback() 中调用，异常处理


/* ----按键状态查看内联函数---- */    
static inline bool PS2_IsButtonDown(const PS2_Handle_t *hps2, uint16_t mask)
{
    return (hps2->state.connected && ((hps2->state.btn_state & mask) != 0U));
}

static inline bool PS2_IsButtonPressed(const PS2_Handle_t *hps2, uint16_t mask)
{
    return (hps2->state.connected && ((hps2->state.btn_pressed & mask) != 0U));
}

static inline bool PS2_IsButtonReleased(const PS2_Handle_t *hps2, uint16_t mask)
{
    return (hps2->state.connected && ((hps2->state.btn_released & mask) != 0U));
}
#endif /* PS2_SPI_DMA_H */
