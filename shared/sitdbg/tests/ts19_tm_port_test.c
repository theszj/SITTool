/*
 * ts19_tm_port_test.c -- behaviour test for the TianMai adapter (plat_tm.c)
 *                        with a PC implementation of the 24 tm_* symbols
 *                        (TS19 19c follow-up; plan 19c judge (1)(2)(3))
 *
 * Why this exists: 19c could only prove that plat_tm.c COMPILES. The parts
 * that are most likely to be wrong on the target are exactly the ones that
 * never ran: unaligned access, width 3, and the byte order of 16/32-bit
 * samples (the target endianness is still an open question). This file maps
 * a real 64 KB region at 0x00400000, lets plat_tm.c dereference it through
 * volatile pointers, and checks the result against the DEFINITION of
 * "native value of the addressed bytes".
 *
 * It also checks that every plat_* forwards to the right tm_* and that the
 * guards (NULL, width 0/5, slot > 1, wrap) behave.
 *
 * Build (nothing else linked, no core, no Qt):
 *   gcc -std=c99 -Wall -Wextra -pedantic -DSITDBG_PLATFORM_TIANMAI \
 *       -I shared/sitdbg/include -I shared/sitdbg/platform \
 *       -I shared/sitdbg/platform/tianmai \
 *       -o tmtp.exe shared/sitdbg/tests/ts19_tm_port_test.c \
 *                  shared/sitdbg/platform/tianmai/plat_tm.c
 *
 * ASCII only, no BOM.
 */

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <windows.h>

#include "tm_port.h"
#include "platform.h"

/* 0x00400000 is occupied by this executable on some builds (error 487), so
 * the base is chosen at run time from a list of low-address candidates. */
#define MEM_HINT0  0x01000000u
#define MEM_HINT1  0x10000000u
#define MEM_HINT2  0x20000000u
#define MEM_HINT3  0x30000000u
#define MEM_SIZE   0x00010000u

static uint32_t g_base = MEM_HINT0;

static int g_total;
static int g_fail;

static void ck(int cond, const char *what)
{
    ++g_total;
    if (cond == 0) {
        ++g_fail;
        printf("FAIL: %s\n", what);
    }
}


/* ------------------------------------------------------------------
 * PC implementation of the port contract, with capture for assertions
 * ------------------------------------------------------------------ */

static struct {
    unsigned sleep_calls;
    unsigned crit_in;
    unsigned crit_out;
    unsigned dmb_calls;
    unsigned isb_calls;
    unsigned log_calls;
    unsigned panic_calls;
    unsigned halt_calls;
    unsigned advance_calls;
    unsigned disable_calls;
    unsigned install_calls;
    unsigned commit_calls;
    unsigned tx_calls;

    uint16_t halt_code;
    uint8_t  log_level;
    char     log_last[64];
    char     panic_last[64];

    uint8_t  nvm[2][4096];
    uint32_t nvm_len[2];
    uint32_t boot_seq;
    int      nvm_read_fail;

    uint8_t  dbg_ch;
    uint32_t dbg_addr[32];
    uint8_t  dbg_en[32];
    int      dbg_used[32];

    tm_hook_fn hook_fn;
    void      *hook_ctx;

    uint8_t  tx[1600];
    uint32_t tx_len;

    uint8_t  rx[1600];
    uint32_t rx_len;

    uint32_t exc_pc;
    void    *adv_frame;
    uint8_t  adv_ch;
} p;

static void port_reset(void)
{
    memset(&p, 0, sizeof(p));
    p.dbg_ch = 5u;
    p.exc_pc = 0x1000u;
}

/* ---- 1. time / scheduling ---- */

uint32_t tm_time_us(void)
{
    return (uint32_t)(((uint64_t)clock() * 1000000ULL) / (uint64_t)CLOCKS_PER_SEC);
}

void tm_sleep_ms(uint32_t ms)
{
    (void)ms;
    ++p.sleep_calls;
}

/* ---- 2. critical section ---- */

void tm_critical_enter(void)
{
    ++p.crit_in;
}

void tm_critical_exit(void)
{
    ++p.crit_out;
}

/* ---- 3. barriers ---- */

void tm_barrier_dmb(void)
{
    ++p.dmb_calls;
}

void tm_barrier_isb(void)
{
    ++p.isb_calls;
}

/* ---- 4. NVM ---- */

