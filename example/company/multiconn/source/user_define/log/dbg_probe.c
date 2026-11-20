/*==============================================================================
 * dbg_probe.c —— 现场探针实现，自包含，只依赖 dbg_probe.h + 标准库
 *
 * 设计要点：
 *  - 栈用量用"涂抹 + 扫描最高水位"测量，不用"采样当前 MSP"：
 *    深调用和中断嵌套的栈帧在打印那一刻早就弹掉了，采样看不到，
 *    涂抹法能看到上电以来真正的最深处。
 *  - 堆探针 / 控制器连接槽探针都是编译开关，没有也不影响编译。
 *
 * 相对 PORTING.md 原版的三处改动（原因见 dbg_probe.h 顶部的说明）：
 *   a) dbg_stack_top() 不再读 VTOR —— 本芯片 Cortex-M0 没有 VTOR，
 *      改用链接器符号 __initial_sp。
 *   b) dbg_probe_poll() 在定义了 DBG_PF_FMT 时直出，不走 snprintf ——
 *      本工程刻意不引 sprintf()。snprintf 那条路仍保留给环形缓冲模式。
 *   c) pConnContext 的 extern 声明放在本文件 —— 这里 include 了 ll_common.h，
 *      能拿到 llConnState_t 的真类型；放在头文件里会和 main.c 的定义撞类型。
 *============================================================================*/
#include "dbg_probe.h"

#if DBG_PROBE_ENABLE

#include <stddef.h>
#include <string.h>

#if DBG_HAVE_LL
    #include "ll_common.h"      /* 拿到 llConnState_t 的真类型 */
#endif

/* 只有 snprintf 那条路才需要 <stdio.h> */
#if !defined(DBG_PF_FMT) || DBG_USE_RINGBUF
    #include <stdio.h>
#endif

#if DBG_HAVE_LL
    /* main.c: llConnState_t pConnContext[BLE_MAX_ALLOW_CONNECTION]; */
    extern llConnState_t pConnContext[];
#endif

/*==============================================================================
 * 1. 读取当前 MSP
 *============================================================================*/
#if defined(__CC_ARM)
/* ARMCC (AC5) 内嵌汇编；必须放在文件作用域、且不能是 static */
__asm uint32_t dbg_get_msp(void)
{
    mrs     r0, msp
    bx      lr
}
#elif defined(__clang__) || defined(__GNUC__)
/* armclang (AC6) / GCC */
static inline uint32_t dbg_get_msp(void)
{
    uint32_t msp;
    __asm volatile ("mrs %0, msp" : "=r" (msp));
    return msp;
}
#else
#error "未知编译器：请照着上面两种写法，补一个读取 MSP 的实现"
#endif

/*==============================================================================
 * 2. 栈顶 / 栈底
 *============================================================================*/
#define DBG_PRINT_BUF_SIZE      128u
#define DBG_STACK_PAINT         0xA5u

static uint32_t dbg_stack_top(void)
{
#if DBG_STACK_TOP_ADDR
    return (uint32_t)DBG_STACK_TOP_ADDR;
#else
    /* 用链接器给出的栈顶符号。
     *
     * PORTING.md 原版这里是读 VTOR(0xE000ED08) 再取向量表第 0 个字，那套做法
     * 要求目标核有 VTOR。本芯片是 Cortex-M0（M0 没有 VTOR 寄存器），而且应用
     * 向量表在 0x1fff1838、走的是 ROM 跳转表，读出来的是 ROM 的栈指针。
     *
     * __initial_sp 由 startup_ARMCM0.s 在 Stack_Mem + Stack_Size 处定义，
     * 值和 .map 里的 "__initial_sp 0x1fffeec0" 一致，且跟着 Stack_Size 自动走。
     * ARM 自己的 entry2.c 也是这么引用它的。 */
    extern uint32_t __initial_sp;
    return (uint32_t)&__initial_sp;
#endif
}

static uint32_t dbg_stack_base(void)
{
    return dbg_stack_top() - (uint32_t)DBG_STACK_SIZE;
}

/*==============================================================================
 * 3. 统计量
 *============================================================================*/
static uint32_t dbg_msp_min;        /* 采样到过的最低 MSP */
static uint32_t dbg_conn_cnt;       /* 连接次数 */
static uint32_t dbg_disc_cnt;       /* 断开次数 */
static uint32_t dbg_print_cnt;      /* 已打印行数 */
static uint32_t dbg_hwm_last;       /* 上一次的 HWM，用来算增量 */

