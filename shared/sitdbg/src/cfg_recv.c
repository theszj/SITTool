/*
 * cfg_recv.c -- 0x12 分片重组、状态闸门、末片幂等
 *               （TS19 v2.10 2.10.9；Q-06 / Q-20 / Q-24 / Q-25）
 *
 * 容易出错的地方：
 *   - 分片序号为 0、总长度 / 分片数发生变化，或发生
 *     超时，都会复位重组状态；陈旧分片绝不能粘到
 *     新的下载里；
 *   - 逐片应答：正确分片回 OK，否则回 CRC / TOO_LARGE；
 *   - 只有收齐末片后才解析整块，且解析绝不能覆盖
 *     正在运行的配置：先取草稿副本，
 *     事后再恢复；
 *   - 配置已加载（RUN / WAIT_GO）时，下载一律
 *     回 BUSY，且不写 Flash（Q-06）。只有
 *     SAFE_MODE / WAIT_CONFIG / STOP 状态才允许提交；
 *   - 重复收到末片时返回缓存的应答，不会重复
 *     写 Flash（Q-25）。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "sitdbg.h"
#include "sitdbg_cfg.h"
#include "sitdbg_ctx.h"
#include "sitdbg_nvm.h"
#include "platform.h"

#include "crc16.h"

#include <string.h>

#define FRAG_HDR_LEN      16u
#define FRAG_TIMEOUT_US   5000000u   /* 5 s 没有新分片 -> 重新开始 */

/* 下载期草稿：正在运行的配置必须能在校验解析
 * 后存活。它放在 ctx 里（23.7 KB）：此处若用文件作用域缓冲，
 * 会被 PC 上位机的 6 个实例共享，从而把别的 CPU 的配置
 * 恢复到当前 CPU 的运行配置里（TS19b-3b 8.2）。 */

typedef struct {
    uint16_t magic;
    uint32_t total_len;
    uint16_t frag_idx;
    uint16_t frag_cnt;
    uint32_t frag_off;
    uint16_t frag_crc;
} frag_hdr_t;

static uint16_t fbe16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t fbe32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
         | ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

void cfg_recv_reset(sitdbg_ctx_t *ctx)
{
    if (ctx == NULL) {
        return;
    }
    ctx->task.frag_rx.active = 0u;
    ctx->task.frag_rx.total_len = 0u;
    ctx->task.frag_rx.frag_cnt = 0u;
    ctx->task.frag_rx.recv_mask = 0u;
    ctx->task.frag_rx.last_frag_us = 0u;
    ctx->task.frag_rx.seq = 0u;
}

/* 当前是否允许提交下载？ */
static int cfg_gate_open(const sitdbg_ctx_t *ctx)
{
    if (ctx->init.allow_cfg_in_run != 0u) {
        return 1;                            /* U1 3A: 仿真允许运行中写非活跃槽 */
    }
    if (ctx->cfg.loaded == 0u) {
        return 1;                            /* SAFE_MODE / WAIT_CONFIG */
    }
    return (ctx->diag.state == (uint8_t)SITDBG_ST_STOP) ? 1 : 0;
}

