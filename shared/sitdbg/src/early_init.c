/*
 * early_init.c -- 上电主链、三步骤注册、统一使能
 *                 （TS19 v2.8 2.2 / 2.5 / 2.7，Q-32 Q-38）
 *
 * 共七步，顺序不可协商（Q-38）：
 *   1 读 NVM A/B、校验、解析      2 清 R0..R5 + diag
 *   3 注册（三步）+ 绑定入口 / 出口
 *   4 建分发表 + 组表（+ 波形常量，19a-2）
 *   5 初始放行（auto && autoGoCycle == 0）
 *   6 pre_segment(1)              -- TODO 19a-2
 *   7 dmb -> install -> enable all -> isb
 *
 * 为什么全部在这里做而不在调试任务里：控制律
 * 任务优先级更高，一旦某个通道被使能，它立刻就会命中 PP0..PP4。
 * 若分发表还没建好，钩子
 * 会读到一张全零的表（Q-32）。
 *
 * 19a-1 范围：主链与注册是真实实现；第 6 步和真正的
 * 钩子入口尚不存在（19a-2）。它们在下面标为 TODO 并
 * 在步骤记录中如实上报 —— 没有任何东西假装能用。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "sitdbg.h"
#include "sitdbg_ctx.h"
#include "sitdbg_nvm.h"
#include "sitdbg_wave.h"
#include "platform.h"

#include <string.h>

/* 异常入口跳板：plat_hook_install 要求 (void*, void*)，
 * 而内核入口接收带类型的 ctx。 */
static void early_hook_trampoline(void *c, void *frame)
{
    sitdbg_hook_entry_exc((sitdbg_ctx_t *)c, frame);
}

/* ------------------------------------------------------------------
 * 辅助函数
 * ------------------------------------------------------------------ */

static int early_local_addr(const sitdbg_ctx_t *ctx, uint8_t pp_id,
                            uint32_t *addr_out)
{
    uint8_t i;

    for (i = 0u; i < ctx->init.local_point_cnt; ++i) {
        if (ctx->init.local_points[i].pp_id == pp_id) {
            *addr_out = ctx->init.local_points[i].addr;
            return 1;
        }
    }
    return 0;
}

/* 已注册集合中的最小 / 最大 pp_id；没有注册时为 0xFF。 */
static void early_bind_entry_exit(sitdbg_ctx_t *ctx)
{
    uint8_t pp;
    uint8_t first = 0xFFu;
    uint8_t last = 0xFFu;

    for (pp = 0u; pp < (uint8_t)SIT_PP_MAX; ++pp) {
        if (ctx->disp.pp[pp].registered != 0u) {
            if (first == 0xFFu) {
                first = pp;
            }
            last = pp;
        }
    }
    ctx->disp.entry_pp = first;
    ctx->disp.exit_pp = last;
    ctx->r1.entry_pp = first;
    ctx->r1.exit_pp = last;
}

/* 在下一个空闲通道上注册一个点。
 * 成功返回 0；1 = 无本地锚点；2 = 地址不匹配；
 * 3 = 调试寄存器写 / 回读失败。 */
static int early_register_one(sitdbg_ctx_t *ctx, uint8_t pp, uint8_t ch)
{
    uint32_t local = 0u;
    uint32_t back = 0u;

    if (early_local_addr(ctx, pp, &local) == 0) {
        return 1;
    }
    if (plat_dbgreg_set_addr(ctx->init.plat_user, ch, local) != 0) {
        return 3;
    }
    if (plat_dbgreg_readback(ctx->init.plat_user, ch, &back) != 0 || back != local) {
        return 3;
    }
    return 0;
}

static uint32_t early_point_addr(const sitdbg_ctx_t *ctx, uint8_t pp)
{
    uint16_t i;

    for (i = 0u; i < ctx->cfg.point_cnt; ++i) {
        if (ctx->cfg.points[i].pp_id == pp) {
            return ctx->cfg.points[i].addr;
        }
    }
    return 0u;
}

static uint8_t early_point_prio(const sitdbg_ctx_t *ctx, uint8_t pp)
{
    uint16_t i;

    for (i = 0u; i < ctx->cfg.point_cnt; ++i) {
        if (ctx->cfg.points[i].pp_id == pp) {
            return ctx->cfg.points[i].prio;
        }
    }
    return 0u;
}

/* ------------------------------------------------------------------
 * 第 2b 步：预映射所有配置地址区间（2.3 plat_mem_premap_range）。
 * PC 适配层在此分配页，钩子路径就不用再分配；
 * 目标机上这是空操作。未映射地址依然可用（读回 0 /
 * 写入失败）且会被计数，这里只是快路径。
 * ------------------------------------------------------------------ */
