/*
 * nvm.c -- A/B 持久化、设备侧 nvm_gen、提交前回读
 *          （TS19 v2.9 2.10.9；Q-23 / Q-24 / Q-25）
 *
 * 一次下载的顺序（0x12 处理在 19a-4 中）：
 *   擦除非活动槽 -> 写 [头][blob] -> 回读 -> 比对
 *   -> 提交（平台）  ；活动槽绝不触碰，
 *   运行中的配置保持旧值，直到下次重新上电。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "sitdbg_nvm.h"
#include "sitdbg_cfg.h"
#include "platform.h"

#include <string.h>

/* 暂存缓冲放在 ctx 里（ctx->nvm_stage / ctx->nvm_check）：PC 上六个
 * 实例共享同一进程，此处若用文件作用域缓冲，会把
 * 一个 CPU 的配置写进另一个 CPU 的槽（TS19b-3b 8.2）。 */
typedef char nvm_hdr_len_matches_ctx[
    (SITDBG_NVM_HDR_LEN == 16u && sizeof(((sitdbg_ctx_t *)0)->nvm_stage)
     == (size_t)SITDBG_NVM_HDR_LEN + (size_t)SIT_CFG_MAX_LEN) ? 1 : -1];

/* ------------------------------------------------------------------
 * 槽头
 * ------------------------------------------------------------------ */

typedef struct {
    uint32_t magic;
    uint16_t ver;
    uint16_t hdr_len;
    uint32_t gen;
    uint32_t blob_len;
} nvm_hdr_t;

static void hdr_write(uint8_t *p, const nvm_hdr_t *h)
{
    p[0] = (uint8_t)(h->magic >> 24);
    p[1] = (uint8_t)(h->magic >> 16);
    p[2] = (uint8_t)(h->magic >> 8);
    p[3] = (uint8_t)h->magic;
    p[4] = (uint8_t)(h->ver >> 8);
    p[5] = (uint8_t)h->ver;
    p[6] = (uint8_t)(h->hdr_len >> 8);
    p[7] = (uint8_t)h->hdr_len;
    p[8] = (uint8_t)(h->gen >> 24);
    p[9] = (uint8_t)(h->gen >> 16);
    p[10] = (uint8_t)(h->gen >> 8);
    p[11] = (uint8_t)h->gen;
    p[12] = (uint8_t)(h->blob_len >> 24);
    p[13] = (uint8_t)(h->blob_len >> 16);
    p[14] = (uint8_t)(h->blob_len >> 8);
    p[15] = (uint8_t)h->blob_len;
}

