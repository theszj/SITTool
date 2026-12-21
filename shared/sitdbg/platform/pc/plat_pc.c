/*
 * plat_pc.c -- sitdbg 内核的 Windows PC 适配层
 *              （TS19 19a-1 骨架，19b-2 槽位拆分 + 上位机桥）
 *
 * 两种槽共用一套实现：
 *
 *   测试槽（0 号，plat_user == NULL）
 *     自包含替身：平坦的大端页内存且带预映射
 *     （钩子路径不分配，Q-15）、内存版 A/B NVM、捕获的
 *     TX 帧。离线测试驱动的就是它；行为与
 *     19a 逐字节一致。
 *
 *   实例槽（1..PC_SLOT_MAX-1 号，由 plat_pc_bind 绑定）
 *     所有副作用都通向上位机桥（TsInstance：TsMemory、
 *     TsNvm 文件、QUdpSocket 发送、日志）。钩子路径必须触碰
 *     控制律真正使用的内存 —— 写进私有的页副本
 *     会让整套验证自欺欺人（2.13.1）。
 *
 * 0 号槽保留给离线测试，使 270 个离线测试无需改动即可继续通过。
 * TargetSim 跑 6 个 CPU，因此 7 个实例槽足够。
 *
 * 字节序：被仿真的目标是大端（TsMemory.cpp:112-131），
 * 因此 plat_mem_read 返回所访问字节的大端值，
 * plat_mem_write 也按大端存储。这就是 2.3/Q-15 的
 * “主机原生值”契约。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "../platform.h"
#include "proto_def.h"

#include <string.h>

#if defined(_WIN32)
#  include <windows.h>
#else
#  include <time.h>
#endif

#define PC_PAGE_SHIFT   12
#define PC_PAGE_SIZE    (1u << PC_PAGE_SHIFT)
#define PC_MAX_PAGES    64
#define PC_DBG_CH       16
#define PC_SLOT_MAX     8

#define PC_NVM_CAP      (SIT_CFG_MAX_LEN + 32u)

typedef struct {
    uint32_t base;                       /* 页基地址 */
    uint8_t  used;
    uint8_t  data[PC_PAGE_SIZE];
} pc_page_t;

typedef struct {
    /* 上位机桥；测试槽为 NULL */
    const plat_pc_host_t * volatile host;
    void * volatile user;

    /* 内置页表：仅测试槽使用，实例槽为 NULL */
    pc_page_t     *page;
    uint32_t       page_cnt;

    uint8_t        dbg_count;
    uint32_t       dbg_addr[PC_DBG_CH];
    uint8_t        dbg_en[PC_DBG_CH];
    uint8_t        dbg_valid[PC_DBG_CH];
    uint32_t       dbg_written;
    uint32_t       dbg_enabled;

    uint8_t        nvm[2][PC_NVM_CAP];
    uint32_t       nvm_len[2];
    uint32_t       boot_seq;

    plat_hook_fn   hook_fn;
    void          *hook_ctx;
    uint8_t        hook_installed;

    uint32_t       log_count;
    uint8_t        tx_cap[1600];
    uint32_t       tx_cap_len;
    uint32_t       premap_fail;
    uint32_t       hook_violations;
    uint32_t       fault_code;
    uint8_t        crit;
    uint8_t        time_ready;

#if defined(_WIN32)
    LARGE_INTEGER  freq;
    LARGE_INTEGER  t0;
#endif
} pc_slot_t;

static pc_slot_t g_slot[PC_SLOT_MAX];
static pc_page_t g_test_page[PC_MAX_PAGES];
static uint8_t   g_test_ready;

/* ------------------------------------------------------------------
 * 全局槽表互斥（仅保护 bind / unbind / slot_used，绝不放进热路径 pc_slot）
 * 多实例并发上电时若无锁，多线程会抢同一空槽并互相覆盖 user。
 * ------------------------------------------------------------------ */

#if defined(_WIN32)
static volatile LONG g_slot_lock = 0;

static void pc_slot_lock(void)
{
    while (InterlockedCompareExchange(&g_slot_lock, 1, 0) != 0) {
        Sleep(0);
    }
}

static void pc_slot_unlock(void)
{
    InterlockedExchange(&g_slot_lock, 0);
}
#else
static void pc_slot_lock(void) { }
static void pc_slot_unlock(void) { }
#endif

/* ------------------------------------------------------------------
 * TLS hook_inflight 计数（Q-18：监测钩子路径违禁调用）
 * 使用 Win32 TlsAlloc/TlsGetValue/TlsSetValue，纯 C89/C99 无扩展。
 * ------------------------------------------------------------------ */

