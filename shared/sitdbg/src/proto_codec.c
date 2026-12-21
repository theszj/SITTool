/*
 * proto_codec.c -- 帧编解码（TS19 v2.8 2.12）
 *
 * 线上规则（偏移 / 宽度只来自 proto_def.h）：
 *   cmd 帧 : head(2) len(4) cmd(W) cpu(W) pkt_no(4) pkt_total(4)
 *            addr(4) payload checksum(4) tail(2)
 *   tx  帧 : head(2) pkt_seq(2) group(1) flags(1) slots(4*N) xor16
 *   状态 29 B：magic(2) ver(1) cpu(1) state(1) flags(1) go(1) bpUsed(1)
 *             bpLimit(1) unreg(2) miss(2) boot(4) cfgSeq(4) cycle(4)
 *             txDrop(2) crc16(2)，覆盖前 27 字节
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "sitdbg_proto.h"

#include "crc16.h"

#include <string.h>

/* ------------------------------------------------------------------
 * 字节辅助函数
 * ------------------------------------------------------------------ */

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t rd32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
         | ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

static void wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFFu);
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v & 0xFFu);
}

uint32_t proto_xor32(const uint8_t *p, uint32_t n)
{
    uint32_t v = 0u;
    uint32_t i;

    if (p == NULL) {
        return 0u;
    }
    for (i = 0u; i < n; ++i) {
        v ^= (uint32_t)p[i];
    }
    return v;
}

/* ------------------------------------------------------------------
 * 命令帧
 * ------------------------------------------------------------------ */

int proto_decode_cmd_frame(const uint8_t *data, uint32_t len,
                           sitdbg_cmd_frame_t *out)
{
    uint32_t frame_len;
    uint32_t payload_len;
    uint32_t checksum;

    if (data == NULL || out == NULL) {
        return SITDBG_E_PARAM;
    }
    if (len < (uint32_t)SIT_CMD_FRAME_FIXED) {
        return -10;                          /* 太短 */
    }
    if (rd16(data + SIT_OFF_HEAD) != (uint16_t)SIT_HEAD_CMD_REQ
        && rd16(data + SIT_OFF_HEAD) != (uint16_t)SIT_HEAD_CMD_ACK) {
        return -11;                          /* 头标识错误 */
    }
    frame_len = rd32(data + SIT_OFF_LEN);
    if (frame_len != len || frame_len < (uint32_t)SIT_CMD_FRAME_FIXED) {
        return -12;                          /* 长度错误 */
    }
    payload_len = frame_len - (uint32_t)SIT_CMD_FRAME_FIXED;
    {
/* 19b-3a：0x12 在 1400 B 数据上限之外还带 16 B 分片头，
 * 所以其负载可达 1416 B。若在这里拒掉，
 * 每个配置分片都会被丢弃，上位机等分片应答会超时
 * （根本不会有 0x13 发出）。按命令选择上限。 */
        const uint16_t cmd = (SIT_W_CMD_TYPE == 1)
            ? (uint16_t)data[SIT_OFF_CMD]
            : rd16(data + SIT_OFF_CMD);
        const uint32_t cap = (cmd == (uint16_t)SIT_CMD_CFG_DOWNLOAD)
            ? (uint32_t)SIT_CFG_FRAME_MAX_PAYLOAD
            : (uint32_t)SIT_CMD_FRAME_MAX_PAYLOAD;

        if (payload_len > cap) {
            return -13;                      /* 负载过大 */
        }
        out->cmd = cmd;
    }
    if (rd16(data + frame_len - 2u) != (uint16_t)SIT_TAIL_CMD) {
        return -14;                          /* 尾标识错误 */
    }
    checksum = rd32(data + SIT_OFF_PAYLOAD + payload_len);
    if (checksum != proto_xor32(data + SIT_OFF_PAYLOAD, payload_len)) {
        return -15;                          /* 校验和不符 */
    }

    out->head = rd16(data + SIT_OFF_HEAD);
    out->frame_len = frame_len;
    out->cmd = (SIT_W_CMD_TYPE == 1)
        ? (uint16_t)data[SIT_OFF_CMD]
        : rd16(data + SIT_OFF_CMD);
    out->cpu_id = (SIT_W_CPU_ID == 1)
        ? (uint16_t)data[SIT_OFF_CPU]
        : rd16(data + SIT_OFF_CPU);
    out->pkt_no = rd32(data + SIT_OFF_PKT_NO);
    out->pkt_total = rd32(data + SIT_OFF_PKT_TOTAL);
    out->addr = rd32(data + SIT_OFF_ADDR);
    out->payload = data + SIT_OFF_PAYLOAD;
    out->payload_len = (uint16_t)payload_len;
    out->checksum = checksum;
    return 0;
}

