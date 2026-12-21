/*
 * task.c -- 调试任务：非阻塞单步、心跳、GO、降级
 *           （TS19 v2.9 2.10.3；Q-32/Q-35/Q-39/Q-40/Q-48/Q-49）
 *
 * sitdbg_task_poll() 是纯粹的非阻塞单步：绝不等候、绝不
 * 重试、绝不补跑旧周期。等待放在 task_main 里，因此
 * 19a 单元测试可以一次驱动一步，同一段代码路径也能在
 * 上位机的同线程模式（19b）下运行。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "sitdbg.h"
#include "sitdbg_ctx.h"
#include "sitdbg_proto.h"
#include "platform.h"

#define SITDBG_MAX_FRAMES_PER_TURN  8u
#define SITDBG_STATUS_PERIOD_US     1000000u
#define SITDBG_MISS_LIMIT           8u

/* ------------------------------------------------------------------
 * 辅助函数
 * ------------------------------------------------------------------ */

/* Q-47：r1.flags 由调试任务独占，按单写者计数派生后整字写（不做 |=）。 */
static void task_sync_r1_flags(sitdbg_ctx_t *ctx)
{
    uint16_t f = 0u;

    if (ctx->cfg.loaded == 0u) {
        f = (uint16_t)(f | (uint16_t)SIT_DBG_FLAG_SAFE_MODE);
    } else {
        f = (uint16_t)(f | (uint16_t)SIT_DBG_FLAG_CONFIG_VALID);
        if (ctx->disp.unreg_mask != 0u) {
            f = (uint16_t)(f | (uint16_t)SIT_DBG_FLAG_DEGRADED);
        }
        if (SITDBG_RD(ctx->r1.go_released) != 0u) {
            f = (uint16_t)(f | (uint16_t)SIT_DBG_FLAG_GO_ACTIVE);
        }
    }
    if (ctx->diag.cfg_err_code != 0u) {
        f = (uint16_t)(f | (uint16_t)SIT_DBG_FLAG_NVM_ERR);
    }
    if (SITDBG_RD(ctx->r1.pre_err) != 0u) {
        f = (uint16_t)(f | (uint16_t)SITDBG_FLAG_PRE_ERR);
    }
    if (SITDBG_RD(ctx->r1.hook_err) != 0u) {
        f = (uint16_t)(f | (uint16_t)SITDBG_FLAG_HOOK_ERR);
    }
    if (ctx->diag.tx_drop != 0u) {
        f = (uint16_t)(f | (uint16_t)SITDBG_FLAG_TX_DROP);
    }
    SITDBG_WR(ctx->r1.flags, f);
}

static void task_send_status(sitdbg_ctx_t *ctx)
{
    uint8_t payload[SIT_DBG_STATUS_LEN];
    uint32_t n = status_build_payload(ctx, payload, (uint32_t)sizeof(payload));
    uint32_t len;

    if (n == 0u) {
        return;
    }
    len = proto_encode_reply_frame(ctx->txbuf, (uint32_t)sizeof(ctx->txbuf),
                                   (uint16_t)SIT_CMD_DEBUG_STATUS,
                                   ctx->init.cpu_id, payload, n);
    if (len != 0u) {
        (void)tx_send_raw(ctx, ctx->txbuf, len);
    }
}

/* 0 = 无新心跳，1 = 有新心跳，2 = 有新心跳且至少跳过一个，
 * -1 = 心跳预算超时。绝不等候（Q-49）。 */
static int check_beat(sitdbg_ctx_t *ctx, uint32_t *k_out)
{
    uint32_t c;
    uint32_t now;

    c = SITDBG_RD(ctx->r1.cycle_counter);
    plat_dmb();
    if (SITDBG_RD(ctx->r1.cycle_done) != 0u && c != ctx->task.self_cycle) {
        if (SITDBG_RD(ctx->r1.cycle_counter) == c) {      /* 未被翻转 */
            *k_out = c;
            ctx->task.last_beat_us = plat_time_us(ctx->init.plat_user);
            return (c > ctx->task.self_cycle + 1u) ? 2 : 1;
        }
        return 0;
    }

    now = plat_time_us(ctx->init.plat_user);
    if ((uint32_t)(now - ctx->task.last_beat_us) >=
        (uint32_t)ctx->init.wait_budget_ms * 1000u) {
        ctx->task.last_beat_us = now;                     /* 避免重复刷屏 */
        return -1;
    }
    return 0;
}

/* 只计算，绝不写 go_released（Q-48）。 */
static int go_should_release(sitdbg_ctx_t *ctx, uint32_t k)
{
    if (ctx->cfg.go_mode != 0u) {
        return 0;                                        /* manual: 0x01 only */
    }
    if (k < ctx->cfg.auto_go_cycle) {
        return 0;
    }
    return plat_di_gse(ctx->init.plat_user);
}

/* ------------------------------------------------------------------
 * task 对外 API
 * ------------------------------------------------------------------ */