#if defined(_WIN32)
static volatile LONG g_hook_tls_idx = (LONG)TLS_OUT_OF_INDEXES;

static DWORD pc_hook_tls_idx(void)
{
    LONG idx = g_hook_tls_idx;

    if (idx == (LONG)TLS_OUT_OF_INDEXES) {
        DWORD alloc = TlsAlloc();
        if (alloc == TLS_OUT_OF_INDEXES) {
            return TLS_OUT_OF_INDEXES;
        }
        if (InterlockedCompareExchange(&g_hook_tls_idx, (LONG)alloc,
                                       (LONG)TLS_OUT_OF_INDEXES)
            != (LONG)TLS_OUT_OF_INDEXES) {
            TlsFree(alloc);
        }
        idx = g_hook_tls_idx;
    }
    return (DWORD)idx;
}

static size_t pc_hook_depth_get(void)
{
    const DWORD idx = pc_hook_tls_idx();

    if (idx == TLS_OUT_OF_INDEXES) {
        return 0u;
    }
    return (size_t)TlsGetValue(idx);
}

static void pc_hook_depth_set(size_t d)
{
    const DWORD idx = pc_hook_tls_idx();

    if (idx != TLS_OUT_OF_INDEXES) {
        (void)TlsSetValue(idx, (LPVOID)d);
    }
}
#else
static size_t g_hook_depth_fallback = 0u;

static size_t pc_hook_depth_get(void)
{
    return g_hook_depth_fallback;
}

static void pc_hook_depth_set(size_t d)
{
    g_hook_depth_fallback = d;
}
#endif

static void pc_check_hook_forbidden(pc_slot_t *s)
{
    if (s != NULL && pc_hook_depth_get() > 0u) {
        ++s->hook_violations;
    }
}

/* ------------------------------------------------------------------
 * 槽查找
 * ------------------------------------------------------------------ */

static void pc_time_init(pc_slot_t *s)
{
#if defined(_WIN32)
    QueryPerformanceFrequency(&s->freq);
    QueryPerformanceCounter(&s->t0);
#endif
    s->time_ready = 1u;
}

static void pc_test_slot_init(void)
{
    if (g_test_ready != 0u) {
        return;
    }
    memset(&g_slot[0], 0, sizeof(g_slot[0]));
    g_slot[0].page = g_test_page;
    g_slot[0].dbg_count = 5u;            /* 与 5 个 CPU 通道对应 */
    pc_time_init(&g_slot[0]);
    g_test_ready = 1u;
}

