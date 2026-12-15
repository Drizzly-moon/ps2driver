#include "ps2_spi_dma.h"
#include <string.h>
/* ----内联函数---- */
//拉高CS
static void PS2_CS_Pin_Set (const PS2_Handle_t *hps2) {
    HAL_GPIO_WritePin(hps2->cs_port, hps2->cs_pin, GPIO_PIN_SET);
}
//拉低CS
static void PS2_CS_Pin_Reset (const PS2_Handle_t *hps2) {
    HAL_GPIO_WritePin(hps2->cs_port, hps2->cs_pin, GPIO_PIN_RESET);
}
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
/* ----初始化函数---- */
void PS2_Init(PS2_Handle_t *hps2_in, SPI_HandleTypeDef *hspi_in, GPIO_TypeDef *cs_port_in,  uint16_t cs_pin_in) {
        if (hps2_in == NULL || hspi_in == NULL || cs_port_in == NULL ||cs_pin_in == 0U)
        {
            return ;
        }//检查内存安全，如果传入空指针直接退出
        memset(hps2_in, 0, sizeof(*hps2_in));//将整个 *hps2 内存全部清 0
//绑定硬件资源 
        hps2_in->hspi = hspi_in;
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
    hps2->dma_busy = true;
    PS2_CS_Pin_Reset(hps2);
    PS2_DelayUs(10);
   HAL_StatusTypeDef status = HAL_SPI_TransmitReceive_DMA(hps2->hspi, hps2->tx_buf, hps2->rx_buf, sizeof(hps2->tx_buf));
    if ( status == HAL_OK)
    {
        return HAL_OK;
    }
    else
    {
        PS2_CS_Pin_Set(hps2);
        hps2->dma_busy = false;
        hps2->state.rx_err_cnt++;
        return status;
    }

}
/* ----spi-DMA接收完成处理函数---- */
void PS2_DMA_RxCpltHandler(PS2_Handle_t *hps2){
    uint32_t timeout = 1000;
    if (hps2 == NULL || hps2->hspi == NULL)
    {
        return;
    }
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
    HAL_SPI_Abort_IT(hps2-> hspi);
    PS2_CS_Pin_Set(hps2);
    hps2->dma_busy = false;
    hps2->state.rx_err_cnt++;
    return;
}
bool PS2_Process(PS2_Handle_t *hps2){
//    return 0;
    if (hps2 == NULL){
        return false;
    }
    uint8_t raw[9];
    if ( hps2->frame_ready == true)
    {
        memcpy(raw, hps2->rx_buf, PS2_FRAME_LENGTH);
        hps2->frame_ready = false;
        if (raw[0] = PS2_HEADER_ACK && raw[1] = )
        {
            /* code */
        }
        
    }
    

}