#if DBG_HAVE_HEAP
static uint32_t dbg_heap_last;      /* 上一轮的堆读数（语义见 dbg_probe.h [4c]） */
static uint8_t  dbg_heap_valid;
#endif

/*==============================================================================
 * 4. 输出通道：直通 或 环形缓冲
 *============================================================================*/
#if DBG_USE_RINGBUF
#define DBG_RING_SIZE           1024u

static char     dbg_ring[DBG_RING_SIZE];
static uint16_t dbg_ring_w;
static uint8_t  dbg_ring_wrapped;

static void dbg_put(const char* s)
{
    while (*s)
    {
        dbg_ring[dbg_ring_w] = *s++;
        if (++dbg_ring_w >= DBG_RING_SIZE)
        {
            dbg_ring_w = 0;
            dbg_ring_wrapped = 1;
        }
    }
}

/* 导出环形缓冲里最近的内容。会阻塞串口，只在需要时手动调用。 */
void dbg_probe_dump(void)
{
    uint16_t i;
    uint16_t start = dbg_ring_wrapped ? dbg_ring_w : 0;
    uint8_t  n = 0;
    char     line[96];

    DBG_PF_RAW("\r\n---DBGDUMP---\r\n");

    for (i = 0; i < DBG_RING_SIZE; i++)
    {
        char c = dbg_ring[(uint16_t)((start + i) % DBG_RING_SIZE)];

        if (c == '\0')      /* 还没被写过的字节 */
            continue;
        if (c == '\r')
            continue;

        line[n++] = c;
        if ((c == '\n') || (n >= (uint8_t)(sizeof(line) - 1u)))
        {
            line[n] = '\0';
            DBG_PF_RAW(line);
            n = 0;
        }
    }

    if (n)
    {
        line[n] = '\0';
        DBG_PF_RAW(line);
    }

    DBG_PF_RAW("---ENDDUMP---\r\n");
}
#elif !defined(DBG_PF_FMT)
/* 直通模式、且没有 DBG_PF_FMT —— 组好行之后走 DBG_PF 送出去 */
static void dbg_put(const char* s)
{
    DBG_PF(s);
}
#endif  /* DBG_USE_RINGBUF */

/*==============================================================================
 * 5. 栈探针
 *============================================================================*/

/* 给空闲栈刷标记。只刷当前 MSP 以下的部分——MSP 以上是正在用的栈帧，
 * 刷了会把调用者（包括我们自己返回地址）写坏。 */
void dbg_probe_init(void)
{
    uint8_t* base = (uint8_t*)dbg_stack_base();
    uint8_t* cur  = (uint8_t*)dbg_get_msp();

    if (cur > base)
        memset(base, DBG_STACK_PAINT, (size_t)(cur - base));

    dbg_msp_min = dbg_get_msp();
}

void dbg_probe_sample(void)
{
    uint32_t msp = dbg_get_msp();

    if ((dbg_msp_min == 0u) || (msp < dbg_msp_min))
        dbg_msp_min = msp;
}

void dbg_probe_note_conn(void) { dbg_conn_cnt++; }
void dbg_probe_note_disc(void) { dbg_disc_cnt++; }

/* 从栈底向上扫，第一个不再是标记值的字节就是上电以来写得最深的位置。 */
static uint32_t dbg_stack_hwm(void)
{
    uint8_t* top  = (uint8_t*)dbg_stack_top();
    uint8_t* base = (uint8_t*)dbg_stack_base();
    uint8_t* p    = base;

    while ((p < top) && (*p == DBG_STACK_PAINT))
        p++;

    return (uint32_t)(top - p);
}

/*==============================================================================
 * 6. 上报
 *============================================================================*/

/* 格式串与实参抽出来，直出/缓冲两条路共用，避免复制一份格式串。 */
#define DBG_STK_FMT     "[STK] #%u C%u/D%u top:0x%x base:0x%x hwm:%u/%u free:%u dhwm:%u deep:%u msp:%u"
#define DBG_STK_ARGS    (unsigned)dbg_print_cnt, (unsigned)dbg_conn_cnt, (unsigned)dbg_disc_cnt,    \
                        (unsigned)top, (unsigned)(top - total), (unsigned)hwm, (unsigned)total,    \
                        (unsigned)free_b, (unsigned)(hwm - dbg_hwm_last),                          \
                        (unsigned)(top - dbg_msp_min), (unsigned)(top - dbg_get_msp())

