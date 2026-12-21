/*
 * tx.c -- 由组镜像构造 TxFrame + 非阻塞发送
 *         （TS19 v2.9 2.12；00 附录 A / 02 5.7）
 *
 * post_segment() 已经选好组（task.frame_group）并
 * 拷进 task.group_mirror；本文件只负责打包和发送，
 * 因此发送失败不会破坏轮转：只有真正构造出
 * 帧时 pkt_seq 才递增（TsTxStream.cpp:102 同样处理）。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "sitdbg.h"
#include "sitdbg_ctx.h"
#include "sitdbg_proto.h"
#include "platform.h"

uint32_t tx_build_frame(sitdbg_ctx_t *ctx, uint8_t *out, uint32_t cap)
{
    const sitdbg_group_range_t *gr;
    uint16_t g;
    uint8_t  flags = 0u;
    uint32_t len;

    if (ctx == NULL || out == NULL || ctx->disp.group_cnt == 0u) {
        return 0u;                            /* 纯写 / 注入配置 */
    }

    g = (uint16_t)(ctx->task.frame_group % ctx->disp.group_cnt);
    gr = &ctx->disp.groups[g];

    flags = ctx->task.frame_flags;
    if (ctx->task.group_mirror_valid[g] == 0u) {
        flags |= (uint8_t)SIT_TXF_INCOMPLETE;
    }
    if (ctx->disp.unreg_mask != 0u) {
        flags |= (uint8_t)SIT_TXF_DEGRADED;
    }
    if ((ctx->cfg.seq & 1u) != 0u) {
        flags |= (uint8_t)SIT_TXF_CFG_SEQ_LSB;
    }

    len = proto_encode_tx_frame(out, cap, ctx->task.pkt_seq, (uint8_t)g, flags,
                                ctx->task.group_mirror[g], (uint8_t)gr->count);
    if (len != 0u) {
        ++ctx->task.pkt_seq;
    }
    return len;
}

int tx_send_raw(sitdbg_ctx_t *ctx, const uint8_t *buf, uint32_t len)
{
    if (ctx == NULL || buf == NULL || len == 0u) {
        return SITDBG_E_PARAM;
    }
    if (plat_udp_send(ctx->init.plat_user, buf, len) != 0) {
        ++ctx->diag.tx_drop;
        return SITDBG_E_IO;
    }
    return 0;
}