static pc_slot_t *pc_slot(void *u)
{
    uint32_t i;

    if (u == NULL) {
        pc_test_slot_init();
        return &g_slot[0];
    }
    for (i = 1u; i < (uint32_t)PC_SLOT_MAX; ++i) {
        const plat_pc_host_t *h = g_slot[i].host;
        if (h != NULL && g_slot[i].user == u) {
            return &g_slot[i];
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------
 * 绑定 / 解绑（上位机侧，19b-2）
 * ------------------------------------------------------------------ */

int plat_pc_bind(void *u, const plat_pc_host_t *ops)
{
    uint32_t i;

    if (u == NULL || ops == NULL) {
        return -1;                       /* 0 号槽保留给测试 */
    }
    pc_slot_lock();
    for (i = 1u; i < (uint32_t)PC_SLOT_MAX; ++i) {
        if (g_slot[i].user == u) {
            /* 重新上电重绑：模拟 CPU 硬件复位，清空上一轮断点寄存器、
             * 钩子安装态与违禁计数，但保留 dbg_count（故障面板设定）。 */
            const uint8_t keep_cnt = g_slot[i].dbg_count;
            g_slot[i].host = NULL;
            plat_dmb();
            memset(&g_slot[i], 0, sizeof(g_slot[i]));
            g_slot[i].dbg_count = keep_cnt;
            pc_time_init(&g_slot[i]);
            g_slot[i].user = u;
            plat_dmb();
            g_slot[i].host = ops;
            pc_slot_unlock();
            return 0;
        }
    }
    for (i = 1u; i < (uint32_t)PC_SLOT_MAX; ++i) {
        if (g_slot[i].user == NULL && g_slot[i].host == NULL) {
            memset(&g_slot[i], 0, sizeof(g_slot[i]));
            g_slot[i].dbg_count = 5u;
            pc_time_init(&g_slot[i]);
            g_slot[i].user = u;
            plat_dmb();
            g_slot[i].host = ops;
            pc_slot_unlock();
            return 0;
        }
    }
    pc_slot_unlock();
    return -1;                           /* 表满：最多 7 个实例 */
}

int plat_pc_unbind(void *u)
{
    uint32_t i;

    if (u == NULL) {
        return -1;
    }
    pc_slot_lock();
    for (i = 1u; i < (uint32_t)PC_SLOT_MAX; ++i) {
        if (g_slot[i].user == u) {
            g_slot[i].host = NULL;
            plat_dmb();
            g_slot[i].user = NULL;
            plat_dmb();
            memset(&g_slot[i], 0, sizeof(g_slot[i]));
            pc_slot_unlock();
            return 0;
        }
    }
    pc_slot_unlock();
    return -1;
}

uint32_t plat_pc_slot_used(void)
{
    uint32_t i;
    uint32_t n = 0u;

    pc_slot_lock();
    for (i = 1u; i < (uint32_t)PC_SLOT_MAX; ++i) {
        if (g_slot[i].user != NULL && g_slot[i].host != NULL) {
            ++n;
        }
    }
    pc_slot_unlock();
    return n;
}

int plat_pc_set_dbgreg_count_ex(void *u, uint8_t n)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL) {
        return -1;
    }
    s->dbg_count = (n > (uint8_t)PC_DBG_CH) ? (uint8_t)PC_DBG_CH : n;
    return 0;
}

int plat_pc_is_addr_enabled(void *u, uint32_t addr)
{
    const pc_slot_t *s = pc_slot(u);
    uint8_t ch;

    if (s == NULL || s->hook_installed == 0u) {
        return 0;
    }
    for (ch = 0u; ch < s->dbg_count && ch < (uint8_t)PC_DBG_CH; ++ch) {
        if (s->dbg_en[ch] != 0u && s->dbg_valid[ch] != 0u
            && s->dbg_addr[ch] == addr) {
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------
 * 页辅助函数（仅测试槽）
 * ------------------------------------------------------------------ */

static pc_page_t *pc_find(pc_slot_t *s, uint32_t base)
{
    uint32_t i;

    if (s->page == NULL) {
        return NULL;
    }
    for (i = 0; i < s->page_cnt; ++i) {
        if (s->page[i].base == base && s->page[i].used != 0u) {
            return &s->page[i];
        }
    }
    return NULL;
}

static int pc_read_byte(pc_slot_t *s, uint32_t addr, uint8_t *out)
{
    const pc_page_t *p = pc_find(s, addr & ~(PC_PAGE_SIZE - 1u));

    if (p == NULL) {
        return -1;
    }
    *out = p->data[addr & (PC_PAGE_SIZE - 1u)];
    return 0;
}

static int pc_write_byte(pc_slot_t *s, uint32_t addr, uint8_t val)
{
    pc_page_t *p = pc_find(s, addr & ~(PC_PAGE_SIZE - 1u));

    if (p == NULL) {
        return -1;
    }
    p->data[addr & (PC_PAGE_SIZE - 1u)] = val;
    return 0;
}

/* ------------------------------------------------------------------
 * 测试接缝 —— 仅 0 号槽
 * ------------------------------------------------------------------ */

void plat_pc_reset_all(void)
{
    memset(&g_slot[0], 0, sizeof(g_slot[0]));
    g_slot[0].page = g_test_page;
    g_slot[0].page_cnt = 0u;
    g_slot[0].dbg_count = 5u;
    pc_time_init(&g_slot[0]);
    g_test_ready = 1u;
    memset(g_test_page, 0, sizeof(g_test_page));
}

void plat_pc_set_dbgreg_count(uint8_t n)
{
    pc_test_slot_init();
    g_slot[0].dbg_count = (n > (uint8_t)PC_DBG_CH) ? (uint8_t)PC_DBG_CH : n;
}

uint32_t plat_pc_dbgreg_written(void)
{
    return g_slot[0].dbg_written;
}

uint32_t plat_pc_dbgreg_enabled(void)
{
    return g_slot[0].dbg_enabled;
}

int plat_pc_set_nvm(uint8_t slot, const uint8_t *buf, uint32_t len)
{
    pc_test_slot_init();
    if (slot > 1u || len > PC_NVM_CAP) {
        return -1;
    }
    if (len == 0u) {
        g_slot[0].nvm_len[slot] = 0u;
        return 0;
    }
    if (buf == NULL) {
        return -1;
    }
    memcpy(g_slot[0].nvm[slot], buf, (size_t)len);
    g_slot[0].nvm_len[slot] = len;
    return 0;
}

void plat_pc_clear_nvm(void)
{
    pc_test_slot_init();
    g_slot[0].nvm_len[0] = 0u;
    g_slot[0].nvm_len[1] = 0u;
    g_slot[0].boot_seq = 0u;
}

uint32_t plat_pc_log_count(void)
{
    return g_slot[0].log_count;
}

uint32_t plat_pc_last_tx(uint8_t *out, uint32_t cap)
{
    if (out == NULL || cap < g_slot[0].tx_cap_len) {
        return 0u;
    }
    memcpy(out, g_slot[0].tx_cap, (size_t)g_slot[0].tx_cap_len);
    return g_slot[0].tx_cap_len;
}

uint32_t plat_pc_premap_fail(void)
{
    return g_slot[0].premap_fail;
}

uint32_t plat_pc_hook_violations(void)
{
    return g_slot[0].hook_violations;
}

uint32_t plat_pc_hook_violations_ex(void *u)
{
    pc_slot_t *s = pc_slot(u);

    return (s == NULL) ? 0u : s->hook_violations;
}

/* ------------------------------------------------------------------
 * 内存
 * ------------------------------------------------------------------ */

int plat_mem_premap_range(void *u, uint32_t addr, uint32_t width)
{
    pc_slot_t *s = pc_slot(u);
    uint32_t first;
    uint32_t last;
    uint32_t base;

    if (s == NULL) {
        return -1;
    }
    if (width == 0u) {
        return 0;
    }
    if (addr + (width - 1u) < addr) {    /* 32 位回绕 */
        return -1;
    }
    if (s->host != NULL) {
        if (s->host->mem_premap == NULL) {
            return 0;                    /* 上位机按需映射 */
        }
        return s->host->mem_premap(s->user, addr, width);
    }

    first = addr & ~(PC_PAGE_SIZE - 1u);
    last = (addr + (width - 1u)) & ~(PC_PAGE_SIZE - 1u);

    for (base = first; ; base += PC_PAGE_SIZE) {
        if (pc_find(s, base) == NULL) {
            if (s->page_cnt >= (uint32_t)PC_MAX_PAGES) {
                ++s->premap_fail;
                return -1;
            }
            s->page[s->page_cnt].base = base;
            s->page[s->page_cnt].used = 1u;
            memset(s->page[s->page_cnt].data, 0, PC_PAGE_SIZE);
            ++s->page_cnt;
        }
        if (base == last) {
            break;
        }
    }
    return 0;
}

int plat_mem_read(void *u, uint32_t addr, uint8_t width, uint32_t *out)
{
    pc_slot_t *s = pc_slot(u);
    uint32_t v = 0u;
    uint8_t  i;
    uint8_t  b = 0u;

    if (s == NULL || out == NULL || width == 0u || width > 4u) {
        return -1;
    }
    if (s->host != NULL) {
        if (s->host->mem_read == NULL) {
            return -1;                   /* 接线错误：直接失败，绝不伪造 */
        }
        return s->host->mem_read(s->user, addr, width, out);
    }
    for (i = 0; i < width; ++i) {
        if (pc_read_byte(s, addr + (uint32_t)i, &b) != 0) {
            return -1;
        }
        v = (v << 8) | (uint32_t)b;
    }
    *out = v;
    return 0;
}

int plat_mem_write(void *u, uint32_t addr, uint8_t width, uint32_t val)
{
    pc_slot_t *s = pc_slot(u);
    uint8_t  i;
    uint8_t  shift;

    if (s == NULL || width == 0u || width > 4u) {
        return -1;
    }
    if (s->host != NULL) {
        if (s->host->mem_write == NULL) {
            return -1;
        }
        return s->host->mem_write(s->user, addr, width, val);
    }
    for (i = 0; i < width; ++i) {
        shift = (uint8_t)((width - 1u - i) * 8u);
        if (pc_write_byte(s, addr + (uint32_t)i,
                          (uint8_t)((val >> shift) & 0xFFu)) != 0) {
            return -1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------
 * 调试寄存器（按槽模拟）
 * ------------------------------------------------------------------ */

uint8_t plat_dbgreg_count(void *u)
{
    pc_slot_t *s = pc_slot(u);

    return (s == NULL) ? 0u : s->dbg_count;
}

int plat_dbgreg_set_addr(void *u, uint8_t ch, uint32_t addr)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL || ch >= s->dbg_count) {
        return -1;
    }
    s->dbg_addr[ch] = addr;
    s->dbg_valid[ch] = 1u;
    ++s->dbg_written;
    return 0;
}

int plat_dbgreg_enable(void *u, uint8_t ch)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL || ch >= s->dbg_count || s->dbg_valid[ch] == 0u) {
        return -1;
    }
    s->dbg_en[ch] = 1u;
    ++s->dbg_enabled;
    return 0;
}

int plat_dbgreg_readback(void *u, uint8_t ch, uint32_t *out)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL || ch >= s->dbg_count || out == NULL
        || s->dbg_valid[ch] == 0u) {
        return -1;
    }
    *out = s->dbg_addr[ch];
    return 0;
}

void plat_hook_disable_all(void *u)
{
    pc_slot_t *s = pc_slot(u);
    uint8_t ch;

    if (s == NULL) {
        return;
    }
    for (ch = 0; ch < (uint8_t)PC_DBG_CH; ++ch) {
        s->dbg_en[ch] = 0u;
    }
}

int plat_hook_install(void *u, plat_hook_fn fn, void *ctx)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL) {
        return -1;
    }
    s->hook_fn = fn;
    s->hook_ctx = ctx;
    s->hook_installed = 1u;
    return 0;
}

