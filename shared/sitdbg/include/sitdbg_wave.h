/*
 * sitdbg_wave.h -- 波形递推、256 点查表、纯整型软浮点
 *                  （TS19 v2.8 2.12，2.10.10 Q-05/Q-28）
 *
 * 塑造本模块的几条硬性规则：
 *   - 不用 <math.h>、不用 double、不用 float：目标机可能没有 FPU，
 *     且钩子路径必须保持确定性。全部用 int32/int64 的 Q16；
 *   - 256 点查表是唯一的正弦来源；幅值也是 Q16，所以满幅
 *     正弦为 +-65536（插值误差最多 2 个 LSB）；
 *   - pre_segment() 只负责装载 R4 参数；递推本身在钩子
 *     （do_inject）里跑，见 P-02 / Q-05。这也是 inited 放在
 *     R4 里的原因：进入窗口的第一个周期只初始化、不推进，
 *     与 WaveInjector::prepare() 的做法完全一致（TsWave.cpp:209-241）。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#ifndef SITDBG_WAVE_H
#define SITDBG_WAVE_H

#include <stdint.h>
#include <stddef.h>

#include "sitdbg_types.h"
#include "sitdbg_exchange.h"
#include "sitdbg_cfg.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SITDBG_SIN_LUT_POINTS   256
#define SITDBG_Q16_ONE          65536

/* 线上的波形类型码（00 附录 A / TsWave.h） */
#define SITDBG_WAVE_STEP        1
#define SITDBG_WAVE_TRI         2
#define SITDBG_WAVE_SWEEP       3

/* R4.inited 三态（P-02）：pre 装载常数置 ARMED，钩子首拍直接切 RUNNING，
 * 避免在异常上下文重复做 64 位除法，也防止跨线程回写 0。 */
#define SITDBG_WAVE_ST_IDLE     0u
#define SITDBG_WAVE_ST_ARMED    1u
#define SITDBG_WAVE_ST_RUNNING  2u

/* 复位全部 R4 槽（early_init 第 4 步）。 */
void wave_init_slots(sitdbg_ctx_t *ctx);

/* 进入窗口的第一个周期：算出常量，phase = 0，不推进。
 * 对应 WaveInjector::prepare() 的 inited == 0 分支。 */
void wave_slot_prepare(sitdbg_ctx_t *ctx, const sitdbg_wave_t *w, wave_slot_t *s);

/* 每周期推进一步相位 / 三角波。对应 inited != 0 分支。 */
void wave_slot_advance(const sitdbg_wave_t *w, wave_slot_t *s);

/* 给定波形槽的当前瞬时值，Q16。 */
int32_t wave_value_q16(const sitdbg_wave_t *w, const wave_slot_t *s);

/* Q32 相位 -> Q16 正弦，256 点查表 + 线性插值。 */
int32_t sin_lut_lerp_q16(uint32_t phase_q32);

/* 单个周期的 step_q16：freq * 2^32 * cycleSec * 65536，纯整型。 */
int64_t wave_step_q16(uint32_t freq, uint32_t cycle_us);

/* Q16 -> IEEE754 binary32 位型（纯整型）。 */
uint32_t soft_q16_to_f32_bits(int32_t v_q16);

/* 基于位型的 IEEE754 binary32 加法（纯整型）。 */
uint32_t soft_f32_add_bits(uint32_t a, uint32_t b);

/* 把整数值按目标类型限幅，并返回其原始位型（已按
 * width 字节掩码）。f32/f64 返回 0：这两类调用方必须
 * 走软浮点路径。 */
uint32_t sat_i64_to_var_raw(int64_t v, uint8_t type, uint8_t width);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SITDBG_WAVE_H */