static int hdr_read(const uint8_t *p, uint32_t len, nvm_hdr_t *h)
{
    if (len < SITDBG_NVM_HDR_LEN) {
        return 0;
    }
    h->magic = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
             | ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
    h->ver = (uint16_t)(((uint16_t)p[4] << 8) | (uint16_t)p[5]);
    h->hdr_len = (uint16_t)(((uint16_t)p[6] << 8) | (uint16_t)p[7]);
    h->gen = ((uint32_t)p[8] << 24) | ((uint32_t)p[9] << 16)
           | ((uint32_t)p[10] << 8) |  (uint32_t)p[11];
    h->blob_len = ((uint32_t)p[12] << 24) | ((uint32_t)p[13] << 16)
                | ((uint32_t)p[14] << 8) |  (uint32_t)p[15];
    if (h->magic != SITDBG_NVM_MAGIC || h->ver != SITDBG_NVM_VER
        || h->hdr_len != SITDBG_NVM_HDR_LEN) {
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------
 * 择槽
 * ------------------------------------------------------------------ */

int nvm_load_best(sitdbg_ctx_t *ctx)
{
    uint8_t  ok[2];
    uint32_t gen[2];
    uint32_t seq[2];
    uint32_t len = 0u;
    uint8_t  slot;
    uint8_t  best = 0u;
    sitdbg_cfg_err_t e;

    if (ctx == NULL) {
        return SITDBG_E_PARAM;
    }

    ok[0] = 0u; ok[1] = 0u;
    gen[0] = 0u; gen[1] = 0u;
    seq[0] = 0u; seq[1] = 0u;

    for (slot = 0u; slot < 2u; ++slot) {
        nvm_hdr_t h;

        len = 0u;
        if (plat_nvm_read_slot(ctx->init.plat_user, slot, ctx->nvm_check,
                               (uint32_t)sizeof(ctx->nvm_check), &len) != 0) {
            continue;
        }
        if (hdr_read(ctx->nvm_check, len, &h) == 0) {
            /* 旧格式槽：没有头，blob 从偏移 0 开始 */
            e = cfg_parse_blob(ctx, ctx->nvm_check, len);
            if (e == SITDBG_CFG_OK) {
                ok[slot] = 1u;
                gen[slot] = 0u;
                seq[slot] = ctx->cfg.seq;    /* 旧格式：由 seq 决定 */
            } else {
                ctx->diag.cfg_err_code = (uint32_t)e;
            }
            continue;
        }
        if (h.blob_len == 0u || h.blob_len > (uint32_t)SIT_CFG_MAX_LEN
            || (uint32_t)SITDBG_NVM_HDR_LEN + h.blob_len != len) {
            continue;
        }
        e = cfg_parse_blob(ctx, ctx->nvm_check + SITDBG_NVM_HDR_LEN, h.blob_len);
        if (e == SITDBG_CFG_OK) {
            ok[slot] = 1u;
            gen[slot] = h.gen;
            seq[slot] = ctx->cfg.seq;
            ctx->diag.nvm_gen = h.gen;
        } else {
            ctx->diag.cfg_err_code = (uint32_t)e;
        }
    }

    if (ok[0] == 0u && ok[1] == 0u) {
        return SITDBG_E_NOCFG;
    }
    if (ok[0] != 0u && ok[1] != 0u) {
        if (gen[1] != gen[0]) {
            best = (gen[1] > gen[0]) ? 1u : 0u;
        } else if (gen[0] == 0u && seq[1] > seq[0]) {
            /* 两个槽都是旧格式（无头）：seq 是唯一线索（Q-23） */
            best = 1u;
        } else {
            best = 0u;                       /* 平局 -> 取 A 槽，结果确定 */
        }
    } else {
        best = (ok[0] != 0u) ? 0u : 1u;
    }

    /* 重新解析胜出的槽：上面的循环让 ctx->cfg 停留在槽 1 */
    len = 0u;
    if (plat_nvm_read_slot(ctx->init.plat_user, best, ctx->nvm_check,
                           (uint32_t)sizeof(ctx->nvm_check), &len) != 0) {
        return SITDBG_E_NOCFG;
    }
    {
        nvm_hdr_t h;
        if (hdr_read(ctx->nvm_check, len, &h) != 0) {
            e = cfg_parse_blob(ctx, ctx->nvm_check + SITDBG_NVM_HDR_LEN, h.blob_len);
            ctx->diag.nvm_gen = h.gen;
        } else {
            e = cfg_parse_blob(ctx, ctx->nvm_check, len);
            ctx->diag.nvm_gen = 0u;
        }
    }
    if (e != SITDBG_CFG_OK) {
        ctx->diag.cfg_err_code = (uint32_t)e;
        return SITDBG_E_NOCFG;
    }

    ctx->diag.cfg_err_code = 0u;             /* 已成功择优载入有效槽，清非活跃槽残留错码 */
    ctx->diag.nvm_pick = (uint8_t)(best + 1u);
    return SITDBG_OK;
}

/* ------------------------------------------------------------------
 * 提交
 * ------------------------------------------------------------------ */

int nvm_verify_slot_blob(sitdbg_ctx_t *ctx, uint8_t slot, const uint8_t *blob,
                         uint32_t len)
{
    uint32_t got = 0u;
    nvm_hdr_t h;

    if (ctx == NULL || blob == NULL || slot > 1u) {
        return SITDBG_E_PARAM;
    }
    if (plat_nvm_read_slot(ctx->init.plat_user, slot, ctx->nvm_check,
                           (uint32_t)sizeof(ctx->nvm_check), &got) != 0) {
        return SITDBG_E_IO;
    }
    if (hdr_read(ctx->nvm_check, got, &h) != 0) {
        if (h.blob_len != len || got != (uint32_t)SITDBG_NVM_HDR_LEN + len) {
            return SITDBG_E_IO;
        }
        return (memcmp(ctx->nvm_check + SITDBG_NVM_HDR_LEN, blob, (size_t)len) == 0)
            ? SITDBG_OK : SITDBG_E_IO;
    }
    if (got != len) {
        return SITDBG_E_IO;
    }
    return (memcmp(ctx->nvm_check, blob, (size_t)len) == 0) ? SITDBG_OK : SITDBG_E_IO;
}

int nvm_commit_blob(sitdbg_ctx_t *ctx, const uint8_t *blob, uint32_t len)
{
    nvm_hdr_t h;
    uint8_t  target;
    uint32_t total;

    if (ctx == NULL || blob == NULL || len == 0u || len > (uint32_t)SIT_CFG_MAX_LEN) {
        return (int)SIT_CFG_ACK_TOO_LARGE;
    }

    /* 活动槽：1 = A，2 = B，0 = 无（首次下载写 A） */
    target = (ctx->diag.nvm_pick == 1u) ? 1u : 0u;

    h.magic = SITDBG_NVM_MAGIC;
    h.ver = SITDBG_NVM_VER;
    h.hdr_len = SITDBG_NVM_HDR_LEN;
    h.gen = ctx->diag.nvm_gen + 1u;
    h.blob_len = len;

    hdr_write(ctx->nvm_stage, &h);
    memcpy(ctx->nvm_stage + SITDBG_NVM_HDR_LEN, blob, (size_t)len);
    total = (uint32_t)SITDBG_NVM_HDR_LEN + len;

    if (plat_nvm_erase_slot(ctx->init.plat_user, target) != 0
        || plat_nvm_write_slot(ctx->init.plat_user, target, ctx->nvm_stage, total) != 0) {
        return (int)SIT_CFG_ACK_NVM_WRITE;
    }
    {
        uint32_t got = 0u;
        if (plat_nvm_read_slot(ctx->init.plat_user, target, ctx->nvm_check,
                               (uint32_t)sizeof(ctx->nvm_check), &got) != 0
            || got != total
            || memcmp(ctx->nvm_check, ctx->nvm_stage, (size_t)total) != 0) {
            return (int)SIT_CFG_ACK_NVM_WRITE;
        }
    }
    if (plat_nvm_commit_slot(ctx->init.plat_user, target) != 0) {
        return (int)SIT_CFG_ACK_NVM_WRITE;
    }

    ctx->diag.nvm_gen = h.gen;
    return (int)SIT_CFG_ACK_OK;
}
