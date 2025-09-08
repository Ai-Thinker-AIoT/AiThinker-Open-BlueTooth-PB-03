/**************************************************************************************************

    Phyplus Microelectronics Limited confidential and proprietary.
    All rights reserved.

    IMPORTANT: All rights of this software belong to Phyplus Microelectronics
    Limited ("Phyplus"). Your use of this Software is limited to those
    specific rights granted under  the terms of the business contract, the
    confidential agreement, the non-disclosure agreement and any other forms
    of agreements as a customer or a partner of Phyplus. You may not use this
    Software unless you agree to abide by the terms of these agreements.
    You acknowledge that the Software may not be modified, copied,
    distributed or disclosed unless embedded on a Phyplus Bluetooth Low Energy
    (BLE) integrated circuit, either as a product or is integrated into your
    products.  Other than for the aforementioned purposes, you may not use,
    reproduce, copy, prepare derivative works of, modify, distribute, perform,
    display or sell this Software and/or its documentation for any purposes.

    YOU FURTHER ACKNOWLEDGE AND AGREE THAT THE SOFTWARE AND DOCUMENTATION ARE
    PROVIDED AS IS WITHOUT WARRANTY OF ANY KIND, EITHER EXPRESS OR IMPLIED,
    INCLUDING WITHOUT LIMITATION, ANY WARRANTY OF MERCHANTABILITY, TITLE,
    NON-INFRINGEMENT AND FITNESS FOR A PARTICULAR PURPOSE. IN NO EVENT SHALL
    PHYPLUS OR ITS SUBSIDIARIES BE LIABLE OR OBLIGATED UNDER CONTRACT,
    NEGLIGENCE, STRICT LIABILITY, CONTRIBUTION, BREACH OF WARRANTY, OR OTHER
    LEGAL EQUITABLE THEORY ANY DIRECT OR INDIRECT DAMAGES OR EXPENSES
    INCLUDING BUT NOT LIMITED TO ANY INCIDENTAL, SPECIAL, INDIRECT, PUNITIVE
    OR CONSEQUENTIAL DAMAGES, LOST PROFITS OR LOST DATA, COST OF PROCUREMENT
    OF SUBSTITUTE GOODS, TECHNOLOGY, SERVICES, OR ANY CLAIMS BY THIRD PARTIES
    (INCLUDING BUT NOT LIMITED TO ANY DEFENSE THEREOF), OR OTHER SIMILAR COSTS.

**************************************************************************************************/

/**************************************************************************************************
    Filename:       dmac_demo.c
    Revised:        $Date $
    Revision:       $Revision $


**************************************************************************************************/

/*********************************************************************
    INCLUDES
*/
#include "string.h"
#include "OSAL.h"
#include "dmac_demo.h"
#include "log.h"

#include "gpio.h"
#include "clock.h"

#include "pwrmgr.h"
#include "error.h"
#include "dma.h"
#include "flash.h"
#include "spi.h"

static uint8 dma_TaskID;



void dma_chx_cb(DMA_CH_t ch)
{
	if(ch==DMA_CH_0)
	{
		LOG("\ndma ch0 done!!!\n");
		osal_start_timerEx(dma_TaskID, DMA_DEMO_CH0_TX, 500);
	}
	else if(ch==DMA_CH_1)
	{
		LOG("\ndma ch1 done!!!\n");
		osal_start_timerEx(dma_TaskID, DMA_DEMO_CH1_TX, 500);
	}
    
}

hal_spi_t spi0 =
{
    .spi_index = SPI0,
};

spi_Cfg_t s_spi0_cfg =
{
    .sclk_pin = GPIO_P23,
    .ssn_pin = GPIO_P24,
    .MOSI = GPIO_P25,
    .MISO = GPIO_P26,

    .baudrate = 4000000,
    .spi_tmod = SPI_TXD,
    .spi_scmod = SPI_MODE0,
#if DMAC_USE
    .dma_tx_enable=TRUE,
    .dma_rx_enable=FALSE,
#endif
    .int_mode = FALSE,
    .force_cs = FALSE,
    //.evt_handler = spi0_cb,
	.evt_handler = NULL,
};

hal_spi_t spi1 =
{
    .spi_index = SPI1,
};

