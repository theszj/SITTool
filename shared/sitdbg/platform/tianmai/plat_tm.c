/*
 * plat_tm.c -- sitdbg 内核的天脉（ACoreOS）适配层
 *              （TS19 19c 骨架；方案 2.1 规则 2 / 2.3 / 2.5；D-2 = C）
 *
 * 这是唯一允许出现目标 OS / CPU 细节的文件（方案 2.1
 * 规则 2）。它刻意写得薄：凡是需要尚未确认的事实，
 * 一律改为调用 tm_port.h 中声明的 tm_* 符号，因此移植
 * 工作清单就是 nm -u plat_tm.o | grep tm_（24 个符号，见
 * PORT_REQUIREMENTS.md）。
 *
 * 以下部分已实现，无需确认：
 *   - 通过 volatile 指针按“原生字节序”访问内存。
 *     方案 2.3 要求 plat_mem_* 返回 CPU 真正看到的值；PC
 *     适配层的大端只是被仿真内存的产物，不是
 *     协议规则。非对齐路径在运行时检测字节序，
 *     而不是在编译期猜测（见 tm_little_endian）。
 *   - premap = 空操作：目标机没有需要建立的 MMU 映射。
 *   - DI GSE 门 = 1（方案 2.6.1，已冻结）。
 *   - 钩子追踪 / pre 延时 = 空操作（两者只为 PC 仿真器存在）。
 *   - 没有文件作用域可变状态：2026-12-01 的六实例教训
 *     （见 TS19b-3b 8.2）不在目标机侧重演。
 *
 * 构建：见 ../build/Makefile。到目标机第一天就加上
 * -DSITDBG_TM_STRICT_PORT，把未确认清单变成 #error，
 * 避免带着空移植层被误链接。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "../platform.h"
#include "tm_port.h"

#include <string.h>

#if defined(SITDBG_TM_STRICT_PORT)
#  error "TianMai port is not filled yet. Implement the 24 tm_* symbols of platform/tianmai/tm_port.h (time 2, critical 2, barriers 2, nvm 5, udp 2, debug registers 8, halt 1, log 2) in your port file, then drop -DSITDBG_TM_STRICT_PORT. See platform/tianmai/PORT_REQUIREMENTS.md."
#endif

/* ------------------------------------------------------------------
 * 辅助函数
 * ------------------------------------------------------------------ */

/* 1 = 小端。靠运行时检测，不靠配置：目标机的字节序
 * 目前仍是开放问题，编译期猜错会悄悄
 * 把每个 16/32 位采样换序。 */
static int tm_little_endian(void)
{
    const uint16_t probe = 1u;

    return (*(const uint8_t *)&probe) != 0u;
}

/* ------------------------------------------------------------------
 * 内存
 * ------------------------------------------------------------------ */

int plat_mem_read(void *u, uint32_t addr, uint8_t width, uint32_t *out)
{
    volatile const uint8_t *p = (volatile const uint8_t *)(size_t)addr;
    uint8_t  tmp[4];
    uint8_t  i;
    uint32_t v = 0u;

    (void)u;
    if (out == NULL || width == 0u || width > 4u) {
        return -1;
    }

    /* 对齐的 1/2/4 字节：一次原生访问，即 CPU 本身的做法 */
    if ((addr & (uint32_t)(width - 1u)) == 0u) {
        switch (width) {
        case 1u:
            *out = (uint32_t)(*(volatile const uint8_t *)p);
            return 0;
        case 2u:
            *out = (uint32_t)(*(volatile const uint16_t *)p);
            return 0;
        case 4u:
            *out = *(volatile const uint32_t *)p;
            return 0;
        default:
            break;                       /* 宽度 3：走下面的逐字节回退 */
        }
    }

    /* 非对齐或宽度 3：按原生顺序拼装（字节 0 = 最低地址） */
    memset(tmp, 0, sizeof(tmp));
    if (tm_little_endian() != 0) {
        for (i = 0u; i < width; ++i) {
            tmp[i] = p[i];
        }
    } else {
        for (i = 0u; i < width; ++i) {
            tmp[(uint8_t)(4u - width + i)] = p[i];
        }
    }
    memcpy(&v, tmp, sizeof(v));
    *out = v;
    return 0;
}

int plat_mem_write(void *u, uint32_t addr, uint8_t width, uint32_t val)
{
    volatile uint8_t *p = (volatile uint8_t *)(size_t)addr;
    uint8_t tmp[4];
    uint8_t i;

    (void)u;
    if (width == 0u || width > 4u) {
        return -1;
    }

    if ((addr & (uint32_t)(width - 1u)) == 0u) {
        switch (width) {
        case 1u:
            *(volatile uint8_t *)p = (uint8_t)val;
            return 0;
        case 2u:
            *(volatile uint16_t *)p = (uint16_t)val;
            return 0;
        case 4u:
            *(volatile uint32_t *)p = val;
            return 0;
        default:
            break;
        }
    }

    memcpy(tmp, &val, sizeof(tmp));
    if (tm_little_endian() != 0) {
        for (i = 0u; i < width; ++i) {
            p[i] = tmp[i];
        }
    } else {
        for (i = 0u; i < width; ++i) {
            p[i] = tmp[(uint8_t)(4u - width + i)];
        }
    }
    return 0;
}