uint32_t proto_encode_reply_frame(uint8_t *out, uint32_t cap, uint16_t cmd,
                                  uint8_t cpu_id, const uint8_t *payload,
                                  uint32_t payload_len)
{
    uint32_t total;

    if (out == NULL || payload_len > (uint32_t)SIT_CMD_FRAME_MAX_PAYLOAD) {
        return 0u;
    }
    if (payload_len > 0u && payload == NULL) {
        return 0u;
    }
    total = (uint32_t)SIT_CMD_FRAME_FIXED + payload_len;
    if (cap < total) {
        return 0u;
    }

    wr16(out + SIT_OFF_HEAD, (uint16_t)SIT_HEAD_CMD_ACK);
    wr32(out + SIT_OFF_LEN, total);
    if (SIT_W_CMD_TYPE == 1) {
        out[SIT_OFF_CMD] = (uint8_t)(cmd & 0xFFu);
    } else {
        wr16(out + SIT_OFF_CMD, cmd);
    }
    if (SIT_W_CPU_ID == 1) {
        out[SIT_OFF_CPU] = cpu_id;
    } else {
        wr16(out + SIT_OFF_CPU, cpu_id);
    }
    wr32(out + SIT_OFF_PKT_NO, 0u);
    wr32(out + SIT_OFF_PKT_TOTAL, 0u);
    wr32(out + SIT_OFF_ADDR, 0u);
    if (payload_len > 0u) {
        memcpy(out + SIT_OFF_PAYLOAD, payload, (size_t)payload_len);
    }
    wr32(out + SIT_OFF_PAYLOAD + payload_len,
         proto_xor32(out + SIT_OFF_PAYLOAD, payload_len));
    wr16(out + total - 2u, (uint16_t)SIT_TAIL_CMD);
    return total;
}

/* ------------------------------------------------------------------
 * CfgAck
 * ------------------------------------------------------------------ */

uint32_t proto_encode_cfg_ack(uint8_t *out, uint32_t cap, uint8_t cpu_id,
                              uint8_t result, uint16_t frag_idx, uint32_t seq,
                              uint16_t crc)
{
    uint8_t ack[SIT_CFG_ACK_LEN];

    if (cap < (uint32_t)SIT_CMD_FRAME_FIXED + (uint32_t)SIT_CFG_ACK_LEN) {
        return 0u;
    }
    wr16(ack, (uint16_t)SIT_CFG_ACK_MAGIC);
    ack[2] = cpu_id;
    ack[3] = result;
    wr16(ack + 4, frag_idx);
    wr32(ack + 6, seq);
    wr16(ack + 10, crc);
    return proto_encode_reply_frame(out, cap, (uint16_t)SIT_CMD_CFG_ACK, cpu_id,
                                    ack, (uint32_t)SIT_CFG_ACK_LEN);
}

/* ------------------------------------------------------------------
 * 状态负载
 * ------------------------------------------------------------------ */

static uint8_t status_state_of(const sitdbg_ctx_t *ctx)
{
    if (ctx->diag.state == (uint8_t)SITDBG_ST_FAULT) {
        return (uint8_t)SIT_DBG_STATE_FAULT;
    }
    if (ctx->cfg.loaded == 0u) {
        return (uint8_t)SIT_DBG_STATE_SAFE_MODE;
    }
    if (ctx->disp.unreg_mask != 0u) {
        return (uint8_t)SIT_DBG_STATE_DEGRADED;
    }
    if (ctx->r1.go_released != 0u) {
        return (uint8_t)SIT_DBG_STATE_RUN;
    }
    return (uint8_t)SIT_DBG_STATE_READY;
}

