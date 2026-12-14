/*
 * exchange.c -- R0..R5 初始化、单字 / 多字 seqlock（TS19 2.10.2/2.10.10）
 *
 * 此处遵守的钩子路径规则：
 *   - 不分配、不做 I/O、不等锁：seqlock 写者只
 *     递增计数器，绝不空转等待；
 *   - 多字采样逐个字直接拷进 R2，异常栈上
 *     不放临时数组（Q-30）；
 *   - 读方发现序号为奇数或已变化时返回 1，
 *     让调用方把该帧标记为 SIT_TXF_SEQLOCK_DROP，而不是发出
 *     半更新的采样数据（Q-26）。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "sitdbg_exchange.h"
#include "sitdbg_ctx.h"
#include "platform.h"

#include <string.h>

/* 余字打包规则（TsSampling.cpp:26-43）：1..3 字节尾巴的最后一个字
 * 把字节放在槽的低位部分；I8/I16/I32 做符号扩展，
 * 其余类型高位补零。逻辑内联在
 * ex_write_multi 里实现，因此无需临时数组（Q-30）。 */

static int ex_is_signed(uint8_t type)
{
    return (type == (uint8_t)SIT_TYPE_I8
         || type == (uint8_t)SIT_TYPE_I16
         || type == (uint8_t)SIT_TYPE_I32) ? 1 : 0;
}

void ex_init_area(sitdbg_ctx_t *ctx)
{
    if (ctx == NULL) {
        return;
    }

    memset((void *)&ctx->r0, 0, sizeof(ctx->r0));
    memset((void *)&ctx->r1, 0, sizeof(ctx->r1));
    memset((void *)ctx->r2, 0, sizeof(ctx->r2));
    memset((void *)ctx->r3, 0, sizeof(ctx->r3));
    memset((void *)ctx->r4, 0, sizeof(ctx->r4));
    memset((void *)&ctx->r5, 0, sizeof(ctx->r5));
    memset((void *)&ctx->diag, 0, sizeof(ctx->diag));

    ctx->r0.magic = SITDBG_R0_MAGIC;
    ctx->r0.layout_ver = (uint16_t)SITDBG_LAYOUT_VER;
    ctx->r0.len = (uint16_t)sizeof(sitdbg_r0_t);

    /* Q-21：全部未注册时不能看起来像 PP0 是入口。 */
    ctx->r1.entry_pp = 0xFFu;
    ctx->r1.exit_pp = 0xFFu;
}

void ex_write_slot(sitdbg_ctx_t *ctx, uint16_t slot, uint32_t value)
{
    if (ctx == NULL || slot >= SIT_R2_CAP) {
        if (ctx != NULL) {
            ++ctx->diag.slot_ovf;
        }
        return;
    }
    ctx->r2[slot] = value;
}

int ex_write_multi(sitdbg_ctx_t *ctx, uint16_t first_slot, uint32_t addr,
                   uint8_t width, uint8_t type)
{
    uint32_t need;
    uint32_t w;
    uint32_t off;
    uint32_t seq;
    int rc = 0;
    const int sign_extend = ex_is_signed(type);

    if (ctx == NULL || width == 0u) {
        return SITDBG_E_PARAM;
    }
    need = ((uint32_t)width + 3u) / 4u;
    if (need > (uint32_t)SIT_R2_CAP
        || (uint32_t)first_slot > (uint32_t)SIT_R2_CAP - need) {
        ++ctx->diag.slot_ovf;
        return SITDBG_E_PARAM;
    }

    /* 奇数窗口：读方重试，写方绝不等待 */
    seq = (uint32_t)ctx->r1.seq_lock;
    ctx->r1.seq_lock = (uint16_t)(seq + 1u);
    plat_dmb();

/* Q-30：异常栈上不放临时数组。每个字调用一次
 * plat_mem_read（平台返回 1..4 字节的大端值），
 * 最后一个字的尾巴移到低位，并按 I8/I16/I32
 * 做符号扩展，与 TsSampling.cpp:226-243 完全一致。 */
    for (w = 0u, off = 0u; w < need; ++w, off += 4u) {
        const uint32_t rem = (uint32_t)width - off;
        const uint8_t  chunk = (uint8_t)((rem >= 4u) ? 4u : rem);
        uint32_t word = 0u;

        if (plat_mem_read(ctx->init.plat_user, addr + off, chunk, &word) != 0) {
            word = 0u;
            rc = SITDBG_E_IO;
        }
        if (chunk < 4u && sign_extend != 0 && word != 0u) {
            const uint32_t bits = (uint32_t)chunk * 8u;
            if ((word & (1u << (bits - 1u))) != 0u) {
                word |= ~((1u << bits) - 1u);
            }
        }

        ctx->r2[first_slot + (uint16_t)w] = word;
    }

    plat_dmb();
    ctx->r1.seq_lock = (uint16_t)(seq + 2u);

    return rc;
}

int ex_read_multi(const sitdbg_ctx_t *ctx, uint16_t first_slot, uint16_t count,
                  uint32_t *out)
{
    uint32_t seq;
    uint16_t i;

    if (ctx == NULL || out == NULL || count == 0u) {
        return SITDBG_E_PARAM;
    }
    if ((uint32_t)first_slot > (uint32_t)SIT_R2_CAP - (uint32_t)count) {
        return SITDBG_E_PARAM;
    }

    seq = (uint32_t)ctx->r1.seq_lock;
    plat_dmb();
    if ((seq & 1u) != 0u) {
        return 1;                          /* 写者正处于窗口内 */
    }
    for (i = 0u; i < count; ++i) {
        out[i] = ctx->r2[first_slot + i];
    }
    plat_dmb();

    return (ctx->r1.seq_lock == (uint16_t)seq) ? 0 : 1;
}

int32_t ex_sat_i64_to_i32(int64_t v)
{
    if (v > (int64_t)2147483647LL) {
        return (int32_t)2147483647LL;
    }
    if (v < (int64_t)(-2147483647LL - 1LL)) {
        return (int32_t)(-2147483647LL - 1LL);
    }
    return (int32_t)v;
}

uint32_t ex_sat_i64_to_u32(int64_t v)
{
    if (v > (int64_t)4294967295LL) {
        return 0xFFFFFFFFu;
    }
    if (v < 0) {
        return 0u;
    }
    return (uint32_t)v;
}