void plat_hook_advance_beyond_bp(void *u, void *frame, uint8_t ch)
{
    (void)u;
    (void)frame;
    (void)ch;
}

uint32_t plat_exc_get_pc(void *frame)
{
    (void)frame;
    return 0u;                            /* PC 入口从不使用 PC 值 */
}

void plat_fault_latch(void *u, uint16_t code)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL) {
        return;
    }
    s->fault_code = code;
    if (s->host != NULL && s->host->fault_latch != NULL) {
        s->host->fault_latch(s->user, code);
    }
}

/* ------------------------------------------------------------------
 * 时间 / 屏障 / 临界区
 * ------------------------------------------------------------------ */

uint32_t plat_time_us(void *u)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL) {
        return 0u;
    }
#if defined(_WIN32)
    if (s->time_ready == 0u) {
        QueryPerformanceFrequency(&s->freq);
        QueryPerformanceCounter(&s->t0);
        s->time_ready = 1u;
    } else {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        if (s->freq.QuadPart != 0) {
            const long long d = now.QuadPart - s->t0.QuadPart;
            return (uint32_t)((d * 1000000LL) / s->freq.QuadPart);
        }
    }
    return 0u;
#else
    return (uint32_t)((clock() * 1000000L) / CLOCKS_PER_SEC);
