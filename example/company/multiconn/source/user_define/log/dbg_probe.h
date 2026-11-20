/*==============================================================================
 * dbg_probe —— BLE 从机"能扫到、连不上、重启才恢复"问题现场探针
 *
 * 用途：把三件事以固定格式打到串口上，供分析
 *   1) 栈的最高水位（HWM）——判断有没有栈溢出把 .bss 写坏
 *   2) OSAL 堆余量        ——判断有没有堆泄漏（可选）
 *   3) 控制器连接槽状态   ——判断断开后连接槽是否被正确释放（可选）
 *
 * 移植只需要改本文件的"配置区"，dbg_probe.c 不用动。
 * 详细步骤见同目录 PORTING.md。
 *
 * ---------------------------------------------------------------------------
 * 本文件已按 PB-03-SDK-V3.1.5 / simpleBleMultiConnection 工程配好，
 * 与 PORTING.md 默认值的三处差异（原因见各行注释）：
 *   1. 栈顶改用链接器符号 __initial_sp —— 本芯片是 Cortex-M0，没有 VTOR，
 *      dbg_probe.c 里"读向量表自动取栈顶"的路子在这里取不到值。
 *   2. 打印改走 LOG() 直出，不经过 snprintf —— 本工程刻意不引 sprintf()
 *      （见 main.c 里 boot banner 的注释），改用已经链进去的 log_vsprintf。
 *   3. 堆探针的字段含义与 PORTING.md 相反 —— osal_memory_statics() 返回的是
 *      **已分配字节数**而不是空闲字节数，所以 dmem 为正才是泄漏，见 [4]/[4c]。
 *      另外它带打印副作用，每次 poll 会多吐一行 "sum_alloc = ..."。
 *============================================================================*/
#ifndef DBG_PROBE_H
#define DBG_PROBE_H

#include <stdint.h>

/* LOG() 的出处；main.c / multi_role.c 本来就已经 include 了它 */
#include "log.h"

/*==============================================================================
 * [0] 总 开 关
 *
 * 量产交付前把这里改成 0：所有调用点宏展开成空，dbg_probe.c 整个编译为空，
 * 不占 ROM/RAM，也不影响时序。不用删文件，也不用回退调用点。
 *============================================================================*/
#define DBG_PROBE_ENABLE        0

#if DBG_PROBE_ENABLE

/*==============================================================================
 *                          配 置 区（只改这一段）
 *============================================================================*/

/*------------------------------------------------------------------------------
 * [1] 打印通道
 * 换成你自己的"输出一个字符串"的函数。签名必须是 void f(const char*)。
 *
 * 本工程：LOG UART(UART0/P32/P33 @1M) 与 AT 数据口(UART1/P9/P10 @500k)
 * 是物理分开的两个口，所以直接打不会污染数据透传，不需要环形缓冲。
 *----------------------------------------------------------------------------*/
#define DBG_PF(s)               LOG("%s", (s))

/*------------------------------------------------------------------------------
 * [1b] printf 风格直出（不经过 snprintf）
 *
 * 定义了这个宏之后，dbg_probe.c 就不再调用 snprintf 组行，而是直接用这个
 * printf 风格的函数输出 —— 用来避开裁剪过的 C 库（PORTING.md 第 7.6 条
 * 预告的 "undefined symbol snprintf" 就是这种情况）。
 * 不定义则回退到 snprintf + DBG_PF()（环形缓冲模式必须走那条路）。
 *
 * 本工程用 SDK 自带的 dbg_printf（即 LOG），它内部是 log_vsprintf，
 * 支持 %u %d %x %s，本来就已经链进去了，零额外开销。
 *----------------------------------------------------------------------------*/
#define DBG_PF_FMT(...)         LOG(__VA_ARGS__)

/* 行尾。用 "\r\n" 配合常见串口终端的换行习惯。 */
#define DBG_EOL                 "\r\n"

/*------------------------------------------------------------------------------
 * [2] 栈大小（字节），十进制或十六进制都行
 * 本工程 = 0x800：RTE/Device/ARMCM0/startup_ARMCM0.s 里 Stack_Size EQU 0x00000800，
 * 与 .map 里 "STACK 0x1fffe6c0 Section 2048" 一致。
 * 填错的后果：填小了会一直报 OVERFLOW，填大了 free 虚高。
 *----------------------------------------------------------------------------*/
#define DBG_STACK_SIZE          0x800u

