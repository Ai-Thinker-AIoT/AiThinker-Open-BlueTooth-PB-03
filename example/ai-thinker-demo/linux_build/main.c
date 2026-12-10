/**************************************************************************************************
 * @file    main.c
 * @brief   Hardware entry point for PB-03 pure BLE Peripheral + PhyPlus Original OTA (Linux/GCC).
 *
 * Keeps chip bring-up identical to Keil5 BLE Peripheral projects (clocks, low-power IO,
 * RAM retention, BLE controller/host memory pools, RF PHY, watchdog, and P20 DTM check)
 * and immediately hands off to app_main() (OSAL).
 **************************************************************************************************/

#include "app_bootstrap.h"
#include "board_config.h"
#include "bsp_log.h"

#include "bus_dev.h"
#include "clock.h"
#include "flash.h"
#include "gpio.h"
#include "host_cfg.h"
#include "jump_function.h"
#include "log.h"
#include "mcu.h"
#include "pwrmgr.h"
#include "rf_phy_driver.h"
#include "timer.h"
#include "version.h"
#include "watchdog.h"

extern void init_config(void);
extern void hal_rom_boot_init(void);
extern void ll_osalmem_init(osalMemHdr_t *hdr, uint32 size);

/*===========================================================================
 * BLE Controller & OSAL Memory Pools (aligned with Keil5 single-peripheral)
 *===========================================================================*/
#define BLE_MAX_ALLOW_CONNECTION        1u
#define BLE_MAX_ALLOW_PKT_PER_EVENT_TX  2u
#define BLE_MAX_ALLOW_PKT_PER_EVENT_RX  2u
#define BLE_PKT_VERSION                 BLE_PKT_VERSION_5_1

#define BLE_PKT_BUF_SIZE \
    (((BLE_PKT_VERSION == BLE_PKT_VERSION_5_1) ? 1u : 0u) * BLE_PKT51_LEN + \
     ((BLE_PKT_VERSION == BLE_PKT_VERSION_4_0) ? 1u : 0u) * BLE_PKT40_LEN + \
     (sizeof(struct ll_pkt_desc) - 2u))

#define BLE_CONN_BUF_SIZE               (BLE_MAX_ALLOW_CONNECTION * BLE_PKT_BUF_SIZE)
#define LARGE_HEAP_SIZE                 (3u * 1024u)
#define LL_LINKBUF_CFG_NUM              0u
#define LL_PKT_BUFSIZE                  280u
#define LL_LINK_HEAP_SIZE               ((BLE_MAX_ALLOW_CONNECTION * 3u + LL_LINKBUF_CFG_NUM) * LL_PKT_BUFSIZE)

ALIGN4_U8     g_pConnectionBuffer[BLE_CONN_BUF_SIZE];
llConnState_t pConnContext[BLE_MAX_ALLOW_CONNECTION];
ALIGN4_U8     g_largeHeap[LARGE_HEAP_SIZE];
ALIGN4_U8     g_llLinkHeap[LL_LINK_HEAP_SIZE];

volatile uint8    g_clk32K_config;
volatile sysclk_t g_spif_clk_config;

static void hal_low_power_io_init(void)
{
    static const ioinit_cfg_t io_init[] =
    {
        /* TSOP6252 10 IO */
        { GPIO_P02, GPIO_FLOATING   }, /* SWD */
        { GPIO_P03, GPIO_FLOATING   }, /* SWD */
        { GPIO_P09, GPIO_PULL_UP    }, /* UART0 TX */
        { GPIO_P10, GPIO_PULL_UP    }, /* UART0 RX */
        { GPIO_P11, GPIO_PULL_DOWN  },
        { GPIO_P14, GPIO_PULL_DOWN  },
        { GPIO_P15, GPIO_PULL_DOWN  },
        { GPIO_P16, GPIO_FLOATING   },
        { GPIO_P18, GPIO_PULL_DOWN  },
        { GPIO_P20, GPIO_PULL_DOWN  },
#if (SDK_VER_CHIP == __DEF_CHIP_QFN32__)
        /* QFN32 extra IO */
        { GPIO_P00, GPIO_PULL_DOWN  },
        { GPIO_P01, GPIO_PULL_DOWN  },
        { GPIO_P07, GPIO_PULL_DOWN  },
        { GPIO_P17, GPIO_FLOATING   }, /* 32k XTAL */
        { GPIO_P23, GPIO_PULL_DOWN  },
        { GPIO_P24, GPIO_PULL_DOWN  },
        { GPIO_P25, GPIO_PULL_DOWN  },
        { GPIO_P26, GPIO_PULL_DOWN  },
        { GPIO_P27, GPIO_PULL_DOWN  },
        { GPIO_P31, GPIO_PULL_DOWN  },
        { GPIO_P32, GPIO_PULL_DOWN  },
        { GPIO_P33, GPIO_PULL_DOWN  },
        { GPIO_P34, GPIO_PULL_DOWN  },
#endif
    };

    for (uint8_t i = 0u; i < (uint8_t)(sizeof(io_init) / sizeof(io_init[0])); i++)
    {
        hal_gpio_pull_set(io_init[i].pin, io_init[i].type);
    }

    DCDC_CONFIG_SETTING(0x0a);
    DCDC_REF_CLK_SETTING(1);
    DIG_LDO_CURRENT_SETTING(0x01);
    hal_pwrmgr_RAM_retention(RET_SRAM0 | RET_SRAM1);
    hal_pwrmgr_RAM_retention_set();
    hal_pwrmgr_LowCurrentLdo_enable();
}