static void early_premap_all(sitdbg_ctx_t *ctx)
{
    uint16_t i;

    for (i = 0u; i < ctx->cfg.sample_cnt; ++i) {
        (void)plat_mem_premap_range(ctx->init.plat_user, ctx->cfg.samples[i].addr,
                                    (uint32_t)ctx->cfg.samples[i].width);
    }
    for (i = 0u; i < ctx->cfg.write_cnt; ++i) {
        (void)plat_mem_premap_range(ctx->init.plat_user, ctx->cfg.writes[i].addr,
                                    (uint32_t)ctx->cfg.writes[i].width);
    }
    for (i = 0u; i < ctx->cfg.wave_cnt; ++i) {
        (void)plat_mem_premap_range(ctx->init.plat_user, ctx->cfg.waves[i].target_addr,
                                    (uint32_t)ctx->cfg.waves[i].target_width);
    }
}

/* ------------------------------------------------------------------
 * 第 3 步：三步骤注册（2.7 规则 1，ADR-5）
 *   1) 意图心跳 = 使能集合中的最小 / 最大 pp_id
 *   2) 先注册意图入口、意图出口，再按 prio 降序注册其余
 *      （prio 相同 -> pp_id 升序）
 *   3) 全部尝试结束后，在“实际注册成功”的集合上绑定入口 / 出口
 * ------------------------------------------------------------------ */
static int early_reg_breakpoints(sitdbg_ctx_t *ctx)
{
    uint8_t  order[SIT_PP_MAX];
    uint8_t  cnt = 0u;
    uint8_t  intent_first = 0xFFu;
    uint8_t  intent_last = 0xFFu;
    uint8_t  limit;
    uint8_t  used = 0u;
    uint8_t  i;
    uint8_t  pp;
    uint16_t k;

    for (pp = 0u; pp < (uint8_t)SIT_PP_MAX; ++pp) {
        ctx->disp.pp[pp].registered = 0u;
        ctx->disp.ch_of_pp[pp] = -1;
    }
    ctx->disp.registered_mask = 0u;
    ctx->disp.unreg_mask = 0u;

    /* 意图心跳取自使能集合（不是已注册集合） */
    for (i = 0u; i < ctx->cfg.point_cnt; ++i) {
        const sitdbg_pp_t *p = &ctx->cfg.points[i];

        if (p->enable == 0u) {
            continue;
        }
        if (intent_first == 0xFFu || p->pp_id < intent_first) {
            intent_first = p->pp_id;
        }
        if (intent_last == 0xFFu || p->pp_id > intent_last) {
            intent_last = p->pp_id;
        }
    }

    if (intent_first == 0xFFu) {
        early_bind_entry_exit(ctx);
        return SITDBG_OK;                  /* nothing enabled */
    }

    /* 顺序：意图入口、意图出口，再按 prio 降序 / pp_id 升序 */
    order[cnt++] = intent_first;
    if (intent_last != intent_first) {
        order[cnt++] = intent_last;
    }
    for (i = 0u; i < ctx->cfg.point_cnt; ++i) {
        const sitdbg_pp_t *p = &ctx->cfg.points[i];
        uint8_t pos;

        if (p->enable == 0u || p->pp_id == intent_first || p->pp_id == intent_last) {
            continue;
        }
        /* 插入排序到尾部 */
        pos = cnt;
        while (pos > 0u) {
            const uint8_t prev = order[pos - 1u];
            const uint8_t pp_prev = early_point_prio(ctx, prev);
            const uint8_t pp_cur = p->prio;
            int before;

            if (pos - 1u < 2u) {
                before = 0;                /* 绝不挤掉两个意图槽位 */
            } else if (pp_prev != pp_cur) {
                before = (pp_cur > pp_prev) ? 1 : 0;
            } else {
                before = (p->pp_id < prev) ? 1 : 0;
            }
            if (before == 0) {
                break;
            }
            order[pos] = prev;
            --pos;
        }
        order[pos] = p->pp_id;
        ++cnt;
    }

    limit = (ctx->init.bp_limit != 0u)
          ? ctx->init.bp_limit
          : plat_dbgreg_count(ctx->init.plat_user);
    if (limit > (uint8_t)SIT_PP_MAX) {
        limit = (uint8_t)SIT_PP_MAX;
    }

    for (i = 0u; i < cnt; ++i) {
        const uint8_t p = order[i];
        uint32_t cfg_addr = early_point_addr(ctx, p);
        uint32_t local = 0u;
        int rc;

        if (early_local_addr(ctx, p, &local) == 0) {
            ++ctx->diag.point_unreg;       /* 不在本地锚点表中 */
            continue;
        }
        if (local != cfg_addr) {
            ++ctx->diag.addr_mismatch;
            ++ctx->diag.point_unreg;
            continue;
        }
        if (used >= limit) {
            ++ctx->diag.point_unreg;
            continue;
        }
        rc = early_register_one(ctx, p, used);
        if (rc != 0) {
            ++ctx->diag.dbgreg_fail;
            ++ctx->diag.point_unreg;
            continue;
        }
        ctx->disp.pp[p].registered = 1u;
        ctx->disp.ch_of_pp[p] = (int8_t)used;
        ctx->disp.registered_mask =
            (uint16_t)(ctx->disp.registered_mask | (uint16_t)(1u << p));
        ++used;
        ++ctx->diag.point_reg;
    }

    /* 未注册掩码：已使能但注册失败（上报 + 降级） */
    for (k = 0u; k < ctx->cfg.point_cnt; ++k) {
        const sitdbg_pp_t *p = &ctx->cfg.points[k];

        if (p->enable != 0u && ctx->disp.pp[p->pp_id].registered == 0u) {
            ctx->disp.unreg_mask =
                (uint16_t)(ctx->disp.unreg_mask | (uint16_t)(1u << p->pp_id));
        }
    }

    early_bind_entry_exit(ctx);
    return SITDBG_OK;
}

