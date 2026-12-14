/*
 * cmd.c -- RX 泵、命令分流、0x08/0x09/0x10/0x11 放行
 *          （TS19 v2.10 2.2 / 2.10.3 / Q-43 / Q-50）
 *
 * 分流规则：内核消费 0x01~0x06、0x12、0x14。结构（0x08）、
 * 固化（0x09）和两个空间查询（0x10/0x11）属于上位机，
 * 以“放行”形式返回 —— 内核绝不能应答它们，否则
 * 旧上位机的流程会断（Q-43）。
 *
 * sitdbg_is_core_cmd() 只读且无状态，因此 Qt 线程可以直接调用
 * 它而不触碰 ctx->task（Q-50）。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "sitdbg.h"
#include "sitdbg_ctx.h"
#include "sitdbg_proto.h"
#include "platform.h"

#include <string.h>

/* 一次处理一帧：0x12 最多 16 + 1400 + 26 = 1442 字节。
 * 这个缓冲区刻意做成局部变量 —— 若用文件作用域缓冲，
 * 会被 PC 上位机的 6 个实例共享，一个 CPU 的轮询线程
 * 就可能覆盖另一个正在解析的帧（TS19b-3b 8.2）。 */
#define SITDBG_RX_FRAME_MAX  1600u

/* ------------------------------------------------------------------
 * 辅助函数
 * ------------------------------------------------------------------ */

static void cmd_reply_text(sitdbg_ctx_t *ctx, uint16_t cmd, const char *text)
{
    const uint32_t n = (uint32_t)strlen(text);
    const uint32_t len = proto_encode_reply_frame(ctx->txbuf,
                                                  (uint32_t)sizeof(ctx->txbuf),
                                                  cmd, ctx->init.cpu_id,
                                                  (const uint8_t *)text, n);
    if (len != 0u) {
        (void)tx_send_raw(ctx, ctx->txbuf, len);
    }
}