/*------------------------------------------------------------------------------
 * [3] 栈顶地址
 *
 * 保持 0 = 用链接器给出的栈顶符号 __initial_sp（见 dbg_probe.c 的 dbg_stack_top）。
 *
 * 【本工程为什么不用"读向量表"的默认路子】
 * PORTING.md 原设计是读 VTOR(0xE000ED08) 再取向量表第 0 个字。但本芯片是
 * Cortex-M0（components/arch/cm0/core_bumbee_m0.h 注明 "no VTOR present"），
 * M0 根本没有 VTOR 寄存器，而且应用向量表在 0x1fff1838、走的是 ROM 跳转表，
 * 那条路读出来的是 ROM 的栈指针，不是这里的。
 * 所以改用 __initial_sp 符号：值和 .map 里一致，且自动跟随 Stack_Size 变动。
 *
 * 只有当 __initial_sp 链接不上时，才把 .map 里
 *   __initial_sp    0x1fffeec0   Data   0   startup_armcm0.o(STACK)
 * 这个地址写死进来，例：0x1fffeec0u
 *----------------------------------------------------------------------------*/
#define DBG_STACK_TOP_ADDR      0u

/*------------------------------------------------------------------------------
 * [4] 堆探针
 * 0 = 关闭（打印里不带堆字段）
 * 1 = 打开，并在 [4b] 填查询函数
 *
 * 【本工程的接法】DBG_HEAP_FREE() 接的是 osal_memory_statics()。
 *
 * 实测它返回的是"**已分配**字节数"（sum_alloc），不是空闲字节数：
 *   ll_dbg_show() 打的那行是 "sum_alloc = 460, sum_free = 4144,max_free_block = 3172"，
 *   而探针同一时刻打的是 "mem:460" —— 两者相等，取的是第一个数。
 * 校验：460 + 4144 = 4604，LARGE_HEAP_SIZE = 4*1024+512 = 4608，差的 4 字节是堆头。
 * 所以字段方向与 PORTING.md 第 5 节相反，见下面 [4c]。
 *
 * 另有一个副作用：该函数自己会往 LOG 口打印上面那行三个数，
 * 于是每次 poll（1 秒）都会多吐一行。想去掉这行噪音，两条路：
 *   - 把这里改回 0，只看 ll_dbg_show() 的输出（multi_role.c 每 5 秒一次，同一组数）；
 *   - 或者保留本探针，把 multi_role.c 里的 ll_dbg_show() 注释掉（当前就是这么做的）。
 *----------------------------------------------------------------------------*/
#define DBG_HAVE_HEAP           1
extern uint32  osal_memory_statics(void);   /* [4b] 本 SDK 的堆查询函数 */
#define DBG_HEAP_FREE()         osal_memory_statics()

/*------------------------------------------------------------------------------
 * [4c] DBG_HEAP_FREE() 的语义标注
 *
 * 只影响打印出来的字段名，防止读的人把方向看反：
 *   0 = 返回"空闲字节数"（PORTING.md 的默认假设）
 *       → 日志字段为 mem/dmem，dmem 持续**为负** = 占用在涨 = 疑似泄漏
 *   1 = 返回"已分配字节数"（本工程 osal_memory_statics() 属于这种）
 *       → 日志字段为 used/dused，dused 持续**为正** = 占用在涨 = 疑似泄漏
 *----------------------------------------------------------------------------*/
#define DBG_HEAP_IS_USED        1

/*------------------------------------------------------------------------------
 * [5] 控制器连接槽探针（查"断开后连接槽没释放"这个怀疑点时最关键的一项）
 * 1 = 打开
 *
 * 【字段顺序已核对】下面的 dbg_ll_hdr_t 是 llConnState_t 前 6 个字节的"镜像"，
 * 已对照本 SDK 的 components/ble/controller/ll_def.h:1178-1183 逐字段确认：
 *     rx_timeout, rx_crcok, allocConn, active, connId, firstPacket
 * 顺序一致，无需修改。换 SDK 版本必须重新核对。
 *
 * 自检：空闲时应为 alloc:0 active:0；连接中应为 alloc:1 active:1。
 *       若看到 255 之类明显离谱的值，说明字段错位了。
 *
 * [5b] 变量声明放在 dbg_probe.c 里（那边 include 了 ll_common.h 拿到
 *      llConnState_t 类型）。这里只给指针定义 —— 这样 dbg_probe.h 不必
 *      引入 SDK 头文件，避免和 main.c 里 pConnContext 的真实定义撞类型。
 *----------------------------------------------------------------------------*/
#define DBG_HAVE_LL             1

#if DBG_HAVE_LL
typedef struct
{
    uint8_t rx_timeout;
    uint8_t rx_crcok;
    uint8_t allocConn;
    uint8_t active;
    uint8_t connId;
    uint8_t firstPacket;
} dbg_ll_hdr_t;