/* ------------------------------------------------------------------
 * 第 7 步：使能所有已注册通道，回读地址验证；若退点则重建分发表与期望掩码
 * ------------------------------------------------------------------ */
static int early_enable_all(sitdbg_ctx_t *ctx)
{
    uint8_t pp;
    int dropped = 0;

    for (pp = 0u; pp < (uint8_t)SIT_PP_MAX; ++pp) {
        const int8_t ch = ctx->disp.ch_of_pp[pp];
        const uint32_t expect = early_point_addr(ctx, pp);
        uint32_t back = 0u;

        if (ch < 0) {
            continue;
        }
        if (plat_dbgreg_enable(ctx->init.plat_user, (uint8_t)ch) != 0
            || plat_dbgreg_readback(ctx->init.plat_user, (uint8_t)ch, &back) != 0
            || back != expect) {
            /* 降级：记入 unregMask，绝不留半使能的点 */
            ++ctx->diag.dbgreg_fail;
            if (ctx->diag.point_reg > 0u) {
                --ctx->diag.point_reg;
            }
            ++ctx->diag.point_unreg;
            ctx->disp.pp[pp].registered = 0u;
            ctx->disp.ch_of_pp[pp] = -1;
            ctx->disp.registered_mask =
                (uint16_t)(ctx->disp.registered_mask & (uint16_t)~(uint16_t)(1u << pp));
            ctx->disp.unreg_mask =
                (uint16_t)(ctx->disp.unreg_mask | (uint16_t)(1u << pp));
            ++dropped;
        }
    }
    if (dropped != 0) {
        early_bind_entry_exit(ctx);
        (void)cfg_build_dispatch_table(ctx);
        ctx->r1.expected_mask = calc_expected_mask(ctx, 1u);
    }
    return dropped;
}

/* ------------------------------------------------------------------
 * 对外入口
 * ------------------------------------------------------------------ */