static void cmd_reply_status(sitdbg_ctx_t *ctx)
{
    uint8_t payload[SIT_DBG_STATUS_LEN];
    const uint32_t n = status_build_payload(ctx, payload, (uint32_t)sizeof(payload));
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

static void cmd_reply_ack(sitdbg_ctx_t *ctx, const sit_cfg_ack_t *ack)
{
    uint8_t payload[SIT_CFG_ACK_LEN];

    payload[0] = (uint8_t)(ack->ack_magic >> 8);
    payload[1] = (uint8_t)ack->ack_magic;
    payload[2] = ack->cpu_id;
    payload[3] = ack->result;
    payload[4] = (uint8_t)(ack->frag_idx >> 8);
    payload[5] = (uint8_t)ack->frag_idx;
    payload[6] = (uint8_t)(ack->seq >> 24);
    payload[7] = (uint8_t)(ack->seq >> 16);
    payload[8] = (uint8_t)(ack->seq >> 8);
    payload[9] = (uint8_t)ack->seq;
    payload[10] = (uint8_t)(ack->crc >> 8);
    payload[11] = (uint8_t)ack->crc;
    {
        const uint32_t len = proto_encode_reply_frame(ctx->txbuf,
                                                      (uint32_t)sizeof(ctx->txbuf),
                                                      (uint16_t)SIT_CMD_CFG_ACK,
                                                      ctx->init.cpu_id, payload,
                                                      (uint32_t)SIT_CFG_ACK_LEN);
        if (len != 0u) {
            (void)tx_send_raw(ctx, ctx->txbuf, len);
        }
    }
}

/* ------------------------------------------------------------------
 * 软命令（仅上位机 / 仿真使用）
 * ------------------------------------------------------------------ */

int sitdbg_cmd_go(sitdbg_ctx_t *ctx)
{
    if (ctx == NULL) {
        return SITDBG_E_PARAM;
    }
/* 0x01 只为旧脚本保留：上位机不会下发它
 * （2.6.1）。在这里放行没有副作用，还能让旧流程继续可用。 */
    ctx->r1.go_released = 1u;
    return SITDBG_OK;
}

int sitdbg_cmd_soft_stop(sitdbg_ctx_t *ctx)
{
    if (ctx == NULL) {
        return SITDBG_E_PARAM;
    }
    ctx->r1.go_released = 0u;
    ctx->diag.state = (uint8_t)SITDBG_ST_STOP;
    return SITDBG_OK;
}

int sitdbg_cmd_soft_reset(sitdbg_ctx_t *ctx)
{
    if (ctx == NULL) {
        return SITDBG_E_PARAM;
    }
    /* 仿真软复位：RAM 不清零，因此保留 GO（Q-08） */
    ctx->r1.cycle_counter = 0u;
    ctx->r1.hit_bitmap = 0u;
    ctx->r1.cycle_done = 0u;
    ctx->task.self_cycle = 0u;
    ctx->task.expected_cycle = 1u;
    ctx->diag.state = (ctx->r1.go_released != 0u)
        ? (uint8_t)SITDBG_ST_RUN : (uint8_t)SITDBG_ST_WAIT_GO;
    return SITDBG_OK;
}

/* ------------------------------------------------------------------
 * 分类器（只读，任意线程可调用）
 * ------------------------------------------------------------------ */

static int cmd_is_core(uint16_t cmd)
{
    switch (cmd) {
    case SIT_CMD_RUN:
    case SIT_CMD_STOP:
    case SIT_CMD_RESET:
    case SIT_CMD_RESET_AND_STOP:
    case SIT_CMD_READ_DATA:
    case SIT_CMD_WRITE_DATA:
    case SIT_CMD_CFG_DOWNLOAD:
    case SIT_CMD_DEBUG_STATUS:
        return 1;
    default:
        return 0;                            /* 0x07/0x08/0x09/0x10/0x11 ... */
    }
}

int sitdbg_is_core_cmd(const uint8_t *frame, uint32_t len)
{
    uint16_t cmd;

    if (frame == NULL || len < (uint32_t)SIT_CMD_FRAME_FIXED) {
        return -1;
    }
    if ((uint16_t)(((uint16_t)frame[SIT_OFF_HEAD] << 8) | frame[SIT_OFF_HEAD + 1])
        != (uint16_t)SIT_HEAD_CMD_REQ) {
        return -1;
    }
    cmd = (SIT_W_CMD_TYPE == 1)
        ? (uint16_t)frame[SIT_OFF_CMD]
        : (uint16_t)(((uint16_t)frame[SIT_OFF_CMD] << 8) | frame[SIT_OFF_CMD + 1]);
    return cmd_is_core(cmd) ? 1 : 0;
}

/* ------------------------------------------------------------------
 * 分派
 * ------------------------------------------------------------------ */

int cmd_dispatch(sitdbg_ctx_t *ctx, const uint8_t *frame, uint32_t len)
{
    sitdbg_cmd_frame_t f;

    if (ctx == NULL || frame == NULL) {
        return SITDBG_E_PARAM;
    }
    if (proto_decode_cmd_frame(frame, len, &f) != 0) {
        ++ctx->diag.rx_bad;
        return SITDBG_E_PARAM;
    }
    if (f.cpu_id != (uint16_t)ctx->init.cpu_id) {
        ++ctx->diag.rx_other_cpu;            /* 组播：不是给本 CPU 的 */
        return SITDBG_OK;
    }

    switch (f.cmd) {
    case SIT_CMD_RUN:
        (void)sitdbg_cmd_go(ctx);
        cmd_reply_text(ctx, (uint16_t)SIT_CMD_RUN, "OK");
        return SITDBG_OK;

    case SIT_CMD_STOP:
    case SIT_CMD_RESET:
    case SIT_CMD_RESET_AND_STOP:
/* 协议中已废弃，但依然回 OK 且不执行动作，
 * 否则旧脚本会报失败（Q-08） */
        cmd_reply_text(ctx, f.cmd, "OK");
        return SITDBG_OK;

    case SIT_CMD_READ_DATA:
    case SIT_CMD_WRITE_DATA:
        cmd_reply_text(ctx, f.cmd, "UNSUPPORTED");
        return SITDBG_OK;

    case SIT_CMD_CFG_DOWNLOAD: {
        sit_cfg_ack_t ack;
        (void)cfg_on_fragment(ctx, f.payload, f.payload_len, &ack);
        cmd_reply_ack(ctx, &ack);
        return SITDBG_OK;
    }

    case SIT_CMD_DEBUG_STATUS: {
        uint8_t mode = (uint8_t)SIT_DBG_REQ_QUERY;
        if (f.payload_len >= 1u && f.payload != NULL) {
            mode = f.payload[0];
        }
        if (mode == (uint8_t)SIT_DBG_REQ_START) {
            ctx->task.status_mode = 1u;
            ctx->task.last_status_us = plat_time_us(ctx->init.plat_user);
        } else if (mode == (uint8_t)SIT_DBG_REQ_STOP) {
            ctx->task.status_mode = 0u;
        }
        cmd_reply_status(ctx);
        return SITDBG_OK;
    }

    case SIT_CMD_STRUCTURE:
    case SIT_CMD_SOLIDIFY:
    case SIT_CMD_ADDR_QUERY:
    case SIT_CMD_SPACE_INFO:
        return 1;                            /* 上位机命令：放行 */

    default:
        ++ctx->diag.rx_unknown;
        cmd_reply_text(ctx, f.cmd, "UNSUPPORTED");
        return SITDBG_OK;
    }
}

int sitdbg_on_udp_rx(sitdbg_ctx_t *ctx, const uint8_t *frame, uint32_t len)
{
    int r;

    if (ctx == NULL || frame == NULL) {
        return SITDBG_E_PARAM;
    }
    r = cmd_dispatch(ctx, frame, len);
    if (r == 1) {
        return 1;                            /* 放行给上位机 */
    }
    if (r != SITDBG_OK) {
        return -1;                           /* 帧格式非法 */
    }
    return 0;
}

/* ------------------------------------------------------------------
 * RX 泵：每轮限制帧数，避免 0x12 洪泛饿死心跳
 * ------------------------------------------------------------------ */

int udp_pump(sitdbg_ctx_t *ctx, uint32_t max_frames)
{
    uint8_t rx[SITDBG_RX_FRAME_MAX];     /* 1.6 KB 栈：见上方说明 */
    uint32_t i;

    if (ctx == NULL) {
        return SITDBG_E_PARAM;
    }
    for (i = 0u; i < max_frames; ++i) {
        const int n = plat_udp_recv(ctx->init.plat_user, rx,
                                    (uint32_t)sizeof(rx));
        int r;

        if (n <= 0) {
            break;
        }
        r = sitdbg_on_udp_rx(ctx, rx, (uint32_t)n);
        if (r == 1) {
            ++ctx->diag.rx_passthrough;      /* 该命令归上位机 */
        }
    }
    return 0;
}