static void ble_mem_init_config(void)
{
    ll_osalmem_init((osalMemHdr_t *)g_llLinkHeap, LL_LINK_HEAP_SIZE);
    osal_mem_set_heap((osalMemHdr_t *)g_largeHeap, LARGE_HEAP_SIZE);
    LL_InitConnectContext(pConnContext,
                          g_pConnectionBuffer,
                          BLE_MAX_ALLOW_CONNECTION,
                          BLE_MAX_ALLOW_PKT_PER_EVENT_TX,
                          BLE_MAX_ALLOW_PKT_PER_EVENT_RX,
                          BLE_PKT_VERSION);
    Host_InitContext(MAX_NUM_LL_CONN,
                     glinkDB, glinkCBs,
                     smPairingParam,
                     gMTU_Size,
                     gAuthenLink,
                     l2capReassembleBuf, l2capSegmentBuf,
                     gattClientInfo,
                     gattServerInfo);
}

static void hal_rfphy_init(void)
{
    g_rfPhyTxPower    = BOARD_RF_TX_POWER;
    g_rfPhyPktFmt     = BOARD_RF_PKT_FMT;
    g_rfPhyFreqOffSet = BOARD_RF_FREQ_OFFSET;

    XTAL16M_CAP_SETTING(BOARD_XTAL16M_CAP);
    XTAL16M_CURRENT_SETTING(BOARD_XTAL16M_CURRENT);

    hal_rc32k_clk_tracking_init();
    hal_rom_boot_init();

    NVIC_SetPriority((IRQn_Type)BB_IRQn,   IRQ_PRIO_REALTIME);
    NVIC_SetPriority((IRQn_Type)TIM1_IRQn, IRQ_PRIO_HIGH);
    NVIC_SetPriority((IRQn_Type)TIM2_IRQn, IRQ_PRIO_HIGH);
    NVIC_SetPriority((IRQn_Type)TIM4_IRQn, IRQ_PRIO_HIGH);

    ble_mem_init_config();
    hal_rfPhyFreqOff_Set();
}

static void hal_init(void)
{
    hal_low_power_io_init();
    hal_rtc_clock_config((CLK32K_e)g_clk32K_config);
    hal_pwrmgr_init();

    xflash_Ctx_t flash_cfg = {
        .rd_instr = XFRD_FCMD_READ_DUAL,
    };
    hal_spif_cache_init(flash_cfg);

    bsp_log_init();
    hal_gpio_init();
}

int main(void)
{
    watchdog_config(BOARD_WDT_TIMEOUT);
    g_system_clk    = BOARD_SYS_CLK;
    g_clk32K_config = BOARD_CLK_32K;

#if (FLASH_PROTECT_FEATURE == 1)
    hal_flash_enable_lock(MAIN_INIT);
#endif

    drv_irq_init();
    init_config();

#if (CFG_SLEEP_MODE == PWR_MODE_SLEEP)
    extern void ll_patch_sleep(void);
    ll_patch_sleep();
#else
    extern void ll_patch_no_sleep(void);
    ll_patch_no_sleep();
#endif

    extern void ll_patch_slave(void);
    ll_patch_slave();

#if (CFG_HCLK_DYNAMIC_CHANGE)
    extern void ll_patch_hclk_dynamic_chg(void);
    ll_patch_hclk_dynamic_chg();
#endif

    hal_rfphy_init();
    hal_init();

    if (hal_gpio_read(BOARD_DTM_DETECT_PIN) == 1)
    {
        extern uint8_t g_dtmManualConfig;
        g_dtmManualConfig = RF_PHY_DTM_MANUL_ALL;
        rf_phy_direct_test();
    }

    LOG("SDK Version ID %08x\n", SDK_VER_RELEASE_ID);
    LOG("MAX_NUM_LL_CONN %d, GATT_MAX_NUM_CONN %d\n", MAX_NUM_LL_CONN, GATT_MAX_NUM_CONN);
    LOG("[RESET CAUSE] %d\n", g_system_reset_cause);

    app_main();
    return 0;
}