/* 指向 main.c 里定义的 llConnState_t pConnContext[BLE_MAX_ALLOW_CONNECTION] */
#define DBG_LL_CTX_PTR          ((const dbg_ll_hdr_t*)pConnContext)
#endif  /* DBG_HAVE_LL */

/*------------------------------------------------------------------------------
 * [6] 输出缓冲模式
 * 0 = 直接往串口打
 *
 * 本工程保持 0：LOG 口(P32/P33) 和数据透传口(P9/P10) 是两个独立的物理串口，
 * 直接打不会把调试文本混进透传数据里，用不上环形缓冲。
 *----------------------------------------------------------------------------*/
#define DBG_USE_RINGBUF         0
#define DBG_PF_RAW(s)           LOG("%s", (s))   /* [6b] 仅缓冲模式用 */

/*------------------------------------------------------------------------------
 * [7] 采样点
 * 把 DBG_SAMPLE() 放在你工程里"最深的那几个回调"的第一行。
 * 本工程已插在：multiRoleApp_ProcessEvent、multiRoleEstablishCB、
 * multiRoleTerminateCB、multiRoleProfileChangeCB。
 *----------------------------------------------------------------------------*/
#define DBG_SAMPLE()            dbg_probe_sample()

#endif  /* DBG_PROBE_ENABLE */

/*==============================================================================
 *                            以 下 不 用 改
 *============================================================================*/

#if DBG_PROBE_ENABLE

#if DBG_HAVE_HEAP && !defined(DBG_HEAP_FREE)
#error "DBG_HAVE_HEAP=1 但没配 DBG_HEAP_FREE"
#endif
#if DBG_HAVE_HEAP && !defined(DBG_HEAP_IS_USED)
#define DBG_HEAP_IS_USED        0       /* [4c] 缺省按 PORTING.md 的"空闲字节数"理解 */
#endif
#if DBG_HAVE_LL && !defined(DBG_LL_CTX_PTR)
#error "DBG_HAVE_LL=1 但没配 DBG_LL_CTX_PTR"
#endif
#if DBG_USE_RINGBUF && !defined(DBG_PF_RAW)
#error "DBG_USE_RINGBUF=1 但没配 DBG_PF_RAW"
#endif
#if DBG_USE_RINGBUF && defined(DBG_PF_FMT)
#error "DBG_USE_RINGBUF=1 需要 snprintf 组行，与 DBG_PF_FMT 不能同时开"
#endif
#if !DBG_USE_RINGBUF && !defined(DBG_PF_FMT)
#error "直通模式需要 snprintf；若 C 库没有 snprintf，请定义 DBG_PF_FMT"
#endif

/* 调用点 1：越早越好，任何"深的路径"跑起来之前。作用是给空闲栈刷标记。 */
void dbg_probe_init(void);

/* 调用点 2：深回调入口，写 DBG_SAMPLE(); */
void dbg_probe_sample(void);

/* 调用点 3：周期调用，建议 500ms~1s。每调一次打一行（或进环形缓冲）。 */
void dbg_probe_poll(void);

/* 可选：在你的 GAP 回调里告知连接/断开，日志里的 C/D 计数才准；
 * 不调也能用，只是 C/D 会一直是 0。 */
void dbg_probe_note_conn(void);
void dbg_probe_note_disc(void);

#if DBG_USE_RINGBUF
/* 把环形缓冲里的内容一次性打到 DBG_PF_RAW。会阻塞，测试时手动触发。 */
void dbg_probe_dump(void);
#endif

/*------------------------------------------------------------------------------
 * 调用点包装宏
 * 调用点直接写这些宏即可，不需要自己套 #if —— DBG_PROBE_ENABLE=0 时全部
 * 展开成空语句，不会留下任何调用、也不会产生"未使用变量"之类的告警。
 *----------------------------------------------------------------------------*/
#define DBG_PROBE_INIT()        dbg_probe_init()
#define DBG_PROBE_POLL()        dbg_probe_poll()
#define DBG_PROBE_NOTE_CONN()   dbg_probe_note_conn()
#define DBG_PROBE_NOTE_DISC()   dbg_probe_note_disc()

#else   /* !DBG_PROBE_ENABLE */

#define DBG_PROBE_INIT()        ((void)0)
#define DBG_PROBE_POLL()        ((void)0)
#define DBG_PROBE_NOTE_CONN()   ((void)0)
#define DBG_PROBE_NOTE_DISC()   ((void)0)
#define DBG_SAMPLE()            ((void)0)

#endif  /* DBG_PROBE_ENABLE */

#endif /* DBG_PROBE_H */