int plat_mem_premap_range(void *u, uint32_t addr, uint32_t width)
{
    (void)u;
    if (width == 0u) {
        return 0;
    }
    if (addr + (width - 1u) < addr) {    /* 32 位回绕：调用方错误 */
        return -1;
    }
    return 0;                            /* 直接寻址，无需映射 */
}

/* ------------------------------------------------------------------
 * 断点通道
 * ------------------------------------------------------------------ */

uint8_t plat_dbgreg_count(void *u)
{
    uint8_t n;

    (void)u;
    n = tm_dbg_channel_count();
    return (n > (uint8_t)16) ? (uint8_t)16 : n;   /* R1 掩码为 16 位 */
}

int plat_dbgreg_set_addr(void *u, uint8_t ch, uint32_t addr)
{
    (void)u;
    return tm_dbg_set_addr(ch, addr);
}

int plat_dbgreg_enable(void *u, uint8_t ch)
{
    (void)u;
    return tm_dbg_enable(ch);
}

int plat_dbgreg_readback(void *u, uint8_t ch, uint32_t *out)
{
    (void)u;
    if (out == NULL) {
        return -1;
    }
    return tm_dbg_readback(ch, out);
}

void plat_hook_disable_all(void *u)
{
    (void)u;
    tm_dbg_disable_all();
}

int plat_hook_install(void *u, plat_hook_fn fn, void *ctx)
{
    (void)u;
    if (fn == NULL) {
        return -1;
    }
    return tm_dbg_install((tm_hook_fn)fn, ctx);
}

void plat_hook_advance_beyond_bp(void *u, void *frame, uint8_t ch)
{
    (void)u;
    tm_dbg_advance_beyond_bp(frame, ch);
}

uint32_t plat_exc_get_pc(void *frame)
{
    return tm_exc_get_pc(frame);
}

void plat_fault_latch(void *u, uint16_t code)
{
    (void)u;
    tm_halt(code);                       /* 在目标机上不会返回 */
}

/* ------------------------------------------------------------------
 * 时间 / 屏障 / 临界区
 * ------------------------------------------------------------------ */

uint32_t plat_time_us(void *u)
{
    (void)u;
    return tm_time_us();
}

void plat_wait_short(void *u, uint16_t ms)
{
    (void)u;
    if (ms != 0u) {
        tm_sleep_ms((uint32_t)ms);
    }
}

void plat_dmb(void)
{
    tm_barrier_dmb();
}

void plat_isb(void)
{
    tm_barrier_isb();
}

void plat_enter_critical(void *u)
{
    (void)u;
    tm_critical_enter();
}

void plat_exit_critical(void *u)
{
    (void)u;
    tm_critical_exit();
}

/* ------------------------------------------------------------------
 * NVM：字节透明，16 B 槽头归内核所有
 * ------------------------------------------------------------------ */

int plat_nvm_read_slot(void *u, uint8_t slot, uint8_t *buf, uint32_t cap,
                       uint32_t *out_len)
{
    (void)u;
    if (buf == NULL || out_len == NULL || slot > 1u) {
        return -1;
    }
    return tm_nvm_read(slot, buf, cap, out_len);
}

int plat_nvm_erase_slot(void *u, uint8_t slot)
{
    (void)u;
    if (slot > 1u) {
        return -1;
    }
    return tm_nvm_erase(slot);
}

int plat_nvm_write_slot(void *u, uint8_t slot, const uint8_t *buf, uint32_t len)
{
    (void)u;
    if (buf == NULL || slot > 1u) {
        return -1;
    }
    return tm_nvm_write(slot, buf, len);
}

int plat_nvm_commit_slot(void *u, uint8_t slot)
{
    (void)u;
    if (slot > 1u) {
        return -1;
    }
    return tm_nvm_commit(slot);
}

int plat_nvm_inc_boot_seq(void *u, uint32_t *out)
{
    (void)u;
    if (out == NULL) {
        return -1;
    }
    return tm_nvm_boot_seq(out);
}

/* ------------------------------------------------------------------
 * 网络：绝不从钩子路径调用
 * ------------------------------------------------------------------ */

int plat_udp_send(void *u, const uint8_t *buf, uint32_t len)
{
    (void)u;
    if (buf == NULL || len == 0u) {
        return -1;
    }
    return tm_udp_send(buf, len);
}

int plat_udp_recv(void *u, uint8_t *buf, uint32_t cap)
{
    (void)u;
    if (buf == NULL || cap == 0u) {
        return -1;
    }
    return tm_udp_recv(buf, cap);
}

/* ------------------------------------------------------------------
 * 杂项
 * ------------------------------------------------------------------ */

int plat_di_gse(void *u)
{
    (void)u;
    return 1;                            /* 方案 2.6.1：GSE 门未建模 */
}

void plat_hook_trace_enter(void *u)
{
    (void)u;                             /* 只有 PC 构建会统计这些 */
}

void plat_hook_trace_exit(void *u)
{
    (void)u;
}

void plat_test_pre_delay(void *u)
{
    (void)u;                             /* --pre-delay-us 是 PC 专用开关 */
}

void plat_log(void *u, uint8_t level, const char *msg)
{
    (void)u;
    if (msg != NULL) {
        tm_log(level, msg);
    }
}

void plat_panic(void *u, const char *msg)
{
    (void)u;
    tm_panic((msg != NULL) ? msg : "");
}
