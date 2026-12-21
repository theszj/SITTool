/*
 * pre_post.c -- pre_segment / post_segment / 期望掩码
 *               （TS19 v2.8 2.2，2.10.3，2.10.5，Q-39/Q-48）
 *
 * pre_segment(k+1, next_go) 在调试任务中运行，位于 post(k) 之后、
 * 第 k+1 周期控制律之前。它是唯一负责以下事情的地方：
 *   - 装载 R3 目标值并抓取影子值（这样恢复的是
 *     窗口之前的值，而不是注入后的值）；
 *   - 装载 R4 波形参数（递推本身在钩子里，
 *     P-02 / Q-05）；
 *   - 结束写入窗口：恢复在这里做，不在钩子里，因此
 *     漏掉 PP2 也绝不会让变量卡在目标值上
 *     （旧仿真器同样在 prepare() 里恢复，
 *     TsWriteback.cpp:133-142）。
 *
 * post_segment(k) 比较 hit_bitmap 与 expected_mask，轮转帧组
 * 并把该组从 R2 拷出。打包 / 发送属于 tx.c
 * （19a-3），所以本函数只产生镜像。
 *
 * calc_expected_mask 是 static：两个调用方都在本文件内。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "sitdbg.h"
#include "sitdbg_cfg.h"
#include "sitdbg_ctx.h"
#include "sitdbg_exchange.h"
#include "sitdbg_wave.h"
#include "platform.h"

/* ------------------------------------------------------------------
 * 辅助函数
 * ------------------------------------------------------------------ */

static uint32_t pp_trigger_cycle(const sitdbg_ctx_t *ctx, uint8_t pp_id)
{
    uint16_t i;

    for (i = 0u; i < ctx->cfg.point_cnt; ++i) {
        if (ctx->cfg.points[i].pp_id == pp_id) {
            return ctx->cfg.points[i].trigger_cycle;
        }
    }
    return 0u;
}

/* 按冻结公式，在第 k 周期应当命中的点（Q-46）。 */
uint16_t calc_expected_mask(const sitdbg_ctx_t *ctx, uint32_t k)
{
    uint16_t mask = 0u;
    uint8_t pp;

    for (pp = 0u; pp < (uint8_t)SIT_PP_MAX; ++pp) {
        if (ctx->disp.pp[pp].registered == 0u) {
            continue;
        }
        if (SIT_DBG_TRIGGER_HIT(k, pp_trigger_cycle(ctx, pp)) != 0) {
            mask = (uint16_t)(mask | (uint16_t)(1u << pp));
        }
    }
    return mask;
}

/* ------------------------------------------------------------------
 * pre 段
 * ------------------------------------------------------------------ */

void pre_segment(sitdbg_ctx_t *ctx, uint32_t k, int next_go)
{
    uint16_t i;

    if (ctx == NULL) {
        return;
    }

/* 即使 GO 门关闭也需要这个掩码：状态帧和
 * “哪些点本应命中”的比较都要用它。 */
    ctx->r1.expected_mask = calc_expected_mask(ctx, k);
    ctx->task.expected_cycle = k;

    if (next_go != 0) {
        for (i = 0u; i < ctx->cfg.write_cnt; ++i) {
            const sitdbg_write_t *w = &ctx->cfg.writes[i];
            write_slot_t *s;

            if (w->slot >= (uint16_t)SIT_R3_CAP) {
                continue;
            }
            s = &ctx->r3[w->slot];

            if (s->state == (uint8_t)WR_IDLE) {
                if (k >= w->start_cycle && k <= w->end_cycle) {
                    uint32_t raw = 0u;
                    if (plat_mem_read(ctx->init.plat_user, w->addr, w->width, &raw) != 0) {
                        ++ctx->diag.write_unmapped;
                        raw = 0u;
                    }
                    s->shadow = raw;
                    s->target = w->target;
                    s->state = (uint8_t)WR_ACTIVE;
                }
            } else if (s->state == (uint8_t)WR_ACTIVE) {
                if (k > w->end_cycle) {
                    /* 窗口结束：写回原值，进入终态 */
                    if (plat_mem_write(ctx->init.plat_user, w->addr, w->width,
                                       s->shadow) != 0) {
                        ++ctx->diag.write_unmapped;
                    }
                    s->state = (uint8_t)WR_DONE;
                }
            }
        }

        for (i = 0u; i < ctx->cfg.wave_cnt; ++i) {
            const sitdbg_wave_t *w = &ctx->cfg.waves[i];
            wave_slot_t *s;

            if (w->slot >= (uint16_t)SIT_R4_CAP) {
                continue;
            }
            s = &ctx->r4[w->slot];
            if (s->inited == (uint8_t)SITDBG_WAVE_ST_IDLE
                && k >= w->start_cycle && k <= w->end_cycle) {
                wave_slot_prepare(ctx, w, s);
                plat_dmb();
                s->inited = (uint8_t)SITDBG_WAVE_ST_ARMED;
            }
        }
    }

/* Q-45：这是唯一能观察到“模拟迟到的 pre”的地方。
 * 延时放在 R3/R4 装载之后、迟到检查之前，
 * 因此这里忙等会让控制律跑过 k，下面的检查
 * 随后就会把 pre_err 计上。测试槽（plat_user == NULL）是空操作，
 * 这也是 19a 测试不受这一行影响的原因。 */
    plat_test_pre_delay(ctx->init.plat_user);

/* Q-12：若控制律已经越过本周期，说明 pre 迟到了。
 * 这里只动计数器；flags 由任务派生。 */
    if (SITDBG_RD(ctx->r1.cycle_counter) >= k) {
        ++ctx->r1.pre_err;
    }

    ++ctx->diag.pre_calls;
}

