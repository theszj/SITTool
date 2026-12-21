/*
 * hook.c -- 唯一的分派实现，两个入口共用
 *           （TS19 v2.8 2.10.4，共十步；Q-29/Q-33/Q-47）
 *
 * 在异常上下文中运行：推心跳、检查 GO 门与
 * 触发条件、跑动作链、置位图。此外不做任何事：
 * 无状态机、不分配、不发包、不写日志。
 *
 * 单写者提醒（2.10.2）：
 *   cycle_done / cycle_counter : 仅入口钩子和退出钩子
 *   hit_bitmap                 : 入口清零，动作点置位
 *   hook_err                   : 钩子，只计数
 *   flags                      : 此处绝不触碰（由任务持有，Q-47）
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "sitdbg.h"
#include "sitdbg_cfg.h"
#include "sitdbg_ctx.h"
#include "sitdbg_exchange.h"
#include "platform.h"

/* ------------------------------------------------------------------
 * PC -> pp_id（不超过 16 项，线性查找，几纳秒）
 * ------------------------------------------------------------------ */

int pp_from_pc(const sitdbg_ctx_t *ctx, uint32_t pc)
{
    uint16_t i;

    if (ctx == NULL) {
        return -1;
    }
    for (i = 0u; i < ctx->cfg.point_cnt; ++i) {
        const sitdbg_pp_t *p = &ctx->cfg.points[i];

        if (p->enable != 0u && p->addr == pc) {
            return (int)p->pp_id;
        }
    }
    return -1;
}

/* ------------------------------------------------------------------
 * 触发条件（冻结的宏，Q-46）
 * ------------------------------------------------------------------ */

static int on_trigger(const sitdbg_ctx_t *ctx, uint8_t pp, uint32_t k)
{
    uint16_t i;

    for (i = 0u; i < ctx->cfg.point_cnt; ++i) {
        if (ctx->cfg.points[i].pp_id == pp) {
            return SIT_DBG_TRIGGER_HIT(k, ctx->cfg.points[i].trigger_cycle);
        }
    }
    return 0;
}

/* ------------------------------------------------------------------
 * 十个步骤
 * ------------------------------------------------------------------ */

static void hook_dispatch(sitdbg_ctx_t *ctx, uint8_t pp)
{
    uint32_t k;

    plat_hook_trace_enter(ctx->init.plat_user);
    if (pp >= (uint8_t)SIT_PP_MAX) {
        ++ctx->r1.hook_err;                  /* 只计数，绝不碰 flags */
        plat_hook_trace_exit(ctx->init.plat_user);
        return;
    }

/* 入口心跳：关门 -> 屏障 -> 清位图 -> 推进计数器。
 * 顺序固定（Q-33）；换任何别的顺序，任务都可能看到新
 * 计数器却还带着上一周期的完成标志。 */
    if (pp == ctx->r1.entry_pp) {
        SITDBG_WR(ctx->r1.cycle_done, 0u);
        plat_dmb();
        ctx->r1.hit_bitmap = 0u;
        SITDBG_WR(ctx->r1.cycle_counter, (uint32_t)(ctx->r1.cycle_counter + 1u));
    }
    k = SITDBG_RD(ctx->r1.cycle_counter);

    /* GO 门：尚未放行 -> 心跳照常推进，动作不执行 */
    if (SITDBG_RD(ctx->r1.go_released) == 0u) {
        ++ctx->diag.blocked_hits;
        goto tail;
    }

    if (on_trigger(ctx, pp, k) == 0) {
        goto tail;
    }

    if (run_actions(ctx, pp, k) != 0) {
        goto tail;                           /* 任一步失败：不置位图对应位 */
    }

    ctx->r1.hit_bitmap = (uint16_t)(ctx->r1.hit_bitmap | (uint16_t)(1u << pp));
    ++ctx->diag.hook_calls[pp];

tail:
    if (pp == ctx->r1.exit_pp) {
        plat_dmb();
        SITDBG_WR(ctx->r1.cycle_done, 1u);
    }
    plat_hook_trace_exit(ctx->init.plat_user);
}

/* ------------------------------------------------------------------
 * 入口
 * ------------------------------------------------------------------ */

void sitdbg_hook_entry_pc(sitdbg_ctx_t *ctx, uint8_t pp_id)
{
    if (ctx == NULL) {
        return;
    }
    hook_dispatch(ctx, pp_id);
}

void sitdbg_hook_entry_exc(sitdbg_ctx_t *ctx, void *frame)
{
    uint32_t pc;
    int pp;

    if (ctx == NULL) {
        return;
    }
    pc = plat_exc_get_pc(frame);
    pp = pp_from_pc(ctx, pc);

    if (pp < 0) {
/* 未知命中：既不能跳过该指令（会悄悄改变
 * 飞行行为），也不能原地返回（会无穷重入）。
 * 关闭所有通道，锁存 FAULT，不推进 PC（Q-29）。 */
        ++ctx->r1.hook_err;
        ctx->diag.state = (uint8_t)SITDBG_ST_FAULT;
        plat_hook_disable_all(ctx->init.plat_user);
        plat_isb();
        plat_fault_latch(ctx->init.plat_user, SITDBG_FAULT_UNKNOWN_HIT);
        return;
    }

    hook_dispatch(ctx, (uint8_t)pp);
    {
        const int8_t ch = ctx->disp.ch_of_pp[pp];
        if (ch >= 0) {
            plat_hook_advance_beyond_bp(ctx->init.plat_user, frame, (uint8_t)ch);
        }
    }
}