spi_Cfg_t s_spi1_cfg =
{
    .sclk_pin = GPIO_P31,
    .ssn_pin = GPIO_P32,
    .MOSI = GPIO_P33,
    .MISO = GPIO_P34,

    .baudrate = 4000000,
    .spi_tmod = SPI_TXD,
    .spi_scmod = SPI_MODE0,
#if DMAC_USE
    .dma_tx_enable=TRUE,
    .dma_rx_enable=FALSE,
#endif
    .int_mode = FALSE,
    .force_cs = FALSE,
    //.evt_handler = spi0_cb,
	.evt_handler = NULL,
};


uint8_t spi_dma_config(hal_spi_t spix,spi_Cfg_t spi_cfg,uint8_t* tx_buf,uint16_t tx_len,DMA_CH_t dma_ch,uint8_t dma_int)
{
	HAL_DMA_t ch_cfg;
	DMA_CH_CFG_t cfg;
	
	ch_cfg.dma_channel = dma_ch;
	ch_cfg.evt_handler = dma_chx_cb;
	hal_dma_init_channel(ch_cfg);
	
	AP_SSI_TypeDef* Ssix = NULL;
	Ssix = (spix.spi_index == SPI0) ? AP_SPI0 : AP_SPI1;
	
	Ssix->DMACR &= 0x01;  
	cfg.transf_size = tx_len;
	cfg.sinc = DMA_INC_INC;
	cfg.src_tr_width = DMA_WIDTH_BYTE;
	cfg.src_msize = DMA_BSIZE_1;
	cfg.src_addr = (uint32_t)tx_buf;
	cfg.dinc = DMA_INC_NCHG;
	cfg.dst_tr_width = DMA_WIDTH_BYTE;
	cfg.dst_msize = DMA_BSIZE_1;
	cfg.dst_addr =(uint32_t)&(Ssix->DataReg);
	cfg.enable_int = dma_int; 
	Ssix->DMACR |= 0x02;
	Ssix->DMATDLR = 0; 
	uint8_t retval = hal_dma_config_channel(dma_ch,&cfg);
	
	LOG("dam config ret is :%d\n",retval);
	return retval;
    
}

uint8_t spi0_tx_buf[]={1,2,3,4,5,6,7,8,9,10};
uint8_t spi1_tx_buf[]={1,2,3,4,5,6,7,8,9,10};
void DMA_Demo_Init(uint8 task_id )
{
	dma_TaskID = task_id;
    LOG("dma demo start...\n");
	hal_dma_deinit();
	hal_spi_bus_deinit(&spi0);
	hal_spi_bus_deinit(&spi1);
	hal_dma_init();
	hal_spi_init(spi0.spi_index);
	hal_spi_bus_init(&spi0, s_spi0_cfg);
	hal_spi_init(spi1.spi_index);
	hal_spi_bus_init(&spi1, s_spi1_cfg);
	
	osal_start_timerEx(dma_TaskID, DMA_DEMO_CH0_TX, 100);
	osal_start_timerEx(dma_TaskID, DMA_DEMO_CH1_TX, 200);	
}

uint16 DMA_ProcessEvent( uint8 task_id, uint16 events )
{
    if(task_id != dma_TaskID)
    {
        return 0;
    }

    if( events & DMA_DEMO_CH0_TX)
    { 
		LOG("DMA_DEMO_CH0_TX\n");
		if(spi_dma_config(spi0,s_spi0_cfg,spi0_tx_buf,sizeof(spi0_tx_buf),DMA_CH_0,TRUE)==PPlus_SUCCESS)
		{
			hal_dma_stop_channel(DMA_CH_0);
			//spi0_tx_buf[0]++;
			uint8_t ret=hal_dma_start_channel(DMA_CH_0);
			LOG("start ret is %d\n",ret);
		}
					
		return (events ^ DMA_DEMO_CH0_TX);
	}
	
	if( events & DMA_DEMO_CH1_TX)
    { 
		LOG("DMA_DEMO_CH1_TX\n");
		if(spi_dma_config(spi1,s_spi1_cfg,spi1_tx_buf,sizeof(spi1_tx_buf),DMA_CH_1,TRUE)==PPlus_SUCCESS)
		{
			hal_dma_stop_channel(DMA_CH_1);
			//spi1_tx_buf[0]++;
			uint8_t ret=hal_dma_start_channel(DMA_CH_1);
			LOG("start ret is %d\n",ret);
		}		
		return (events ^ DMA_DEMO_CH1_TX);
	}
    return 0;
}

/*********************************************************************
*********************************************************************/