int tm_nvm_read(uint8_t slot, uint8_t *buf, uint32_t cap, uint32_t *out_len)
{
    if (slot > 1u || buf == NULL || out_len == NULL) {
        return -1;
    }
    if (p.nvm_read_fail != 0) {
        return -1;
    }
    if (p.nvm_len[slot] == 0u || p.nvm_len[slot] > cap) {
        return -1;
    }
    memcpy(buf, p.nvm[slot], p.nvm_len[slot]);
    *out_len = p.nvm_len[slot];
    return 0;
}

int tm_nvm_erase(uint8_t slot)
{
    if (slot > 1u) {
        return -1;
    }
    p.nvm_len[slot] = 0u;
    return 0;
}

int tm_nvm_write(uint8_t slot, const uint8_t *buf, uint32_t len)
{
    if (slot > 1u || buf == NULL || len > sizeof(p.nvm[0])) {
        return -1;
    }
    memcpy(p.nvm[slot], buf, len);
    p.nvm_len[slot] = len;
    return 0;
}

int tm_nvm_commit(uint8_t slot)
{
    if (slot > 1u) {
        return -1;
    }
    ++p.commit_calls;
    return 0;
}

int tm_nvm_boot_seq(uint32_t *out)
{
    if (out == NULL) {
        return -1;
    }
    ++p.boot_seq;
    *out = p.boot_seq;
    return 0;
}

/* ---- 5. UDP ---- */

int tm_udp_send(const uint8_t *buf, uint32_t len)
{
    if (buf == NULL || len > sizeof(p.tx)) {
        return -1;
    }
    memcpy(p.tx, buf, len);
    p.tx_len = len;
    ++p.tx_calls;
    return 0;
}

int tm_udp_recv(uint8_t *buf, uint32_t cap)
{
    uint32_t rlen = p.rx_len;

    if (buf == NULL) {
        return -1;
    }
    if (rlen == 0u) {
        return 0;                      /* nothing queued */
    }
    if (rlen > cap) {
        return -1;
    }
    memcpy(buf, p.rx, rlen);
    p.rx_len = 0u;                     /* one frame per call */
    return (int)rlen;
}

/* ---- 6. debug registers ---- */

uint8_t tm_dbg_channel_count(void)
{
    return p.dbg_ch;
}

int tm_dbg_set_addr(uint8_t ch, uint32_t addr)
{
    if (ch >= 32u) {
        return -1;
    }
    p.dbg_addr[ch] = addr;
    p.dbg_used[ch] = 1;
    return 0;
}

int tm_dbg_enable(uint8_t ch)
{
    if (ch >= 32u) {
        return -1;
    }
    p.dbg_en[ch] = 1u;
    return 0;
}

int tm_dbg_readback(uint8_t ch, uint32_t *out)
{
    if (ch >= 32u || out == NULL || p.dbg_used[ch] == 0) {
        return -1;
    }
    *out = p.dbg_addr[ch];
    return 0;
}

void tm_dbg_disable_all(void)
{
    ++p.disable_calls;
}

int tm_dbg_install(tm_hook_fn fn, void *ctx)
{
    ++p.install_calls;
    p.hook_fn = fn;
    p.hook_ctx = ctx;
    return 0;
}

void tm_dbg_advance_beyond_bp(void *frame, uint8_t ch)
{
    ++p.advance_calls;
    p.adv_frame = frame;
    p.adv_ch = ch;
}

uint32_t tm_exc_get_pc(void *frame)
{
    (void)frame;
    return p.exc_pc;
}

/* ---- 7. fault ---- */

void tm_halt(uint16_t code)
{
    ++p.halt_calls;
    p.halt_code = code;
}

/* ---- 8. log ---- */

void tm_log(uint8_t level, const char *msg)
{
    ++p.log_calls;
    p.log_level = level;
    if (msg != NULL) {
        strncpy(p.log_last, msg, sizeof(p.log_last) - 1u);
    }
}

void tm_panic(const char *msg)
{
    ++p.panic_calls;
    if (msg != NULL) {
        strncpy(p.panic_last, msg, sizeof(p.panic_last) - 1u);
    }
}

/* ------------------------------------------------------------------
 * assertions
 * ------------------------------------------------------------------ */

static void native_image(uint32_t v, uint8_t out[4])
{
    memcpy(out, &v, 4u);
}

static uint32_t native_value(const uint8_t *bytes, uint8_t n)
{
    uint8_t img[4];
    uint32_t v = 0u;

    memset(img, 0, sizeof(img));
    memcpy(img, bytes, n);              /* native order by definition */
    memcpy(&v, img, sizeof(v));
    return v;
}

static void put_bytes(uint32_t addr, const uint8_t *b, uint8_t n)
{
    uint8_t i;
    for (i = 0u; i < n; ++i) {
        (void)plat_mem_write(NULL, addr + (uint32_t)i, 1u, (uint32_t)b[i]);
    }
}

