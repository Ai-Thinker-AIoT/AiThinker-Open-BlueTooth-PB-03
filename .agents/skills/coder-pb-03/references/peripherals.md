# PB-03 常用外设驱动与数据持久化 API 速查

本文档为 `coder-pb-03` Skill 的按需参考资料，全部函数签名与约束均核对自本仓库 `components/driver/`、`components/osal/` 与 `components/libraries/fs/` 源码。

> 使用外设驱动时，必须在示例 `Makefile` 的 `SDK_MODS` 中声明对应模块（如 `gpio uart spi dma adc i2c pwm timer flash fs osal_snv`）。

---

## 1. GPIO、外部中断与休眠唤醒（`gpio.h`，`SDK_MODS += gpio`）

```c
#include "gpio.h"

/* 1) 数字输出 */
hal_gpio_pin_init(P14, GPIO_OUTPUT);
hal_gpio_write(P14, 1);                      /* 输出高电平；高频翻转可用 hal_gpio_fast_write */
hal_gpioretention_register(P14);             /* 若 SLEEP=1 需在休眠期保持输出电平 */

/* 2) 数字输入 + 上拉 */
hal_gpio_pin_init(P11, GPIO_INPUT);
hal_gpio_pull_set(P11, GPIO_PULL_UP);        /* GPIO_FLOATING / GPIO_PULL_UP / GPIO_PULL_UP_S / GPIO_PULL_DOWN */
bool level = hal_gpio_read(P11);

/* 3) 边沿中断（同时支持休眠唤醒） */
static void axk_btn_irq_cb(gpio_pin_e pin, gpio_polarity_e type)
{
    (void)pin;
    (void)type;
    /* ISR 上下文：仅设标志或 osal_set_event()，严禁阻塞或打印长日志 */
}
hal_gpioin_register(P11, NULL, axk_btn_irq_cb); /* (pin, posedgeHdl, negedgeHdl) */
hal_gpio_wakeup_set(P11, POL_FALLING);          /* 配置下降沿休眠唤醒（POL_FALLING / POL_RISING） */
```

### 特殊引脚注意
- **`P2` / `P3`**：默认复用为 SWD 调试口，若改作普通 GPIO 或唤醒脚须先调用 `hal_gpio_pin2pin3_control(pin, 1)`。
- **`P9` / `P10`**：默认 UART0 TX/RX 与 ROM ISP 烧录口。
- **`P16` / `P17`**：外接 32.768 kHz 晶振引脚（贴晶振时保持 `GPIO_FLOATING`）。
- **`P20`**：原厂 `main.c` 上电读高会进入 RF DTM 测试模式（见 `references/pitfalls-and-hardware.md`）。

---

## 2. UART 与高速 UART DMA（`uart.h` / `dma.h`，`SDK_MODS += uart dma`）

PHY6222 提供 `UART0` 与 `UART1`（支持任意 GPIO 通过 FMUX 映射）。

### 2.1 SDK 中断/缓冲模式（适合 AT 命令与低速日志）

```c
#include "uart.h"

static uint8_t s_uart1_tx_buf[256];

static void axk_uart1_evt_cb(uart_Evt_t *pev)
{
    if ((pev->type == UART_EVT_TYPE_RX_DATA) || (pev->type == UART_EVT_TYPE_RX_DATA_TO)) {
        /* 将 pev->data[0..pev->len-1] 写入环形缓冲并 osal_set_event() */
    }
}

void axk_uart1_init(void)
{
    uart_Cfg_t cfg = {
        .tx_pin      = P18,
        .rx_pin      = P20,
        .rts_pin     = GPIO_DUMMY,
        .cts_pin     = GPIO_DUMMY,
        .baudrate    = 115200,
        .use_fifo    = TRUE,
        .hw_fwctrl   = FALSE,
        .use_tx_buf  = TRUE,
        .parity      = FALSE,
        .evt_handler = axk_uart1_evt_cb,
    };
    hal_uart_init(cfg, UART1);
    hal_uart_set_tx_buf(UART1, s_uart1_tx_buf, sizeof(s_uart1_tx_buf));
}

/* 发送（非阻塞写入 tx_buf） */
hal_uart_send_buff(UART1, (uint8_t *)"OK\r\n", 4);
```

### 2.2 高速连续下行 UART TX DMA（1 Mbaud 吞吐模式）
参考 `example/ai-thinker-demo/periph_uart_tput/source/user_define/user_uart_dma.c`：
- 连续透传场景应切换到 **GPDMA `DMA_CH_0` + 4 KB 环形缓冲** 驱动 UART TX（避免高波特率频繁 THR 中断打爆 CPU）。
- 切回 SDK 中断引擎前必须等环形缓冲空、DMA 空闲且硬件 `LSR.TEMT` 移位寄存器发空。

---

## 3. DMA 通道分配与硬件限制（`dma.h`，`SDK_MODS += dma`）