#endif
}

void plat_wait_short(void *u, uint16_t ms)
{
    pc_slot_t *s = pc_slot(u);

    pc_check_hook_forbidden(s);
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    {
        const clock_t until = clock() + ((clock_t)ms * CLOCKS_PER_SEC) / 1000;
        while (clock() < until) {
            /* 空转：仅上位机，目标机上绝不使用 */
        }
    }
#endif
}

void plat_dmb(void)
{
#if defined(_WIN32)
    MemoryBarrier();
#elif defined(__GNUC__)
    __sync_synchronize();
#endif
}

void plat_isb(void)
{
    plat_dmb();
}

void plat_enter_critical(void *u)
{
    pc_slot_t *s = pc_slot(u);

    pc_check_hook_forbidden(s);
    if (s != NULL) {
        s->crit = 1u;
    }
}

void plat_exit_critical(void *u)
{
    pc_slot_t *s = pc_slot(u);

    if (s != NULL) {
        s->crit = 0u;
    }
}

/* ------------------------------------------------------------------
 * NVM：已绑定时用上位机文件槽，否则用内存版 A/B。
 * 两个方向都字节透明 —— 16 B 槽头归内核所有。
 * ------------------------------------------------------------------ */

int plat_nvm_read_slot(void *u, uint8_t slot, uint8_t *buf, uint32_t cap,
                       uint32_t *out_len)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL || slot > 1u || buf == NULL || out_len == NULL) {
        return -1;
    }
    pc_check_hook_forbidden(s);
    if (s->host != NULL && s->host->nvm_read != NULL) {
        return s->host->nvm_read(s->user, slot, buf, cap, out_len);
    }
    if (s->nvm_len[slot] == 0u) {
        return -1;                        /* 空槽 */
    }
    if (s->nvm_len[slot] > cap) {
        return -1;
    }
    memcpy(buf, s->nvm[slot], (size_t)s->nvm_len[slot]);
    *out_len = s->nvm_len[slot];
    return 0;
}

