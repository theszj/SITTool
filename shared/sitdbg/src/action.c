/*
 * action.c -- WRITE -> INJECT -> SAMPLE 动作链（TS19 v2.8 2.10.4 / 2.12）
 *
 * 链序是对旧仿真器的冻结性偏离（旧仿真器按
 * INJECT -> SAMPLE -> WRITE 执行，TsInstance.cpp:1567-1569）：同一个点
 * 同时带写入和采样时，采样必须看到写入后的值。
 *
 * 所有函数都在异常上下文中运行：不分配、不做 I/O、不等锁、不写日志。
 * 失败只累加计数器；是否上报由调用方决定（run_actions() 返回值
 * 非 0 时 hook.c 保持位图对应位为 0）。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "sitdbg.h"
#include "sitdbg_cfg.h"
#include "sitdbg_ctx.h"
#include "sitdbg_exchange.h"
#include "sitdbg_wave.h"
#include "platform.h"

/* duty_mask 位定义（与 sitdbg_cfg.h / DcPointDerive.cpp 保持一致） */
#define SITDBG_DUTY_SAMPLE  0x01u
#define SITDBG_DUTY_WRITE   0x02u
#define SITDBG_DUTY_INJECT  0x04u

/* ------------------------------------------------------------------
 * 辅助函数
 * ------------------------------------------------------------------ */

static int act_is_signed(uint8_t type)
{
    return (type == (uint8_t)SIT_TYPE_I8
         || type == (uint8_t)SIT_TYPE_I16
         || type == (uint8_t)SIT_TYPE_I32) ? 1 : 0;
}

/* 按有符号值读取当前变量（f32 由调用方处理）。 */
static int act_read_int(sitdbg_ctx_t *ctx, uint32_t addr, uint8_t type,
                        uint8_t width, int64_t *out)
{
    uint32_t raw = 0u;

    if (plat_mem_read(ctx->init.plat_user, addr, width, &raw) != 0) {
        return SITDBG_E_IO;
    }
    if (act_is_signed(type) != 0) {
        switch (width) {
        case 1: *out = (int64_t)(int8_t)(uint8_t)raw; break;
        case 2: *out = (int64_t)(int16_t)(uint16_t)raw; break;
        default: *out = (int64_t)(int32_t)raw; break;
        }
    } else {
        *out = (int64_t)raw;
    }
    return 0;
}

/* 四舍五入（远离零方向），Q16 -> 整数（TsWave.cpp:34-38） */
static int64_t act_round_q16(int64_t v)
{
    if (v >= 0) {
        return (v + 32768LL) >> 16;
    }
    return -(((-v) + 32768LL) >> 16);
}

/* ------------------------------------------------------------------
 * WRITE
 * ------------------------------------------------------------------ */

int do_write(sitdbg_ctx_t *ctx, const sitdbg_act_t *a, uint32_t k)
{
    const sitdbg_write_t *w;
    write_slot_t *s;

    if (ctx == NULL || a == NULL || a->idx >= ctx->cfg.write_cnt) {
        return SITDBG_E_PARAM;
    }
    w = &ctx->cfg.writes[a->idx];
    if (a->slot >= (uint16_t)SIT_R3_CAP) {
        return SITDBG_E_PARAM;
    }
    s = &ctx->r3[a->slot];

    if (s->state == (uint8_t)WR_RESTORE_PENDING) {
/* 防御路径：正常情况下由 pre_segment 自己完成恢复，
 * 但若某个心跳落到这里，必须把原值写回去。 */
        if (plat_mem_write(ctx->init.plat_user, w->addr, w->width, s->shadow) != 0) {
            ++ctx->diag.write_unmapped;
            return SITDBG_E_IO;
        }
        s->state = (uint8_t)WR_DONE;
        return 0;
    }
    if (s->state != (uint8_t)WR_ACTIVE) {
        return 0;                            /* 空闲或已完成 */
    }
    if (k < w->start_cycle || k > w->end_cycle) {
        return 0;
    }
    if (plat_mem_write(ctx->init.plat_user, w->addr, w->width, s->target) != 0) {
        ++ctx->diag.write_unmapped;
        return SITDBG_E_IO;
    }
    ++ctx->diag.act_write;
    return 0;
}

/* ------------------------------------------------------------------
 * INJECT
 * ------------------------------------------------------------------ */

