/*
 * sitdbg_proto.h -- 命令 / 回复帧、0x13 CfgAck、0x14 状态帧、TxFrame
 *                   （TS19 v2.8 2.12；协议表 22/23，00 附录 A）
 *
 * 所有多字节字段在线上都是大端，且逐字节写出：绝不 memcpy
 * 整个结构体（x86 小端会悄悄换序）。
 * 偏移与宽度只来自 proto_def.h。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#ifndef SITDBG_PROTO_H
#define SITDBG_PROTO_H

#include <stdint.h>
#include <stddef.h>

#include "sitdbg_types.h"
#include "sitdbg_ctx.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 解码后的命令帧；payload 指向调用方的帧缓冲。 */
typedef struct {
    uint16_t head;
    uint16_t cmd;
    uint16_t cpu_id;
    uint32_t frame_len;
    uint32_t pkt_no;
    uint32_t pkt_total;
    uint32_t addr;
    const uint8_t *payload;
    uint16_t payload_len;
    uint32_t checksum;
} sitdbg_cmd_frame_t;

/* 0 = 成功；负值 = SITDBG_E_* 风格的原因码（见 .c 实现） */
int proto_decode_cmd_frame(const uint8_t *data, uint32_t len,
                           sitdbg_cmd_frame_t *out);

/* 围绕任意负载构造 0x44AA 回复帧。返回帧长度，
 * 缓冲区不足时返回 0。 */
uint32_t proto_encode_reply_frame(uint8_t *out, uint32_t cap, uint16_t cmd,
                                  uint8_t cpu_id, const uint8_t *payload,
                                  uint32_t payload_len);

/* 0x13 CfgAck 负载 + 回复封装；返回帧长度或 0。 */
uint32_t proto_encode_cfg_ack(uint8_t *out, uint32_t cap, uint8_t cpu_id,
                              uint8_t result, uint16_t frag_idx, uint32_t seq,
                              uint16_t crc);

/* 0x14 状态负载（29 B）。返回 29，cap 不足时返回 0。 */
uint32_t status_build_payload(const sitdbg_ctx_t *ctx, uint8_t *out,
                              uint32_t cap);

/* TxFrame：head(2) pkt_seq(2) group(1) flags(1) slots*4 xor16。
 * 返回帧长度或 0。 */
uint32_t proto_encode_tx_frame(uint8_t *out, uint32_t cap, uint16_t pkt_seq,
                               uint8_t group_id, uint8_t flags,
                               const uint32_t *slots, uint8_t slot_count);

/* 旧版 4 字节负载校验：所有负载字节异或。 */
uint32_t proto_xor32(const uint8_t *p, uint32_t n);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SITDBG_PROTO_H */