static void get_bytes(uint32_t addr, uint8_t *b, uint8_t n)
{
    uint8_t i;
    uint32_t v = 0u;
    for (i = 0u; i < n; ++i) {
        (void)plat_mem_read(NULL, addr + (uint32_t)i, 1u, &v);
        b[i] = (uint8_t)v;
    }
}

/* ------------------------------------------------------------------
 * test bodies
 * ------------------------------------------------------------------ */

static void test_memory(void)
{
    uint32_t v = 0u;
    uint32_t exp = 0u;
    uint8_t  img[4];
    const uint8_t pat[6] = { 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u };
    uint8_t  back[4];

    /* aligned 1/2/4 round trip */
    ck(plat_mem_write(NULL, g_base + 0x1000u, 1u, 0xABu) == 0, "write u8 returns 0");
    v = 0u;
    ck(plat_mem_read(NULL, g_base + 0x1000u, 1u, &v) == 0 && v == 0xABu, "read u8");
    ck(plat_mem_write(NULL, g_base + 0x1010u, 2u, 0x1234u) == 0, "write u16 returns 0");
    v = 0u;
    ck(plat_mem_read(NULL, g_base + 0x1010u, 2u, &v) == 0 && v == 0x1234u, "read u16");
    ck(plat_mem_write(NULL, g_base + 0x1020u, 4u, 0xDEADBEEFu) == 0, "write u32 returns 0");
    v = 0u;
    ck(plat_mem_read(NULL, g_base + 0x1020u, 4u, &v) == 0 && v == 0xDEADBEEFu, "read u32");

    /* the four bytes in memory must be the native image of the value:
     * this is what proves the adapter does not silently swap endianness */
    native_image(0xDEADBEEFu, img);
    get_bytes(g_base + 0x1020u, back, 4u);
    ck(memcmp(back, img, 4u) == 0, "u32 stored as native image");

    /* unaligned and width-3 reads against the definition */
    put_bytes(g_base + 0x1040u, pat, 6u);
    exp = native_value(&pat[0], 4u);
    v = 0u;
    ck(plat_mem_read(NULL, g_base + 0x1040u, 4u, &v) == 0 && v == exp, "aligned u32 of pattern");
    exp = native_value(&pat[1], 2u);
    v = 0u;
    ck(plat_mem_read(NULL, g_base + 0x1041u, 2u, &v) == 0 && v == exp, "unaligned u16");
    exp = native_value(&pat[1], 4u);
    v = 0u;
    ck(plat_mem_read(NULL, g_base + 0x1041u, 4u, &v) == 0 && v == exp, "unaligned u32");
    exp = native_value(&pat[1], 3u);
    v = 0u;
    ck(plat_mem_read(NULL, g_base + 0x1041u, 3u, &v) == 0 && v == exp, "width 3 unaligned");

    /* unaligned write, then read the bytes back */
    ck(plat_mem_write(NULL, g_base + 0x1051u, 2u, 0x7788u) == 0, "unaligned u16 write");
    native_image(0x7788u, img);
    get_bytes(g_base + 0x1051u, back, 2u);
    ck(memcmp(back, img, 2u) == 0, "unaligned u16 stored as native image");

    ck(plat_mem_write(NULL, g_base + 0x1060u, 3u, 0x00A1B2u) == 0, "width 3 write");
    v = 0u;
    ck(plat_mem_read(NULL, g_base + 0x1060u, 3u, &v) == 0 && v == 0x00A1B2u, "width 3 round trip");

    /* crossing an internal 4 KB page boundary */
    ck(plat_mem_write(NULL, g_base + 0x0FFEu, 4u, 0x01020304u) == 0, "u32 across page boundary");
    v = 0u;
    ck(plat_mem_read(NULL, g_base + 0x0FFEu, 4u, &v) == 0 && v == 0x01020304u,
       "u32 across page boundary reads back");

    /* guards */
    ck(plat_mem_read(NULL, g_base, 0u, &v) == -1, "read width 0 rejected");
    ck(plat_mem_read(NULL, g_base, 5u, &v) == -1, "read width 5 rejected");
    ck(plat_mem_read(NULL, g_base, 4u, NULL) == -1, "read NULL out rejected");
    ck(plat_mem_write(NULL, g_base, 0u, 1u) == -1, "write width 0 rejected");
    ck(plat_mem_write(NULL, g_base, 5u, 1u) == -1, "write width 5 rejected");

    /* premap: no-op, but the wrap guard must fire */
    ck(plat_mem_premap_range(NULL, g_base, 16u) == 0, "premap ok");
    ck(plat_mem_premap_range(NULL, g_base, 0u) == 0, "premap width 0 ok");
    ck(plat_mem_premap_range(NULL, 0xFFFFFFFFu, 2u) == -1, "premap wrap rejected");
}