int cfg_on_fragment(sitdbg_ctx_t *ctx, const uint8_t *p, uint32_t len,
                    sit_cfg_ack_t *ack)
{
    frag_hdr_t fh;
    uint32_t data_len;
    uint32_t now;

    if (ctx == NULL || ack == NULL) {
        return SITDBG_E_PARAM;
    }

    memset(ack, 0, sizeof(*ack));
    ack->ack_magic = (uint16_t)SIT_CFG_ACK_MAGIC;
    ack->cpu_id = ctx->init.cpu_id;

    if (p == NULL || len < FRAG_HDR_LEN) {
        ack->result = (uint8_t)SIT_CFG_ACK_CRC;
        return SITDBG_E_PARAM;
    }

    fh.magic = fbe16(p + 0);
    fh.total_len = fbe32(p + 2);
    fh.frag_idx = fbe16(p + 6);
    fh.frag_cnt = fbe16(p + 8);
    fh.frag_off = fbe32(p + 10);
    fh.frag_crc = fbe16(p + 14);
    data_len = len - FRAG_HDR_LEN;

    ack->frag_idx = fh.frag_idx;

    if (fh.magic != (uint16_t)SIT_FRAG_MAGIC) {
        ack->result = (uint8_t)SIT_CFG_ACK_CRC;
        return SITDBG_E_PARAM;
    }
    if (fh.total_len == 0u || fh.total_len > (uint32_t)SIT_CFG_MAX_LEN
        || fh.frag_cnt == 0u || fh.frag_cnt > (uint16_t)SIT_FRAG_MAX_CNT
        || fh.frag_idx >= fh.frag_cnt
        || fh.frag_off > fh.total_len
        || data_len > fh.total_len - fh.frag_off) {
        ack->result = (uint8_t)SIT_CFG_ACK_TOO_LARGE;
        return SITDBG_E_PARAM;
    }
    if (fh.total_len < (uint32_t)SIT_CFG_HEAD_LEN + 2u) {
        ack->result = (uint8_t)SIT_CFG_ACK_CRC;
        return SITDBG_E_PARAM;
    }
    if (crc16_ccitt(p + FRAG_HDR_LEN, (size_t)data_len) != fh.frag_crc) {
        ack->result = (uint8_t)SIT_CFG_ACK_CRC;
        return SITDBG_E_PARAM;
    }

    now = plat_time_us(ctx->init.plat_user);
    if (fh.frag_idx == 0u
        || ctx->task.frag_rx.active == 0u
        || ctx->task.frag_rx.total_len != fh.total_len
        || ctx->task.frag_rx.frag_cnt != fh.frag_cnt
        || (uint32_t)(now - ctx->task.frag_rx.last_frag_us) > FRAG_TIMEOUT_US) {
        cfg_recv_reset(ctx);
        ctx->task.frag_rx.active = 1u;
        ctx->task.frag_rx.total_len = (uint16_t)fh.total_len;
        ctx->task.frag_rx.frag_cnt = fh.frag_cnt;
    }

    memcpy(ctx->task.frag_rx.buf + fh.frag_off, p + FRAG_HDR_LEN, (size_t)data_len);
    ctx->task.frag_rx.recv_mask =
        (uint16_t)(ctx->task.frag_rx.recv_mask | (uint16_t)(1u << fh.frag_idx));
    ctx->task.frag_rx.last_frag_us = now;

    if (fh.frag_idx == 0u) {
        /* 分片头不含 seq：仅当首片从偏移 0 起覆盖完整 12 B 配置头时读入
         * frag_rx.seq，绝不提前改写 ack_cache.seq（Q-25）。 */
        ctx->task.frag_rx.seq =
            (fh.frag_off == 0u && data_len >= (uint32_t)SIT_CFG_HEAD_LEN)
            ? fbe32(ctx->task.frag_rx.buf + SIT_CFG_OFF_SEQ) : 0u;
    }
    ack->seq = ctx->task.frag_rx.seq;
    ack->result = (uint8_t)SIT_CFG_ACK_OK;

    {
        const uint16_t all = (uint16_t)((1u << ctx->task.frag_rx.frag_cnt) - 1u);
        if (ctx->task.frag_rx.recv_mask != all) {
            return SITDBG_OK;                /* more fragments expected */
        }
    }

    /* ---- 末片：整块处理 ---- */
    ack->frag_idx = (uint16_t)SIT_CFG_ACK_FRAG_COMMIT;
    {
        const uint8_t *blob = ctx->task.frag_rx.buf;
        const uint32_t blen = (uint32_t)ctx->task.frag_rx.total_len;
        const uint16_t crc = (blen >= 2u)
            ? crc16_ccitt(blob, (size_t)blen - 2u) : 0u;
        const uint32_t rx_seq = (blen >= (uint32_t)SIT_CFG_HEAD_LEN)
            ? fbe32(blob + SIT_CFG_OFF_SEQ) : 0u;
        sitdbg_cfg_err_t e;

        ack->crc = crc;
        ack->seq = rx_seq;

        /* 幂等：长度 + CRC + seq 均与最近一次成功提交一致 -> 返回缓存应答 */
        if (ctx->task.ack_cache.valid != 0u
            && (uint32_t)ctx->task.ack_cache.len == blen
            && ctx->task.ack_cache.crc == crc
            && ctx->task.ack_cache.seq == rx_seq) {
            ack->result = ctx->task.ack_cache.result;
            ack->seq = ctx->task.ack_cache.seq;
            cfg_recv_reset(ctx);
            return SITDBG_OK;
        }

        if (cfg_gate_open(ctx) == 0) {
            ack->result = (uint8_t)SIT_CFG_ACK_BUSY;
            cfg_recv_reset(ctx);
            return SITDBG_OK;
        }

        /* 在草稿副本上校验：运行中的配置必须存活 */
        memcpy(&ctx->cfg_backup, &ctx->cfg, sizeof(ctx->cfg_backup));
        e = cfg_parse_blob(ctx, blob, blen);
        memcpy(&ctx->cfg, &ctx->cfg_backup, sizeof(ctx->cfg_backup));
        if (e != SITDBG_CFG_OK) {
            ack->result = (e == SITDBG_CFG_E_VERSION)
                ? (uint8_t)SIT_CFG_ACK_VER : (uint8_t)SIT_CFG_ACK_CRC;
            cfg_recv_reset(ctx);
            return SITDBG_OK;
        }

        {
            const int r = nvm_commit_blob(ctx, blob, blen);
            ack->result = (uint8_t)r;
            /* 仅缓存成功提交，写入失败不锁死后续重试（TS19 2.10.9 / Q-25） */
            if (r == (int)SIT_CFG_ACK_OK) {
                ctx->task.ack_cache.valid = 1u;
                ctx->task.ack_cache.len = (uint16_t)blen;
                ctx->task.ack_cache.crc = crc;
                ctx->task.ack_cache.seq = rx_seq;
                ctx->task.ack_cache.result = (uint8_t)r;
            }
        }
        ack->seq = rx_seq;
    }

    cfg_recv_reset(ctx);
    return SITDBG_OK;
}
