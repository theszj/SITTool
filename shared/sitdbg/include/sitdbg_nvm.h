/*
 * sitdbg_nvm.h -- 带设备侧 nvm_gen 的 A/B 槽头（TS19 v2.9 2.10.9）
 *
 * 槽布局：[头 16 B][配置 blob ...]
 *   magic(4) ver(2) hdr_len(2) gen(4) blob_len(4)
 *
 * 为什么需要设备侧世代计数：上位机是一台没有对时的离线
 * Win7 机器（Q-23），所以 CMOS 电池更换或换机之后 seq
 * （Unix 秒）可能倒退。于是选槽规则定为“gen 大者胜”；
 * seq 只用于诊断和 flags.bit7 判断。
 * 没有本头信息的槽是旧格式槽：gen = 0，由 seq 决定。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#ifndef SITDBG_NVM_H
#define SITDBG_NVM_H

#include <stdint.h>
#include <stddef.h>

#include "sitdbg_types.h"
#include "sitdbg_ctx.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SITDBG_NVM_MAGIC    0x4E564D31u   /* 'NVM1' */
#define SITDBG_NVM_VER      1u
#define SITDBG_NVM_HDR_LEN  16u

/* 择优取槽并解析进 ctx->cfg。
 * 返回 SITDBG_OK；两个槽都没有有效配置时返回 SITDBG_E_NOCFG
 * （此时调用方必须进入 SAFE_MODE）。 */
int nvm_load_best(sitdbg_ctx_t *ctx);

/* 写入非活动槽，回读校验，然后提交。绝不触碰活动槽。
 * 返回 SIT_CFG_ACK_* 结果码（0 = 成功）。 */
int nvm_commit_blob(sitdbg_ctx_t *ctx, const uint8_t *blob, uint32_t len);

/* 回读一个槽并与给定 blob 比对（诊断用）。 */
int nvm_verify_slot_blob(sitdbg_ctx_t *ctx, uint8_t slot, const uint8_t *blob,
                         uint32_t len);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SITDBG_NVM_H */