static uint8_t status_flags_of(const sitdbg_ctx_t *ctx)
{
    uint8_t flags = 0u;

    if (ctx->cfg.loaded == 0u) {
        flags |= (uint8_t)SIT_DBG_FLAG_SAFE_MODE;
    } else {
        flags |= (uint8_t)SIT_DBG_FLAG_CONFIG_VALID;
        if (ctx->disp.unreg_mask != 0u) {
            flags |= (uint8_t)SIT_DBG_FLAG_DEGRADED;
        }
        if (ctx->r1.go_released != 0u) {
            flags |= (uint8_t)SIT_DBG_FLAG_GO_ACTIVE;
        }
    }
    if (ctx->diag.cfg_err_code != 0u) {
        flags |= (uint8_t)SIT_DBG_FLAG_NVM_ERR;
    }
    if (ctx->r1.pre_err != 0u) {
        flags |= (uint8_t)SIT_DBG_FLAG_PRE_ERR;
    }
    if (ctx->r1.hook_err != 0u) {
        flags |= (uint8_t)SIT_DBG_FLAG_HOOK_ERR;
    }
    return flags;
}

static uint8_t status_go_of(const sitdbg_ctx_t *ctx)
{
    if (ctx->r1.go_released == 0u) {
        return (uint8_t)SIT_DBG_GO_NONE;
    }
    return (ctx->cfg.go_mode == 0u) ? (uint8_t)SIT_DBG_GO_AUTO
                                    : (uint8_t)SIT_DBG_GO_MANUAL;
}

static uint16_t status_miss_mask(const sitdbg_ctx_t *ctx)
{
    uint16_t mask = 0u;
    uint8_t pp;

    for (pp = 0u; pp < (uint8_t)SIT_PP_MAX; ++pp) {
        if (ctx->task.miss_cnt[pp] >= 8u) {
            mask = (uint16_t)(mask | (uint16_t)(1u << pp));
        }
    }
    return mask;
}

uint32_t status_build_payload(const sitdbg_ctx_t *ctx, uint8_t *out,
                              uint32_t cap)
{
    uint8_t bp_used = 0u;
    uint8_t pp;

    if (ctx == NULL || out == NULL || cap < (uint32_t)SIT_DBG_STATUS_LEN) {
        return 0u;
    }

    for (pp = 0u; pp < (uint8_t)SIT_PP_MAX; ++pp) {
        if ((ctx->disp.registered_mask & (uint16_t)(1u << pp)) != 0u) {
            ++bp_used;
        }
    }

    wr16(out + 0, (uint16_t)SIT_DBG_STATUS_MAGIC);
    out[2] = (uint8_t)SIT_DBG_STATUS_VER;
    out[3] = ctx->init.cpu_id;
    out[4] = status_state_of(ctx);
    out[5] = status_flags_of(ctx);
    out[6] = status_go_of(ctx);
    out[7] = bp_used;
    out[8] = (ctx->diag.bp_limit_eff != 0u)
           ? ctx->diag.bp_limit_eff
           : (uint8_t)ctx->init.bp_limit;
    wr16(out + 9, ctx->disp.unreg_mask);
    wr16(out + 11, status_miss_mask(ctx));
    wr32(out + 13, ctx->diag.boot_seq);
    wr32(out + 17, ctx->cfg.seq);
    wr32(out + 21, ctx->r1.cycle_counter);
    wr16(out + 25, (uint16_t)ctx->diag.tx_drop);
    wr16(out + 27, crc16_ccitt(out, 27u));
    return (uint32_t)SIT_DBG_STATUS_LEN;
}

/* ------------------------------------------------------------------
 * TxFrame
 * ------------------------------------------------------------------ */

uint32_t proto_encode_tx_frame(uint8_t *out, uint32_t cap, uint16_t pkt_seq,
                               uint8_t group_id, uint8_t flags,
                               const uint32_t *slots, uint8_t slot_count)
{
    uint32_t payload_len;
    uint32_t total;
    uint32_t i;

    if (out == NULL || slot_count > (uint8_t)SIT_TX_SLOTS_PER_PKT) {
        return 0u;
    }
    if (slot_count > 0u && slots == NULL) {
        return 0u;
    }
    payload_len = (uint32_t)slot_count * 4u;
    total = 6u + payload_len + 2u;
    if (cap < total) {
        return 0u;
    }

    wr16(out + 0, (uint16_t)SIT_HEAD_TX_FRAME);
    wr16(out + 2, pkt_seq);
    out[4] = group_id;
    out[5] = flags;
    for (i = 0u; i < (uint32_t)slot_count; ++i) {
        wr32(out + 6u + i * 4u, slots[i]);
    }
#if SIT_TX_CHECKSUM_MODE == 1
    wr16(out + 6u + payload_len, crc16_ccitt(out + 6u, (size_t)payload_len));
#else
    wr16(out + 6u + payload_len, (uint16_t)proto_xor32(out + 6u, payload_len));
#endif
    return total;
}