int plat_nvm_erase_slot(void *u, uint8_t slot)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL || slot > 1u) {
        return -1;
    }
    pc_check_hook_forbidden(s);
    if (s->host != NULL && s->host->nvm_erase != NULL) {
        return s->host->nvm_erase(s->user, slot);
    }
    s->nvm_len[slot] = 0u;
    return 0;
}

int plat_nvm_write_slot(void *u, uint8_t slot, const uint8_t *buf, uint32_t len)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL || slot > 1u || buf == NULL) {
        return -1;
    }
    pc_check_hook_forbidden(s);
    if (s->host != NULL && s->host->nvm_write != NULL) {
        return s->host->nvm_write(s->user, slot, buf, len);
    }
    if (len > PC_NVM_CAP) {
        return -1;
    }
    memcpy(s->nvm[slot], buf, (size_t)len);
    s->nvm_len[slot] = len;
    return 0;
}

int plat_nvm_commit_slot(void *u, uint8_t slot)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL || slot > 1u) {
        return -1;
    }
    pc_check_hook_forbidden(s);
    if (s->host != NULL && s->host->nvm_commit != NULL) {
        return s->host->nvm_commit(s->user, slot);
    }
    return 0;
}

int plat_nvm_inc_boot_seq(void *u, uint32_t *out)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL || out == NULL) {
        return -1;
    }
    pc_check_hook_forbidden(s);
    if (s->host != NULL && s->host->nvm_boot_seq != NULL) {
        return s->host->nvm_boot_seq(s->user, out);
    }
    ++s->boot_seq;
    *out = s->boot_seq;
    return 0;
}

/* ------------------------------------------------------------------
 * 网络：已绑定时用上位机队列，否则只用捕获替身。
 * ------------------------------------------------------------------ */

int plat_udp_send(void *u, const uint8_t *buf, uint32_t len)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL) {
        return -1;
    }
    pc_check_hook_forbidden(s);
    if (s->host != NULL && s->host->udp_send != NULL) {
        return s->host->udp_send(s->user, buf, len);
    }
    if (buf != NULL && len <= (uint32_t)sizeof(s->tx_cap)) {
        memcpy(s->tx_cap, buf, (size_t)len);   /* 测试接缝 */
        s->tx_cap_len = len;
    }
    return -1;                            /* 没有 socket：计入 tx_drop */
}

int plat_udp_recv(void *u, uint8_t *buf, uint32_t cap)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL) {
        return -1;
    }
    pc_check_hook_forbidden(s);
    if (s->host != NULL && s->host->udp_recv != NULL) {
        return s->host->udp_recv(s->user, buf, cap);
    }
    (void)buf;
    (void)cap;
    return 0;
}

/* ------------------------------------------------------------------
 * 杂项
 * ------------------------------------------------------------------ */

int plat_di_gse(void *u)
{
    pc_slot_t *s = pc_slot(u);

    if (s != NULL && s->host != NULL && s->host->di_gse != NULL) {
        return (s->host->di_gse(s->user) != 0) ? 1 : 0;
    }
    return 1;                             /* 测试槽或未接线默认高电平 */
}

void plat_hook_trace_enter(void *u)
{
    const size_t d = pc_hook_depth_get();

    (void)u;
    pc_hook_depth_set(d + 1u);
}

void plat_hook_trace_exit(void *u)
{
    const size_t d = pc_hook_depth_get();

    (void)u;
    if (d > 0u) {
        pc_hook_depth_set(d - 1u);
    }
}

void plat_test_pre_delay(void *u)
{
    pc_slot_t *s = pc_slot(u);

    if (s != NULL && s->host != NULL && s->host->test_pre_delay != NULL) {
        s->host->test_pre_delay(s->user);
    }
}

void plat_log(void *u, uint8_t level, const char *msg)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL) {
        return;
    }
    pc_check_hook_forbidden(s);
    ++s->log_count;
    if (s->host != NULL && s->host->log != NULL) {
        s->host->log(s->user, level, msg);
    }
}

void plat_panic(void *u, const char *msg)
{
    pc_slot_t *s = pc_slot(u);

    if (s == NULL) {
        return;
    }
    pc_check_hook_forbidden(s);
    ++s->log_count;
    if (s->host != NULL && s->host->log != NULL) {
        s->host->log(s->user, (uint8_t)SITDBG_LOG_ERR, msg);
    }
}