#if DBG_HAVE_HEAP
/* [4c] 字段名跟着 DBG_HEAP_FREE() 的实际语义走：
 *   返回"空闲字节数" → mem/dmem  （dmem 为负 = 占用在涨）
 *   返回"已分配字节数" → used/dused（dused 为正 = 占用在涨）
 * 不这么做的话，读日志的人会照 PORTING.md 第 5 节的规则把方向看反。 */
    #if DBG_HEAP_IS_USED
        #define DBG_HEAP_FMT    " used:%u dused:%d"
    #else
        #define DBG_HEAP_FMT    " mem:%u dmem:%d"
    #endif
#endif

void dbg_probe_poll(void)
{
    uint32_t top    = dbg_stack_top();
    uint32_t total  = (uint32_t)DBG_STACK_SIZE;
    uint32_t hwm    = dbg_stack_hwm();
    uint32_t free_b = (hwm < total) ? (total - hwm) : 0u;

#if !defined(DBG_PF_FMT)
    char     buf[DBG_PRINT_BUF_SIZE];
#endif
#if DBG_HAVE_HEAP
    uint32_t heap_now;      /* 语义见 [4c]，可能是"空闲"也可能是"已分配" */
    int      heap_delta;
#endif

    dbg_probe_sample();     /* 把这次上报的采样点也算进去 */
    dbg_print_cnt++;

#if DBG_HAVE_HEAP
    {
        heap_now   = (uint32_t)DBG_HEAP_FREE();
        heap_delta = dbg_heap_valid ? ((int)heap_now - (int)dbg_heap_last) : 0;
        dbg_heap_last  = heap_now;
        dbg_heap_valid = 1;
    }
#endif

#if defined(DBG_PF_FMT)
    /* 直出路径：printf 风格，不经过 snprintf */
    DBG_PF_FMT(DBG_STK_FMT, DBG_STK_ARGS);

    #if DBG_HAVE_HEAP
    DBG_PF_FMT(DBG_HEAP_FMT, (unsigned)heap_now, heap_delta);
    #endif

    DBG_PF_FMT("%s", free_b ? DBG_EOL : " OVERFLOW" DBG_EOL);
#else
    (void)snprintf(buf, sizeof(buf), DBG_STK_FMT, DBG_STK_ARGS);
    buf[sizeof(buf) - 1u] = '\0';

    #if DBG_HAVE_HEAP
    {
        size_t len = strlen(buf);

        if (len < sizeof(buf))
        {
            (void)snprintf(buf + len, sizeof(buf) - len, DBG_HEAP_FMT,
                           (unsigned)heap_now, heap_delta);
            buf[sizeof(buf) - 1u] = '\0';
        }
    }
    #endif

    dbg_put(buf);
    dbg_put(free_b ? DBG_EOL : " OVERFLOW" DBG_EOL);
#endif

#if DBG_HAVE_LL
    /* 正常情况下：空闲 alloc:0 active:0，连接中 alloc:1 active:1。
     * 如果 GAP 层已经报了断开，这里却还是 alloc:1，说明控制器没释放连接槽，
     * 之后任何连接都不可能成功——正好对应"重启才恢复"这个现象。 */
    #if defined(DBG_PF_FMT)
    DBG_PF_FMT("[LL] alloc:%u active:%u connId:%u" DBG_EOL,
               (unsigned)DBG_LL_CTX_PTR[0].allocConn,
               (unsigned)DBG_LL_CTX_PTR[0].active,
               (unsigned)DBG_LL_CTX_PTR[0].connId);
    #else
    (void)snprintf(buf, sizeof(buf), "[LL] alloc:%u active:%u connId:%u" DBG_EOL,
                   (unsigned)DBG_LL_CTX_PTR[0].allocConn,
                   (unsigned)DBG_LL_CTX_PTR[0].active,
                   (unsigned)DBG_LL_CTX_PTR[0].connId);
    buf[sizeof(buf) - 1u] = '\0';
    dbg_put(buf);
    #endif
#endif  /* DBG_HAVE_LL */

    dbg_hwm_last = hwm;
}

#endif  /* DBG_PROBE_ENABLE */
