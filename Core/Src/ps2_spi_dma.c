#include "ps2_spi_dma.h"
#include <string.h>
#if PS2_USE_TIM6_DMA
static PS2_Handle_t *s_ps2_tim_handle = NULL;

static void PS2_TIM6_RxCpltCallback(DMA_HandleTypeDef *hdma)
{
    if (s_ps2_tim_handle != NULL && s_ps2_tim_handle->hspi != NULL &&
        hdma == s_ps2_tim_handle->hspi->hdmarx)
    {
        PS2_DMA_RxCpltHandler(s_ps2_tim_handle);
    }
}

static void PS2_TIM6_RxErrorCallback(DMA_HandleTypeDef *hdma)
{
    if (s_ps2_tim_handle != NULL && s_ps2_tim_handle->hspi != NULL &&
        hdma == s_ps2_tim_handle->hspi->hdmarx)
    {
        PS2_DMA_ErrorHandler(s_ps2_tim_handle);
    }
}
#endif
/* ----内联函数---- */
//拉高CS
static void PS2_CS_Pin_Set (const PS2_Handle_t *hps2) {
    HAL_GPIO_WritePin(hps2->cs_port, hps2->cs_pin, GPIO_PIN_SET);
}
//拉低CS
static void PS2_CS_Pin_Reset (const PS2_Handle_t *hps2) {
    HAL_GPIO_WritePin(hps2->cs_port, hps2->cs_pin, GPIO_PIN_RESET);
}
#if !PS2_USE_TIM6_DMA
//提供微秒级延时
static void PS2_DelayUs(uint32_t us)
{
    /* SystemCoreClock = 168000000，每微秒约循环 42 次 */
    volatile uint32_t count = us * (SystemCoreClock / 1000000U / 4U);
    while (count > 0U)
    {
        __NOP();
        count--;
    }
}
#endif
static int8_t PS2_NormalizeAxis(uint8_t raw, bool invert)
{
    int16_t val = (int16_t)raw - 128;
    if (invert)
    {
        val = (int16_t)(-val);
    }
    if (val > 127)
    {
        val = 127;
    }
    else if (val < -127)
    {
        val = -127;
    }
    if (val > -PS2_DEATH_ZONE && val < PS2_DEATH_ZONE)
    {
        val = 0;
    }
    return (int8_t)val;
}
static void PS2_ClearOutputs(PS2_Handle_t *hps2)
{
    hps2->state.connected = false;
    hps2->state.mode = PS2_MODE_UNKNOWN;
    hps2->state.btn_pressed = 0U;
    hps2->state.btn_prev = 0U;
    hps2->state.btn_state = 0U;
    hps2->state.btn_released = 0U;
    hps2->state.raw_rx = 0x80U;
    hps2->state.raw_ry = 0x80U;
    hps2->state.raw_lx = 0x80U;
    hps2->state.raw_ly = 0x80U;
    hps2->state.rx = 0;
    hps2->state.ry = 0;
    hps2->state.lx = 0;
    hps2->state.ly = 0;
}
/* ----初始化函数---- */
void PS2_Init(  
    #if PS2_USE_TIM6_DMA
    TIM_HandleTypeDef *htim_in,
    #endif
    PS2_Handle_t *hps2_in, SPI_HandleTypeDef *hspi_in, GPIO_TypeDef *cs_port_in,  uint16_t cs_pin_in)
     {
        if (hps2_in == NULL || hspi_in == NULL || cs_port_in == NULL ||cs_pin_in == 0U
            #if PS2_USE_TIM6_DMA
            || htim_in == NULL || htim_in->hdma[TIM_DMA_ID_UPDATE] == NULL || hspi_in->hdmarx == NULL
            #endif
        )
        {
            return ;
        }//检查内存安全，如果传入空指针直接退出
        memset(hps2_in, 0, sizeof(*hps2_in));//将整个 *hps2 内存全部清 0
//绑定硬件资源 

        hps2_in->hspi = hspi_in;
        #if PS2_USE_TIM6_DMA
        hps2_in->htim = htim_in;
        s_ps2_tim_handle = hps2_in;
        hps2_in->hspi->hdmarx->XferCpltCallback  = PS2_TIM6_RxCpltCallback;
        hps2_in->hspi->hdmarx->XferErrorCallback = PS2_TIM6_RxErrorCallback;
        #endif
        hps2_in->cs_port = cs_port_in;
        hps2_in->cs_pin = cs_pin_in;
//预装默认命令帧头
        hps2_in->tx_buf[0] = PS2_CMD_START ; hps2_in->tx_buf[1] = PS2_CMD_RQST;
//拉高 CS 进入空闲态,完成初始化
        PS2_CS_Pin_Set(hps2_in);
}
/* ----请求手柄状态函数---- */
HAL_StatusTypeDef PS2_Startpoll_DMA(PS2_Handle_t *hps2){
//检查是否可用
    if (hps2 == NULL || hps2->hspi == NULL)
    {
        return HAL_ERROR;
    }//判断是否空指针
    
    if (hps2 ->dma_busy == true)
    {
        return HAL_BUSY;
    }//判断dma是否忙
    memset(hps2->tx_buf, 0, sizeof(hps2->tx_buf));
    hps2->tx_buf[0] = PS2_CMD_START; hps2->tx_buf[1] = PS2_CMD_RQST;

    #if PS2_USE_TIM6_DMA
    __HAL_TIM_DISABLE(hps2->htim);
    __HAL_TIM_DISABLE_DMA(hps2->htim, TIM_DMA_UPDATE);
    if (__HAL_SPI_GET_FLAG(hps2->hspi, SPI_FLAG_RXNE) != RESET ||
    __HAL_SPI_GET_FLAG(hps2->hspi, SPI_FLAG_OVR)  != RESET)
{
    __HAL_SPI_CLEAR_OVRFLAG(hps2->hspi);
}
    #endif
    hps2->dma_busy = true;
    PS2_CS_Pin_Reset(hps2);
    #if !PS2_USE_TIM6_DMA
    PS2_DelayUs(10);
   HAL_StatusTypeDef status = HAL_SPI_TransmitReceive_DMA(hps2->hspi, hps2->tx_buf, hps2->rx_buf, sizeof(hps2->tx_buf));

    #endif
    #if PS2_USE_TIM6_DMA
    HAL_StatusTypeDef status =  HAL_DMA_Start_IT(hps2->hspi->hdmarx, (uint32_t)&hps2->hspi->Instance->DR, (uint32_t)hps2->rx_buf, PS2_FRAME_LENGTH);

    #endif
    if ( status != HAL_OK)

    {
        PS2_CS_Pin_Set(hps2);
        hps2->dma_busy = false;
        hps2->state.rx_err_cnt++;
        return status;
    }
    #if PS2_USE_TIM6_DMA
    SET_BIT(hps2->hspi->Instance->CR2, SPI_CR2_RXDMAEN);
    __HAL_SPI_ENABLE(hps2->hspi);
    HAL_DMA_Start_IT(hps2->htim->hdma[TIM_DMA_ID_UPDATE], (uint32_t)hps2->tx_buf, (uint32_t)&hps2->hspi->Instance->DR, PS2_FRAME_LENGTH);
    uint32_t preload = (hps2->htim->Init.Period >= 15U) ? (hps2->htim->Init.Period - 15U) : 0U;
    __HAL_TIM_SET_COUNTER(hps2->htim, preload);
    __HAL_TIM_CLEAR_FLAG(hps2->htim, TIM_FLAG_UPDATE);
    __HAL_TIM_ENABLE_DMA(hps2->htim, TIM_DMA_UPDATE);
    __HAL_TIM_ENABLE(hps2->htim);

    #endif
    return HAL_OK;
}
/* ----spi-DMA接收完成处理函数---- */
void PS2_DMA_RxCpltHandler(PS2_Handle_t *hps2){
    uint32_t timeout = 1000;
    if (hps2 == NULL || hps2->hspi == NULL)
    {
        return;
    }
    #if PS2_USE_TIM6_DMA
    /* 1. 停掉 TIM6 节拍器，关掉 TIM6 的 DMA 触发和 SPI2 接收 DMA 请求 */
    __HAL_TIM_DISABLE(hps2->htim);
    __HAL_TIM_DISABLE_DMA(hps2->htim, TIM_DMA_UPDATE);
    CLEAR_BIT(hps2->hspi->Instance->CR2, SPI_CR2_RXDMAEN);

    /* 2. 兜底检查：如果 TIM6 的发送 DMA 还没回到 READY，强行中止它 */
    if (hps2->htim->hdma[TIM_DMA_ID_UPDATE]->State != HAL_DMA_STATE_READY)
    {
        HAL_DMA_Abort(hps2->htim->hdma[TIM_DMA_ID_UPDATE]);
    }
#endif
    while (__HAL_SPI_GET_FLAG(hps2->hspi, SPI_FLAG_BSY) != RESET)
    {
        timeout--;
        if (timeout == 0 || timeout >= 1000)
        {
            PS2_DMA_ErrorHandler(hps2);
            return;
        }
        
    }
    PS2_CS_Pin_Set(hps2);
    hps2->frame_ready = true;
    hps2->dma_busy = false;
}
void PS2_DMA_ErrorHandler(PS2_Handle_t *hps2){
    if (hps2 == NULL || hps2 ->hspi == NULL)
    {
        return;
    }
    #if PS2_USE_TIM6_DMA
    /* 1. 拍急停：停 TIM6、关 TIM6 DMA 触发、关 SPI2 接收 DMA 请求 */
    __HAL_TIM_DISABLE(hps2->htim);
    __HAL_TIM_DISABLE_DMA(hps2->htim, TIM_DMA_UPDATE);
    CLEAR_BIT(hps2->hspi->Instance->CR2, SPI_CR2_RXDMAEN);

    /* 2. 强行叫停收、发两条 DMA，重置回 READY 状态 */
    if (hps2->hspi->hdmarx != NULL)
    {
        HAL_DMA_Abort(hps2->hspi->hdmarx);
    }
    if (hps2->htim != NULL && hps2->htim->hdma[TIM_DMA_ID_UPDATE] != NULL)
    {
        HAL_DMA_Abort(hps2->htim->hdma[TIM_DMA_ID_UPDATE]);
    }
#else
    HAL_SPI_Abort_IT(hps2->hspi);
#endif
    PS2_CS_Pin_Set(hps2);
    hps2->dma_busy = false;
    hps2->state.rx_err_cnt++;
    return;
}
bool PS2_Process(PS2_Handle_t *hps2)
{
    if (hps2 == NULL)
    {
        return false;
    }

    uint32_t now = HAL_GetTick();

    if (!hps2->frame_ready)
    {
        if (hps2->state.connected &&
            ((uint32_t)(now - hps2->state.last_valid_tick) > PS2_TIMEOUT))
        {
            PS2_ClearOutputs(hps2);
        }
        return false;
    }

    /* 并发防撕裂快照：先拷贝到局部数组，再清除 frame_ready */
    uint8_t raw[PS2_FRAME_LENGTH];
    memcpy(raw, hps2->rx_buf, PS2_FRAME_LENGTH);
    hps2->frame_ready = false;

    /* 三条件帧头校验：Byte0=0xFF, Byte2=0x5A, Byte1=0x41 或 0x73 */
    bool id_valid = (raw[1] == PS2_ID_DIGITAL_GREEN) || (raw[1] == PS2_ID_ANALOG_RED);
    if ((raw[0] != PS2_HEADER_ACK) || (raw[2] != PS2_DATA_READY_FLAG) || (!id_valid))
    {
        hps2->state.rx_err_cnt++;
        if (hps2->state.connected &&
            ((uint32_t)(now - hps2->state.last_valid_tick) > PS2_TIMEOUT))
        {
            PS2_ClearOutputs(hps2);
        }
        return false;
    }

    /* 合法帧：更新连接状态、模式与统计 */
    hps2->state.connected = true;
    hps2->state.last_valid_tick = now;
    hps2->state.rx_ok_cnt++;
    hps2->state.mode = (raw[1] == PS2_ID_ANALOG_RED) ? PS2_MODE_ANALOG : PS2_MODE_DIGITAL;

    /* 16 键并行位解包与上升沿/下降沿检测 */
    uint16_t raw16 = (uint16_t)raw[3] | ((uint16_t)raw[4] << 8);
    uint16_t pressed_mask = (uint16_t)(~raw16);

    hps2->state.btn_state    = pressed_mask;
    hps2->state.btn_pressed  = (uint16_t)(pressed_mask & (uint16_t)(~hps2->state.btn_prev));
    hps2->state.btn_released = (uint16_t)((uint16_t)(~pressed_mask) & hps2->state.btn_prev);
    hps2->state.btn_prev     = pressed_mask;

    /* 四轴摇杆处理（红灯归一化，绿灯强制清零） */
    if (hps2->state.mode == PS2_MODE_ANALOG)
    {
        hps2->state.raw_rx = raw[5];
        hps2->state.raw_ry = raw[6];
        hps2->state.raw_lx = raw[7];
        hps2->state.raw_ly = raw[8];

        hps2->state.rx = PS2_NormalizeAxis(raw[5], false);
        hps2->state.ry = PS2_NormalizeAxis(raw[6], true);
        hps2->state.lx = PS2_NormalizeAxis(raw[7], false);
        hps2->state.ly = PS2_NormalizeAxis(raw[8], true);
    }
    else
    {
        hps2->state.raw_rx = 0x80U;
        hps2->state.raw_ry = 0x80U;
        hps2->state.raw_lx = 0x80U;
        hps2->state.raw_ly = 0x80U;
        hps2->state.rx = 0;
        hps2->state.ry = 0;
        hps2->state.lx = 0;
        hps2->state.ly = 0;
    }

    return true;
}