static void dummy_hook(void *ctx, void *frame)
{
    (void)ctx;
    (void)frame;
}

static void test_dbgreg(void)
{
    uint32_t v = 0u;

    ck(plat_dbgreg_count(NULL) == 5u, "dbgreg_count forwards 5");
    p.dbg_ch = 40u;
    ck(plat_dbgreg_count(NULL) == 16u, "dbgreg_count clamps to 16");
    p.dbg_ch = 5u;

    ck(plat_dbgreg_set_addr(NULL, 0u, 0x1000u) == 0, "set_addr forwards ok");
    ck(p.dbg_addr[0] == 0x1000u, "set_addr reached the port");
    ck(plat_dbgreg_enable(NULL, 0u) == 0 && p.dbg_en[0] == 1u, "enable forwards");
    ck(plat_dbgreg_readback(NULL, 0u, &v) == 0 && v == 0x1000u, "readback forwards");
    ck(plat_dbgreg_readback(NULL, 0u, NULL) == -1, "readback NULL rejected");

    plat_hook_disable_all(NULL);
    ck(p.disable_calls == 1u, "disable_all forwards");

    ck(plat_hook_install(NULL, dummy_hook, (void *)0x1234) == 0,
       "hook_install forwards");
    ck(p.install_calls == 1u && p.hook_ctx == (void *)0x1234, "hook_install reached the port");
    ck(plat_hook_install(NULL, NULL, NULL) == -1, "hook_install NULL rejected");

    plat_hook_advance_beyond_bp(NULL, (void *)0x99, 3u);
    ck(p.advance_calls == 1u && p.adv_frame == (void *)0x99 && p.adv_ch == 3u,
       "advance_beyond_bp forwards");

    ck(plat_exc_get_pc((void *)0) == 0x1000u, "exc_get_pc forwards");
}

static void test_nvm(void)
{
    uint8_t  buf[32];
    uint8_t  back[32];
    uint32_t len = 0u;
    uint32_t seq = 0u;
    uint8_t  i;

    for (i = 0u; i < (uint8_t)sizeof(buf); ++i) {
        buf[i] = (uint8_t)(0xC0u + i);
    }

    ck(plat_nvm_write_slot(NULL, 0u, buf, (uint32_t)sizeof(buf)) == 0, "nvm write ok");
    memset(back, 0, sizeof(back));
    ck(plat_nvm_read_slot(NULL, 0u, back, (uint32_t)sizeof(back), &len) == 0
       && len == (uint32_t)sizeof(buf)
       && memcmp(back, buf, sizeof(buf)) == 0, "nvm read byte transparent");

    len = 0u;
    ck(plat_nvm_read_slot(NULL, 1u, back, (uint32_t)sizeof(back), &len) == -1,
       "nvm read empty slot fails");

    ck(plat_nvm_commit_slot(NULL, 0u) == 0 && p.commit_calls == 1u, "nvm commit forwards");

    ck(plat_nvm_erase_slot(NULL, 0u) == 0, "nvm erase ok");
    len = 0u;
    ck(plat_nvm_read_slot(NULL, 0u, back, (uint32_t)sizeof(back), &len) == -1,
       "nvm read after erase fails");

    ck(plat_nvm_inc_boot_seq(NULL, &seq) == 0 && seq == 1u, "boot_seq 1");
    ck(plat_nvm_inc_boot_seq(NULL, &seq) == 0 && seq == 2u, "boot_seq increments");
    ck(plat_nvm_inc_boot_seq(NULL, NULL) == -1, "boot_seq NULL rejected");

    ck(plat_nvm_read_slot(NULL, 2u, back, (uint32_t)sizeof(back), &len) == -1,
       "nvm read slot 2 rejected");
    ck(plat_nvm_write_slot(NULL, 2u, buf, 4u) == -1, "nvm write slot 2 rejected");
    ck(plat_nvm_commit_slot(NULL, 2u) == -1, "nvm commit slot 2 rejected");
    ck(plat_nvm_write_slot(NULL, 0u, NULL, 4u) == -1, "nvm write NULL rejected");

    /* port-side failure must propagate, not be swallowed */
    p.nvm_read_fail = 1;
    len = 0u;
    ck(plat_nvm_read_slot(NULL, 0u, back, (uint32_t)sizeof(back), &len) == -1,
       "port read failure propagates");
    p.nvm_read_fail = 0;
}

