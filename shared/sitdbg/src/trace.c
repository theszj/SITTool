/*
 * trace.c -- 限速日志、只读快照、构建标记
 *            （TS19 v2.9 2.2 / 2.12）
 *
 * 钩子路径绝不调用这里的任何东西：日志只发生在
 * 调试任务里或上电时。快照由 19b 的界面线程读取；
 * 它只做普通拷贝，除了读取之外不触碰
 * 交换区。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "sitdbg.h"
#include "sitdbg_ctx.h"
#include "platform.h"

#include <string.h>

const char *sitdbg_build_tag(void)
{
    return "sitdbg 19a-3 " __DATE__ " " __TIME__;
}

int sitdbg_get_snapshot(const sitdbg_ctx_t *ctx, sitdbg_snapshot_t *out)
{
    uint8_t pp;

    if (ctx == NULL || out == NULL) {
        return SITDBG_E_PARAM;
    }

    memset(out, 0, sizeof(*out));
    out->pre_calls = ctx->diag.pre_calls;
    out->post_calls = ctx->diag.post_calls;
    for (pp = 0u; pp < (uint8_t)SIT_PP_MAX; ++pp) {
        out->hook_calls[pp] = ctx->diag.hook_calls[pp];
    }
    out->act_write = ctx->diag.act_write;
    out->act_inject = ctx->diag.act_inject;
    out->act_sample = ctx->diag.act_sample;
    out->blocked = ctx->diag.blocked_hits;
    out->skipped = ctx->diag.skipped;
    out->missed = ctx->r1.missed_cycles;
    out->addr_mismatch = ctx->diag.addr_mismatch;
    out->pre_err = ctx->r1.pre_err;
    out->hook_err = ctx->r1.hook_err;
    out->registered_mask = ctx->disp.registered_mask;
    out->unreg_mask = ctx->disp.unreg_mask;
    out->cycle = ctx->r1.cycle_counter;
    out->go_released = ctx->r1.go_released;
    out->config_loaded = ctx->cfg.loaded;
    out->state = ctx->diag.state;
    out->entry_pp = ctx->r1.entry_pp;
    out->exit_pp = ctx->r1.exit_pp;
    {
        const char *tag = sitdbg_build_tag();
        size_t i;

        for (i = 0u; i + 1u < (size_t)SITDBG_BUILD_TAG_LEN && tag[i] != '\0'; ++i) {
            out->build_tag[i] = tag[i];
        }
        out->build_tag[i] = '\0';
    }
    return SITDBG_OK;
}

void trace_log_throttled(sitdbg_ctx_t *ctx, uint16_t key, const char *msg)
{
    if (ctx == NULL || msg == NULL) {
        return;
    }
/* 每个 key 每次上电只输出一行：足以证明“不是哑巴”，
 * 又便宜到可以忽略。真正的限速器属于上位机。 */
    if (key < 32u) {
        const uint32_t bit = (uint32_t)1u << key;
        if ((ctx->diag.log_mask & bit) != 0u) {
            return;
        }
        ctx->diag.log_mask |= bit;
    }
    plat_log(ctx->init.plat_user, (uint8_t)SITDBG_LOG_WARN, msg);
}