int do_inject(sitdbg_ctx_t *ctx, const sitdbg_act_t *a, uint32_t k)
{
    const sitdbg_wave_t *w;
    wave_slot_t *s;
    int32_t value_q16;

    if (ctx == NULL || a == NULL || a->idx >= ctx->cfg.wave_cnt) {
        return SITDBG_E_PARAM;
    }
    w = &ctx->cfg.waves[a->idx];
    if (a->slot >= (uint16_t)SIT_R4_CAP) {
        return SITDBG_E_PARAM;
    }
    if (k < w->start_cycle || k > w->end_cycle) {
        return 0;                            /* 窗口之外：保持上次值 */
    }

    s = &ctx->r4[a->slot];
    if (s->inited == (uint8_t)SITDBG_WAVE_ST_IDLE) {
/* 兜底路径：仅当 pre 迟到尚未预装时在钩子内补一次初始化，
 * 窗口首拍仍不推进。 */
        wave_slot_prepare(ctx, w, s);
        s->inited = (uint8_t)SITDBG_WAVE_ST_RUNNING;
    } else if (s->inited == (uint8_t)SITDBG_WAVE_ST_ARMED) {
/* 正常快路径：pre_segment 已算好 64 位步进常数，首拍只切态、零除法。 */
        s->inited = (uint8_t)SITDBG_WAVE_ST_RUNNING;
    } else {
        wave_slot_advance(w, s);
    }
    value_q16 = wave_value_q16(w, s);

    if (w->target_type == (uint8_t)SIT_TYPE_F32) {
        uint32_t bits = soft_q16_to_f32_bits(value_q16);

        if (w->inject_mode == 1u) {
            uint32_t cur = 0u;
            if (plat_mem_read(ctx->init.plat_user, w->target_addr, 4u, &cur) != 0) {
                ++ctx->diag.wave_unmapped;
                return SITDBG_E_IO;
            }
            bits = soft_f32_add_bits(cur, bits);
        }
        if (plat_mem_write(ctx->init.plat_user, w->target_addr, 4u, bits) != 0) {
            ++ctx->diag.wave_unmapped;
            return SITDBG_E_IO;
        }
        ++ctx->diag.act_inject;
        return 0;
    }

    {
        int64_t sum_q16 = (int64_t)value_q16;
        int64_t iv;

        if (w->inject_mode == 1u) {
            int64_t cur = 0;
            if (act_read_int(ctx, w->target_addr, w->target_type,
                             w->target_width, &cur) != 0) {
                ++ctx->diag.wave_unmapped;
                return SITDBG_E_IO;
            }
            sum_q16 += cur * 65536LL;
        }
        iv = act_round_q16(sum_q16);

        if (w->target_type == (uint8_t)SIT_TYPE_BOOL) {
            iv = (iv != 0) ? 1 : 0;
        }
        if (plat_mem_write(ctx->init.plat_user, w->target_addr, w->target_width,
                           sat_i64_to_var_raw(iv, w->target_type,
                                              w->target_width)) != 0) {
            ++ctx->diag.wave_unmapped;
            return SITDBG_E_IO;
        }
        ++ctx->diag.act_inject;
    }
    return 0;
}

/* ------------------------------------------------------------------
 * SAMPLE
 * ------------------------------------------------------------------ */

int do_sample(sitdbg_ctx_t *ctx, const sitdbg_act_t *a)
{
    const sitdbg_sample_t *s;

    if (ctx == NULL || a == NULL || a->idx >= ctx->cfg.sample_cnt) {
        return SITDBG_E_PARAM;
    }
    s = &ctx->cfg.samples[a->idx];

/* ARRAY / STRUCT：仿真器在配置阶段就丢弃它们
 * （TsSampling.cpp:112-116，TS08 R1）。槽位保持 0 并计数，
 * 但不算心跳失败 —— 旧采样器也不这样做。 */
    if (s->type == (uint8_t)SIT_TYPE_ARRAY
        || s->type == (uint8_t)SIT_TYPE_STRUCT
        || s->width == 0u) {
        ++ctx->diag.sample_bad_type;
        return 0;
    }

    if (s->width <= 4u) {
        /* 单字标量：直接走 ex_write_slot，不碰 seqlock（TS19 2.10.4） */
        uint32_t word = 0u;

        if (plat_mem_read(ctx->init.plat_user, s->addr, s->width, &word) != 0) {
            word = 0u;
            ++ctx->diag.sample_unmapped;
        } else if (s->width < 4u && act_is_signed(s->type) != 0 && word != 0u) {
            const uint32_t bits = (uint32_t)s->width * 8u;
            if ((word & (1u << (bits - 1u))) != 0u) {
                word |= ~((1u << bits) - 1u);
            }
        }
        ex_write_slot(ctx, a->slot, word);
    } else {
        if (ex_write_multi(ctx, a->slot, s->addr, s->width, s->type) != 0) {
            ++ctx->diag.sample_unmapped;         /* 槽里已经是 0 */
        }
    }
    ++ctx->diag.act_sample;
    return 0;
}

/* ------------------------------------------------------------------
 * 动作链
 * ------------------------------------------------------------------ */

int run_actions(sitdbg_ctx_t *ctx, uint8_t pp_id, uint32_t k)
{
    const sitdbg_pp_entry_t *e;
    uint16_t i;
    int rc = 0;

    if (ctx == NULL || pp_id >= (uint8_t)SIT_PP_MAX) {
        return SITDBG_E_PARAM;
    }
    e = &ctx->disp.pp[pp_id];
    if (e->registered == 0u) {
        return 0;                            /* 已降级 / 从未注册 */
    }

    if ((e->duty_mask & (uint8_t)SITDBG_DUTY_WRITE) != 0u) {
        for (i = 0u; i < e->count[ACT_WRITE]; ++i) {
            const int r = do_write(ctx, &ctx->disp.write_act[e->first[ACT_WRITE] + i], k);
            if (r != 0) {
                rc = r;
            }
        }
    }
    if ((e->duty_mask & (uint8_t)SITDBG_DUTY_INJECT) != 0u) {
        for (i = 0u; i < e->count[ACT_INJECT]; ++i) {
            const int r = do_inject(ctx, &ctx->disp.inject_act[e->first[ACT_INJECT] + i], k);
            if (r != 0) {
                rc = r;
            }
        }
    }
    if ((e->duty_mask & (uint8_t)SITDBG_DUTY_SAMPLE) != 0u) {
        for (i = 0u; i < e->count[ACT_SAMPLE]; ++i) {
            const int r = do_sample(ctx, &ctx->disp.sample_act[e->first[ACT_SAMPLE] + i]);
            if (r != 0) {
                rc = r;
            }
        }
    }
    return rc;
}