static void test_udp(void)
{
    uint8_t  tx[8] = { 0x33u, 0xAAu, 0x00u, 0x00u, 0x14u, 0x00u, 0x00u, 0x00u };
    uint8_t  rx[1600];
    uint8_t  in[8] = { 0x44u, 0xAAu, 1u, 2u, 3u, 4u, 5u, 6u };
    int      n = 0;

    ck(plat_udp_send(NULL, tx, (uint32_t)sizeof(tx)) == 0, "udp send ok");
    ck(p.tx_calls == 1u && p.tx_len == (uint32_t)sizeof(tx)
       && memcmp(p.tx, tx, sizeof(tx)) == 0, "udp send forwarded the bytes");
    ck(plat_udp_send(NULL, NULL, 4u) == -1, "udp send NULL rejected");

    memcpy(p.rx, in, sizeof(in));
    p.rx_len = (uint32_t)sizeof(in);
    n = plat_udp_recv(NULL, rx, (uint32_t)sizeof(rx));
    ck(n == (int)sizeof(in) && memcmp(rx, in, sizeof(in)) == 0, "udp recv forwarded the frame");

    n = plat_udp_recv(NULL, rx, (uint32_t)sizeof(rx));
    ck(n == 0, "udp recv empty returns 0");
    ck(plat_udp_recv(NULL, rx, 0u) == -1, "udp recv cap 0 rejected");
}

static void test_misc(void)
{
    uint32_t t1 = 0u;
    uint32_t t2 = 0u;

    t1 = plat_time_us(NULL);
    t2 = plat_time_us(NULL);
    ck(t2 >= t1, "time_us monotonic");

    plat_wait_short(NULL, 0u);
    ck(p.sleep_calls == 0u, "wait_short(0) does not sleep");
    plat_wait_short(NULL, 5u);
    ck(p.sleep_calls == 1u, "wait_short(5) sleeps once");

    plat_dmb();
    plat_isb();
    ck(p.dmb_calls == 1u && p.isb_calls == 1u, "dmb/isb forwarded");

    plat_enter_critical(NULL);
    plat_exit_critical(NULL);
    ck(p.crit_in == 1u && p.crit_out == 1u, "critical section forwarded");

    ck(plat_di_gse(NULL) == 1, "di_gse is 1 (2.6.1)");

    plat_hook_trace_enter(NULL);
    plat_hook_trace_exit(NULL);
    plat_test_pre_delay(NULL);
    ck(p.log_calls == 0u, "trace/pre_delay are silent no-ops");

    plat_log(NULL, 0u, "hello");
    ck(p.log_calls == 1u && p.log_level == 0u && strcmp(p.log_last, "hello") == 0,
       "log forwards level and text");

    plat_panic(NULL, "boom");
    ck(p.panic_calls == 1u && strcmp(p.panic_last, "boom") == 0, "panic forwards text");

    plat_fault_latch(NULL, 0x0002u);
    ck(p.halt_calls == 1u && p.halt_code == 0x0002u, "fault_latch -> halt(code)");
}

/* ------------------------------------------------------------------
 * main
 * ------------------------------------------------------------------ */

int main(void)
{
    void *mem;

    {
        const uint32_t cand[4] = { MEM_HINT0, MEM_HINT1, MEM_HINT2, MEM_HINT3 };
        int i;

        mem = NULL;
        for (i = 0; i < 4 && mem == NULL; ++i) {
            void *try_at = VirtualAlloc((void *)(size_t)cand[i], (size_t)MEM_SIZE,
                                        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            if (try_at != NULL) {
                g_base = cand[i];
                mem = try_at;
            }
        }
        if (mem == NULL) {
            void *any = VirtualAlloc(NULL, (size_t)MEM_SIZE,
                                     MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            if (any != NULL && ((size_t)any >> 32) == 0) {
                g_base = (uint32_t)(size_t)any;
                mem = any;
            } else if (any != NULL) {
                (void)VirtualFree(any, 0, MEM_RELEASE);
            }
        }
        if (mem == NULL) {
            printf("SKIP: no 32-bit-safe test region (GetLastError=%lu)\n",
                   (unsigned long)GetLastError());
            return 2;
        }
    }

    port_reset();
    test_memory();

    port_reset();
    test_dbgreg();

    port_reset();
    test_nvm();

    port_reset();
    test_udp();

    port_reset();
    test_misc();

    printf("TM PORT TESTS: %d/%d  (mem base 0x%08X)\n",
           g_total - g_fail, g_total, (unsigned)g_base);
    return (g_fail == 0) ? 0 : 1;
}