/* ------------------------------------------------------------------
 * post 段
 * ------------------------------------------------------------------ */

int post_segment(sitdbg_ctx_t *ctx, uint32_t k)
{
    uint16_t expected;
    uint16_t hit;
    uint8_t  fflags = 0u;
    int incomplete;

    if (ctx == NULL) {
        return SITDBG_E_PARAM;
    }

    expected = SITDBG_RD(ctx->r1.expected_mask);
    if (k != ctx->task.expected_cycle) {
/* Q-39：迟到唤醒意味着 expected_mask 属于另一个周期；
 * 应针对“本”周期重算，而不是误报 INCOMPLETE。 */
        expected = calc_expected_mask(ctx, k);
        SITDBG_WR(ctx->r1.expected_mask, expected);
    }
    hit = SITDBG_RD(ctx->r1.hit_bitmap);

    SITDBG_WR(ctx->r1.last_post_cycle, k);

/* 组轮转 + 通过 seqlock 读出本组 R2 槽位（Q-26）：
 * 先读进任务栈缓冲，成功后再写入 group_mirror，
 * 避免撞上多字写窗口时污染旧镜像。 */
    if (ctx->disp.group_cnt > 0u) {
        const uint16_t g = (uint16_t)(ctx->task.pkt_seq % ctx->disp.group_cnt);
        const sitdbg_group_range_t *gr = &ctx->disp.groups[g];
        uint32_t tmp[SIT_GROUP_WORDS_MAX];
        uint16_t i;

        ctx->task.frame_group = g;
        if (gr->count > 0u && gr->count <= (uint16_t)SIT_GROUP_WORDS_MAX) {
            if (ex_read_multi(ctx, gr->first_slot, gr->count, tmp) == 0) {
                for (i = 0u; i < gr->count; ++i) {
                    ctx->task.group_mirror[g][i] = tmp[i];
                }
                ctx->task.group_mirror_valid[g] = 1u;
            } else {
                ++ctx->diag.seqlock_drop;
                fflags = (uint8_t)(fflags | (uint8_t)SIT_TXF_SEQLOCK_DROP);
            }
        }
    }

    incomplete = ((hit & expected) != expected) ? 1 : 0;

/* 处理的必须仍是那个心跳：计数器为 k 且完成标志已置。
 * 若控制律已经推进，数据可能是半新半旧的（Q-02/Q-33）。 */
    if (SITDBG_RD(ctx->r1.cycle_done) == 0u
        || SITDBG_RD(ctx->r1.cycle_counter) != k) {
        incomplete = 1;
    }

    if (incomplete != 0) {
        fflags = (uint8_t)(fflags | (uint8_t)SIT_TXF_INCOMPLETE);
        ++ctx->diag.incomplete;
    }
    ctx->task.frame_flags = fflags;

    ++ctx->diag.post_calls;
    return incomplete;
}