PHY6222 共有 4 个 DMA 通道（`DMA_CH_0` ~ `DMA_CH_3`），**存在硬性容量与用途约束**：

| 通道 | 单次最大传输字节数 | 仓内/SDK 约定用途 |
| :--- | :---: | :--- |
| **`DMA_CH_0`** | **2047 字节** | 优先留给大数据流（如 UART TX DMA） |
| **`DMA_CH_1`** | **255 字节** | SPI 驱动 TX/RX 常用通道 |
| **`DMA_CH_2`** | **255 字节** | SPI 驱动 TX/RX 常用通道 |
| **`DMA_CH_3`** | **255 字节** | SDK `hal_flash_write_by_dma` 占用，避免冲突 |

初始化与启动顺序：`hal_dma_init()` → `hal_dma_init_channel(HAL_DMA_t)` → `hal_dma_config_channel(ch, &cfg)` → `hal_dma_start_channel(ch)`。

---

## 4. SPI 主/从模式（`spi.h`，`SDK_MODS += spi dma`）

```c
#include "spi.h"

static hal_spi_t s_spi0 = { .spi_index = SPI0 };

void axk_spi0_master_init(void)
{
    spi_Cfg_t cfg = {
        .sclk_pin      = P34,
        .ssn_pin       = P31,
        .MOSI          = P33,
        .MISO          = P20,          /* 注意：P20 上电拉高易误入 DTM */
        .baudrate      = 4000000,
        .spi_tmod      = SPI_TRXD,     /* SPI_TRXD / SPI_TXD / SPI_RXD */
        .spi_scmod     = SPI_MODE0,
        .spi_dfsmod    = SPI_8BIT,
        .int_mode      = TRUE,
        .force_cs      = TRUE,
        .evt_handler   = NULL,
    };
    hal_spi_init(SPI0);
    hal_spi_bus_init(&s_spi0, cfg);    /* 从机模式使用 hal_spis_bus_init() */
}
```

- **实测硬件限制**：在 `periph_spi_bridge`（SPI0 从机 + DMA CH1/CH2）实测中，4 MHz 下行（MOSI）可达 ~100 kB/s，但 **4 MHz 上行（MISO）存在约 8% 错帧率硬件限制**，对上行可靠性要求高时需降低 SPI 时钟或增加帧校验重传。

---

## 5. ADC 采集与电压换算（`adc.h`，`SDK_MODS += adc`）

### 可用单端通道（仅支持 0 ~ 3.3 V，严禁负压或超压）
`ADC_CH1N_P11 (2)`、`ADC_CH1P_P23 (3)`、`ADC_CH2N_P24 (4)`、`ADC_CH2P_P14 (5)`、`ADC_CH3N_P15 (6)`、`ADC_CH3P_P20 (7)`。

```c
#include "adc.h"

static void axk_adc_evt_cb(adc_Evt_t *pev)
{
    if (pev->type == HAL_ADC_EVT_DATA) {
        /* 换算为电压（单位 V）；high_resol=0 表示 0~3.3V 衰减档，1 表示 0~0.8V 高分辨率档 */
        double volts = hal_adc_value_cal(pev->ch, pev->data, pev->size, FALSE, FALSE);
        (void)volts;
    }
}

void axk_adc_start_p14(void)
{
    adc_Cfg_t cfg = {
        .channel              = ADC_BIT(ADC_CH2P_P14),
        .is_continue_mode     = FALSE,
        .is_differential_mode = 0x00,
        .is_high_resolution   = 0x00,   /* 0: 0~3.3V；bit 置 1: 0~0.8V */
    };
    hal_adc_init();
    hal_adc_clock_config(HAL_ADC_CLOCK_320K);  /* 80K / 160K / 320K */
    hal_adc_config_channel(cfg, axk_adc_evt_cb);
    hal_adc_start(INTERRUPT_MODE);             /* INTERRUPT_MODE / POLLING_MODE / CCOMPARE_MODE */
}
```

> **提示**：调用 `hal_adc_value_cal()` 会引入双精度浮点库；本仓库 `phy6222_app.ld.S` 默认开启 `XIP_SOFTFLOAT=1`，自动将 `libgcc` 软浮点放入 Flash XIP，可省约 4.8 KB SRAM。高速无断档采样与 2 块稳态坑见 `references/pitfalls-and-hardware.md`。

---

## 6. I2C、PWM 与硬件 Timer（`i2c.h` / `pwm.h` / `timer.h`）