void sitdbg_task_init(sitdbg_ctx_t *ctx)
{
    if (ctx == NULL) {
        return;
    }
/* 只清任务自己的局部量：R1 / disp / expected_cycle 属于
 * early_init，必须存活（Q-51）。这里不做 memset。 */
    ctx->task.pkt_seq = 0u;
    ctx->task.frame_group = 0u;
    ctx->task.last_beat_us = plat_time_us(ctx->init.plat_user);
    ctx->task.last_status_us = ctx->task.last_beat_us;
}

void sitdbg_task_request_stop(sitdbg_ctx_t *ctx)
{
    if (ctx != NULL) {
        ctx->stop_req = 1u;
    }
}

void sitdbg_task_main(sitdbg_ctx_t *ctx)
{
    if (ctx == NULL) {
        return;
    }
    sitdbg_task_init(ctx);
    while (ctx->stop_req == 0u) {
        if (sitdbg_task_poll(ctx) == 0) {
            plat_wait_short(ctx->init.plat_user, ctx->init.spin_ms);
        }
    }
}

void degrade_on_missed(sitdbg_ctx_t *ctx)
{
    if (ctx != NULL) {
        ++ctx->r1.missed_cycles;                         /* Q-35：只计数 */
    }
}

/* 每个点的连续漏心跳计数；连续 8 次就把该点从
 * 活动集合中移除（单向，下次上电前不恢复）。 */
void update_miss_and_degrade(sitdbg_ctx_t *ctx, uint16_t hit, uint16_t expected)
{
    uint8_t pp;

    if (ctx == NULL) {
        return;
    }
    for (pp = 0u; pp < (uint8_t)SIT_PP_MAX; ++pp) {
        const uint16_t bit = (uint16_t)(1u << pp);

        if ((expected & bit) == 0u) {
            continue;
        }
        if ((hit & bit) != 0u) {
            ctx->task.miss_cnt[pp] = 0u;
            continue;
        }
        if (ctx->task.miss_cnt[pp] < 0xFFu) {
            ++ctx->task.miss_cnt[pp];
        }
        if (ctx->task.miss_cnt[pp] == (uint8_t)SITDBG_MISS_LIMIT) {
            ctx->disp.pp[pp].registered = 0u;
            ctx->disp.registered_mask =
                (uint16_t)(ctx->disp.registered_mask & (uint16_t)~bit);
            ctx->disp.unreg_mask = (uint16_t)(ctx->disp.unreg_mask | bit);
            ++ctx->diag.point_unreg;
        }
    }
}

void status_periodic_tick(sitdbg_ctx_t *ctx)
{
    uint32_t now;

    if (ctx == NULL || ctx->task.status_mode == 0u) {
        return;
    }
    now = plat_time_us(ctx->init.plat_user);
    if ((uint32_t)(now - ctx->task.last_status_us) >= SITDBG_STATUS_PERIOD_US) {
        ctx->task.last_status_us = now;
        task_send_status(ctx);
    }
}

int task_safe_idle_step(sitdbg_ctx_t *ctx)
{
    if (ctx == NULL) {
        return SITDBG_E_PARAM;
    }
    (void)udp_pump(ctx, SITDBG_MAX_FRAMES_PER_TURN);
    status_periodic_tick(ctx);
    task_sync_r1_flags(ctx);
    return 0;                                            /* 非阻塞，Q-49 */
}

int sitdbg_task_poll(sitdbg_ctx_t *ctx)
{
    uint32_t k = 0u;
    int r;
    int next_go;

    if (ctx == NULL) {
        return SITDBG_E_PARAM;
    }
    if (ctx->cfg.loaded == 0u) {
        return task_safe_idle_step(ctx);
    }

    (void)udp_pump(ctx, SITDBG_MAX_FRAMES_PER_TURN);
    status_periodic_tick(ctx);

    r = check_beat(ctx, &k);
    if (r == 0) {
        task_sync_r1_flags(ctx);
        return 0;                                        /* 还没有新心跳 */
    }
    if (r < 0) {
        degrade_on_missed(ctx);
        task_sync_r1_flags(ctx);
        return -1;
    }
    if (r == 2) {
        ctx->diag.skipped += (k - ctx->task.self_cycle - 1u);
    }

    /* 按本周期的门状态决定发什么：先 post_segment 采镜像并判完整，再组帧发送 */
    if (SITDBG_RD(ctx->r1.go_released) != 0u) {
        uint32_t len;
        (void)post_segment(ctx, k);
        len = tx_build_frame(ctx, ctx->txbuf, (uint32_t)sizeof(ctx->txbuf));
        if (len != 0u) {
            (void)tx_send_raw(ctx, ctx->txbuf, len);
        }
        update_miss_and_degrade(ctx, SITDBG_RD(ctx->r1.hit_bitmap),
                                SITDBG_RD(ctx->r1.expected_mask));
    } else {
        task_send_status(ctx);
    }

    /* Q-48：计算 -> 预装载 -> 屏障 -> 然后才开门 */
    next_go = go_should_release(ctx, k);
    pre_segment(ctx, k + 1u, next_go);
    if (next_go != 0 && SITDBG_RD(ctx->r1.go_released) == 0u) {
        plat_dmb();
        SITDBG_WR(ctx->r1.go_released, 1u);
    }

    ctx->task.self_cycle = k;
    task_sync_r1_flags(ctx);
    return 1;
}