int sitdbg_early_init(sitdbg_ctx_t *ctx, const sitdbg_init_cfg_t *init_cfg)
{
    uint32_t boot = 0u;
    int loaded = 0;

    if (ctx == NULL || init_cfg == NULL) {
        return SITDBG_E_PARAM;
    }

    memset(ctx, 0, sizeof(*ctx));
    ctx->init = *init_cfg;

    /* ---------- 1) GSE 总门检查 + NVM A/B -> 解析 ---------- */
    (void)plat_nvm_inc_boot_seq(ctx->init.plat_user, &boot);
    ctx->diag.boot_seq = boot;
    if (plat_di_gse(ctx->init.plat_user) == 0) {
        /* U3：GSE=低硬件总门旁路 -> 跳过读 NVM、不写调试寄存器、不装钩子，进正常 SAFE_MODE */
        ex_init_area(ctx);
        ctx->diag.boot_seq = boot;
        {
            uint8_t lim = (ctx->init.bp_limit != 0u)
                        ? ctx->init.bp_limit
                        : plat_dbgreg_count(ctx->init.plat_user);
            if (lim > (uint8_t)SIT_PP_MAX) {
                lim = (uint8_t)SIT_PP_MAX;
            }
            ctx->diag.bp_limit_eff = lim;
        }
        ctx->cfg.loaded = 0u;
        ctx->cfg.valid = 0u;
        ctx->diag.state = (uint8_t)SITDBG_ST_SAFE_MODE;
        trace_log_throttled(ctx, 1u, "sitdbg: GSE low -> bypass debug (SAFE_MODE)");
        return SITDBG_E_NOCFG;
    }
    loaded = (nvm_load_best(ctx) == SITDBG_OK) ? 1 : 0;

    /* ---------- 2) 清 R0..R5 + diag ---------- */
    {
        const uint32_t cfg_err = ctx->diag.cfg_err_code;
        const uint8_t  pick = ctx->diag.nvm_pick;
        const uint32_t nvm_gen = ctx->diag.nvm_gen;

        ex_init_area(ctx);
        ctx->diag.boot_seq = boot;
        ctx->diag.cfg_err_code = cfg_err;
        ctx->diag.nvm_pick = pick;
        ctx->diag.nvm_gen = nvm_gen;
        ctx->diag.nvm_gen_todo = 0u;
        {
            uint8_t lim = (ctx->init.bp_limit != 0u)
                        ? ctx->init.bp_limit
                        : plat_dbgreg_count(ctx->init.plat_user);
            if (lim > (uint8_t)SIT_PP_MAX) {
                lim = (uint8_t)SIT_PP_MAX;
            }
            ctx->diag.bp_limit_eff = lim;
        }
    }

    if (loaded == 0) {
        /* SAFE_MODE：不写调试寄存器，不使能任何通道（2.6.2） */
        ctx->cfg.loaded = 0u;
        ctx->cfg.valid = 0u;
        ctx->diag.state = (uint8_t)SITDBG_ST_SAFE_MODE;
        ++ctx->diag.cfg_reject;
        return SITDBG_E_NOCFG;
    }

    if (ctx->cfg.point_cnt == 0u && ctx->cfg.sample_cnt == 0u
        && ctx->cfg.write_cnt == 0u && ctx->cfg.wave_cnt == 0u) {
        /* U3：上位机下发的主动空配置 -> 恢复正常态（0 断点、不写调试寄存器、不装钩子，
         * 保留 cfg.seq / nvm_pick / nvm_gen 以供 0x14 确认且随时接收下一轮 0x12） */
        ctx->cfg.loaded = 0u;
        ctx->cfg.valid = 0u;
        ctx->diag.state = (uint8_t)SITDBG_ST_SAFE_MODE;
        trace_log_throttled(ctx, 2u, "sitdbg: empty config -> normal SAFE_MODE (0 bp)");
        return SITDBG_OK;
    }

    /* ---------- 3) 三步骤注册 ---------- */
    early_premap_all(ctx);
    (void)early_reg_breakpoints(ctx);

    /* ---------- 4) 分发表 + 组表 + 波形常量 ---------- */
    (void)cfg_build_dispatch_table(ctx);
    (void)cfg_build_group_table(ctx);
    wave_init_slots(ctx);

    /* ---------- 5) 初始放行 ---------- */
    if (ctx->cfg.go_mode == 1u) {
        /* TS19 2.6.1：上位机正常流程不下发 0x01，manual 模式必须显式告警 */
        trace_log_throttled(ctx, 0u, "sitdbg: go_mode=manual requires 0x01 GO");
    } else if (ctx->cfg.go_mode == 0u && ctx->cfg.auto_go_cycle == 0u
               && plat_di_gse(ctx->init.plat_user) != 0) {
        ctx->r1.go_released = 1u;
    }

    /* ---------- 6) 首拍预装载 ---------- */
/* 必须在注册和放行之后、通道使能之前运行：
 * 否则首个心跳会把 R3.target 写成 0（Q-38/Q-48）。 */
    pre_segment(ctx, 1u, (ctx->r1.go_released != 0u) ? 1 : 0);

    /* ---------- 7) dmb -> install -> 全部使能 -> isb ---------- */
    plat_dmb();
    if (plat_hook_install(ctx->init.plat_user, early_hook_trampoline, (void *)ctx) != 0) {
        uint8_t pp;

        plat_hook_disable_all(ctx->init.plat_user);
        plat_isb();
        for (pp = 0u; pp < (uint8_t)SIT_PP_MAX; ++pp) {
            if (ctx->disp.pp[pp].registered != 0u) {
                ctx->disp.pp[pp].registered = 0u;
                ctx->disp.ch_of_pp[pp] = -1;
                ctx->disp.unreg_mask =
                    (uint16_t)(ctx->disp.unreg_mask | (uint16_t)(1u << pp));
                ++ctx->diag.point_unreg;
            }
        }
        ctx->disp.registered_mask = 0u;
        ctx->diag.point_reg = 0u;
        ++ctx->diag.dbgreg_fail;
        early_bind_entry_exit(ctx);
        (void)cfg_build_dispatch_table(ctx);
        ctx->r1.expected_mask = 0u;
        ctx->r1.go_released = 0u;
        ctx->diag.state = (uint8_t)SITDBG_ST_FAULT;
        return SITDBG_E_IO;
    }
    if (early_enable_all(ctx) != 0) {
        plat_dmb();
    }
    plat_isb();

    ctx->diag.state = (ctx->r1.go_released != 0u)
                    ? (uint8_t)SITDBG_ST_RUN
                    : (uint8_t)SITDBG_ST_WAIT_GO;
    return SITDBG_OK;
}