### 6.1 I2C 主机（`SDK_MODS += i2c`）
```c
#include "i2c.h"

hal_i2c_pin_init(I2C_0, P33, P34);                       /* (dev, pin_sda, pin_clk) */
void *pi2c = hal_i2c_init(I2C_0, I2C_CLOCK_400K);        /* I2C_CLOCK_100K / I2C_CLOCK_400K */

/* 读传感器寄存器 */
uint8_t buf[2];
hal_i2c_read(pi2c, 0x44, 0x00, buf, sizeof(buf));        /* (pi2c, 7-bit slave_addr, reg, data, size) */

/* 写传感器寄存器 */
uint8_t wr[2] = { 0x00, 0x5A };
hal_i2c_addr_update(pi2c, 0x44);
hal_i2c_send(pi2c, wr, sizeof(wr));
hal_i2c_wait_tx_completed(pi2c);
```

### 6.2 PWM（`SDK_MODS += pwm`，支持 `PWM_CH0` ~ `PWM_CH5`）
```c
#include "pwm.h"

hal_pwm_module_init();
pwm_ch_t ch = {
    .pwmN        = PWM_CH0,
    .pwmPin      = P14,
    .pwmDiv      = PWM_CLK_DIV_16,         /* 基于 16 MHz 时钟分频 -> 1 MHz */
    .pwmMode     = PWM_CNT_UP,
    .pwmPolarity = PWM_POLARITY_RISING,
    .cmpVal      = 500,                    /* 50% 占空比 */
    .cntTopVal   = 1000,                   /* 1 kHz 周期 */
};
hal_pwm_ch_start(ch);
/* 动态调占空比：hal_pwm_set_count_val(PWM_CH0, new_cmp, 1000); */
/* 停止通道：hal_pwm_ch_stop(ch); */
```

### 6.3 硬件 Timer（`SDK_MODS += timer`）
- 用户可用硬件定时器仅有 **`AP_TIMER_ID_5`** 和 **`AP_TIMER_ID_6`**（Timer 1~4 已被 BLE Link Layer / OSAL 占用）。
- 高精度微秒时间戳直接调用 ROM 函数 `read_current_fine_time()`（1 µs 分辨率，回绕周期 `BASE_TIME_UNITS = 0x3FFFFF`）。

```c
#include "timer.h"

static void axk_timer_cb(uint8_t evt)
{
    if (evt == HAL_EVT_TIMER_5) {
        /* 硬件定时中断回调（短小非阻塞） */
    }
}

hal_timer_init(axk_timer_cb);
hal_timer_set(AP_TIMER_ID_5, 1000u);   /* 单位 us（1000 us = 1 ms） */
/* 停止：hal_timer_stop(AP_TIMER_ID_5); */
```

---

## 7. Flash 数据持久化选型（`osal_snv` vs `hal_fs` vs 裸 `hal_flash`）

**关键踩坑（核自 `components/osal/snv/osal_snv.c`）**：在本 SDK 3.1.5 中，**`USE_FS=0` 时 `osal_snv_init/read/write` 全是空桩，直接返回 `PPlus_ERR_FATAL`！** `osal_snv` 底层完全依赖 `hal_fs`。

| 方案 | 必要 Makefile 配置 | 适用场景与关键约束 |
| :--- | :--- | :--- |
| **`osal_snv`**（BLE 绑定/小 KV） | `USE_FS := 1` + `SDK_MODS += fs osal_snv` | 必须先调用 `hal_fs_init(addr, sectors)`；内部自动在空间不足时触发 `hal_fs_garbage_collect()`；用户 ID 建议 `0x80 ~ 0xFE` |
| **`hal_fs`**（推荐业务持久化） | `USE_FS := 1` + `SDK_MODS += fs` | 按 `uint16_t id` 读写任意长度数据（`hal_fs_item_write` / `hal_fs_item_read` / `hal_fs_item_del`）；**严禁在中断内调用**；注意预留足够扇区避免频繁 GC |
| **裸 `hal_flash_*`** | `SDK_MODS += flash` | `hal_flash_read` / `hal_flash_erase_sector`（4 KB 对齐）/ `hal_flash_write`；适合自定义固定扇区存储 |

### 512 KB Flash 安全规划红线
- **严禁擦写 `0x11000000 ~ 0x11004FFF`**：含出厂 ADC 校准（`0x11001000`）、一级/二级 bootinfo（`0x11002000`/`0x11003000`）和**出厂 MAC/RF/晶振校准（`0x11004000`）**。
- **避开 XIP 与 SLB 交换区**：
  - `multiconn` / `ble_ping` 惯例将 `hal_fs_init(0x1103C000, 2)` 放在 `0x1103C000`（8 KB），同时在 `Makefile` 显式限制 `ER_ROM_XIP_LEN := 0x1C000`（`0x11020000 ~ 0x1103BFFF`）防止 XIP 代码撞上文件系统；
  - 若使用 SLB OTA，严禁侵入 `0x11055000 ~ 0x1107FFFF`（172 KB SLB 交换区）。
- **擦写 Flash 时调用链必须驻留 SRAM**：SDK `flash_gcc_wrap.o` 默认驻留 SRAM，自研 Flash 封装函数不得放入 `XIP_OBJS`。
