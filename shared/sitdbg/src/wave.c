/*
 * wave.c -- 256 点正弦查表、Q16 递推、纯整型软浮点
 *           （TS19 v2.8 2.12，2.10.10；P-02 要求递推放在钩子里）
 *
 * 数值契约（代码为何长成这样）：
 *   - 幅值从配置里按 Q16（int32）给出，满幅 = 65536；
 *   - 相位为 Q32：一整圈是 2^32；
 *   - 扫频步长是扩展到 64 位的 Q16：1 Hz / 10 ms 约为 2.8e12，
 *     32 位装不下（Q-05 / P-01）；
 *   - 查表是插值，所以结果与 libm 的 sin 最多相差
 *     约 5 个 Q16 单位（7.5e-5 rad）；19a-2 的差分测试会报出最大
 *     偏差，而不是把它藏起来；
 *   - 本文件内没有 <math.h>，也没有 float/double。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "sitdbg_wave.h"
#include "sitdbg_ctx.h"

#include <string.h>

/* sin(2*pi*i/256) * 65536，四舍五入（远离零方向）。
 * 一次性生成后即冻结：改一个值就改变了注入波形，
 * 因此必须当作协议数据对待（见 19a-2 记录）。 */
static const int32_t s_sin_lut[SITDBG_SIN_LUT_POINTS] = {
         0,   1608,   3216,   4821,   6424,   8022,   9616,  11204,
     12785,  14359,  15924,  17479,  19024,  20557,  22078,  23586,
     25080,  26558,  28020,  29466,  30893,  32303,  33692,  35062,
     36410,  37736,  39040,  40320,  41576,  42806,  44011,  45190,
     46341,  47464,  48559,  49624,  50660,  51665,  52639,  53581,
     54491,  55368,  56212,  57022,  57798,  58538,  59244,  59914,
     60547,  61145,  61705,  62228,  62714,  63162,  63572,  63944,
     64277,  64571,  64827,  65043,  65220,  65358,  65457,  65516,
     65536,  65516,  65457,  65358,  65220,  65043,  64827,  64571,
     64277,  63944,  63572,  63162,  62714,  62228,  61705,  61145,
     60547,  59914,  59244,  58538,  57798,  57022,  56212,  55368,
     54491,  53581,  52639,  51665,  50660,  49624,  48559,  47464,
     46341,  45190,  44011,  42806,  41576,  40320,  39040,  37736,
     36410,  35062,  33692,  32303,  30893,  29466,  28020,  26558,
     25080,  23586,  22078,  20557,  19024,  17479,  15924,  14359,
     12785,  11204,   9616,   8022,   6424,   4821,   3216,   1608,
         0,  -1608,  -3216,  -4821,  -6424,  -8022,  -9616, -11204,
    -12785, -14359, -15924, -17479, -19024, -20557, -22078, -23586,
    -25080, -26558, -28020, -29466, -30893, -32303, -33692, -35062,
    -36410, -37736, -39040, -40320, -41576, -42806, -44011, -45190,
    -46341, -47464, -48559, -49624, -50660, -51665, -52639, -53581,
    -54491, -55368, -56212, -57022, -57798, -58538, -59244, -59914,
    -60547, -61145, -61705, -62228, -62714, -63162, -63572, -63944,
    -64277, -64571, -64827, -65043, -65220, -65358, -65457, -65516,
    -65536, -65516, -65457, -65358, -65220, -65043, -64827, -64571,
    -64277, -63944, -63572, -63162, -62714, -62228, -61705, -61145,
    -60547, -59914, -59244, -58538, -57798, -57022, -56212, -55368,
    -54491, -53581, -52639, -51665, -50660, -49624, -48559, -47464,
    -46341, -45190, -44011, -42806, -41576, -40320, -39040, -37736,
    -36410, -35062, -33692, -32303, -30893, -29466, -28020, -26558,
    -25080, -23586, -22078, -20557, -19024, -17479, -15924, -14359,
    -12785, -11204,  -9616,  -8022,  -6424,  -4821,  -3216,  -1608
};

/* ------------------------------------------------------------------
 * 正弦查表
 * ------------------------------------------------------------------ */

int32_t sin_lut_lerp_q16(uint32_t phase_q32)
{
    uint32_t idx = phase_q32 >> 24;              /* 0..255 */
    uint32_t frac = (phase_q32 >> 8) & 0xFFFFu;  /* 16 bit fraction */
    int32_t  a = s_sin_lut[idx];
    int32_t  b = s_sin_lut[(idx + 1u) & 0xFFu];  /* wrap: sin(2*pi) == 0 */
    int64_t  d = (int64_t)b - (int64_t)a;

    return (int32_t)((int64_t)a + ((d * (int64_t)frac) >> 16));
}

/* ------------------------------------------------------------------
 * 步长 / 准备 / 推进
 * ------------------------------------------------------------------ */

int64_t wave_step_q16(uint32_t freq, uint32_t cycle_us)
{
    int64_t a = (int64_t)freq * (int64_t)cycle_us;

/* a * 2^16 = Q32 下每秒一整圈 -> 再左移 16 位得到 Q16。
 * 这个护栏让 int64 运算不越界；已校验的配置不超过 5e6。 */
    if (a > 30000000LL) {
        a = 30000000LL;
    }
    return (a * 4294967296LL / 1000000LL) * 65536LL;
}

void wave_init_slots(sitdbg_ctx_t *ctx)
{
    uint16_t i;

    if (ctx == NULL) {
        return;
    }
    memset((void *)ctx->r4, 0, sizeof(ctx->r4));
    for (i = 0u; i < ctx->cfg.wave_cnt; ++i) {
        const uint16_t slot = ctx->cfg.waves[i].slot;
        if (slot < (uint16_t)SIT_R4_CAP) {
            ctx->r4[slot].dir_q16 = SITDBG_Q16_ONE;
            ctx->r4[slot].inited = 0u;
        }
    }
}

void wave_slot_prepare(sitdbg_ctx_t *ctx, const sitdbg_wave_t *w, wave_slot_t *s)
{
    const int32_t amp_q16 = (int32_t)w->amp;

    s->phase = 0u;
    s->step_q16 = 0;
    s->step_end_q16 = 0;
    s->accel_q16 = 0;
    s->tri_value_q16 = 0;
    s->tri_step_q16 = 0;
    s->dir_q16 = SITDBG_Q16_ONE;

    if (w->wave_type == (uint8_t)SITDBG_WAVE_TRI) {
/* peak = |amp|；三角波走 -peak -> +peak -> -peak，每周期 4*peak。
 * TsWave.cpp:220-228 对 amp 的两种符号都从 -peak 起步、dir = +1；
 * 19a-2 沿用该做法，使字节级差分仍然有意义。 */
        const int64_t peak = (amp_q16 >= 0) ? (int64_t)amp_q16 : -(int64_t)amp_q16;
        const int64_t denom = (int64_t)w->freq * (int64_t)ctx->init.cycle_us;
        int64_t period_q16 = 0;

        if (denom > 0) {
            period_q16 = ((int64_t)1000000 << 16) / denom;   /* 以 Q16 表示的周期数 */
        }
        s->tri_value_q16 = (int32_t)(-peak);
        s->tri_step_q16 = (period_q16 > 0)
            ? (int32_t)(((peak * 4) << 16) / period_q16)
            : 0;
    } else if (w->wave_type == (uint8_t)SITDBG_WAVE_SWEEP) {
        const int64_t start = wave_step_q16(w->freq, ctx->init.cycle_us);
        const int64_t end = wave_step_q16(w->freq_end, ctx->init.cycle_us);
        const uint32_t total = w->end_cycle - w->start_cycle;

        s->step_q16 = start;
        s->step_end_q16 = end;
        s->accel_q16 = (total > 0u) ? ((end - start) / (int64_t)total) : 0;
    }
    s->inited = 0u;   /* 由 do_inject 在首次施加时置位 */
}

void wave_slot_advance(const sitdbg_wave_t *w, wave_slot_t *s)
{
    if (w->wave_type == (uint8_t)SITDBG_WAVE_TRI) {
        const int64_t amp64 = (int64_t)(int32_t)w->amp;
        const int64_t peak = (amp64 >= 0) ? amp64 : -amp64;
        int64_t next_v = (int64_t)s->tri_value_q16
            + (((int64_t)s->dir_q16 * (int64_t)s->tri_step_q16) >> 16);

        if (next_v > peak) {
            next_v = peak;
            s->dir_q16 = -SITDBG_Q16_ONE;
        } else if (next_v < -peak) {
            next_v = -peak;
            s->dir_q16 = SITDBG_Q16_ONE;
        }
        if (next_v > (int64_t)2147483647LL) {
            next_v = (int64_t)2147483647LL;
        } else if (next_v < (int64_t)(-2147483647LL - 1LL)) {
            next_v = (int64_t)(-2147483647LL - 1LL);
        }
        s->tri_value_q16 = (int32_t)next_v;
    } else if (w->wave_type == (uint8_t)SITDBG_WAVE_SWEEP) {
        s->phase += (uint32_t)(s->step_q16 >> 16);
        s->step_q16 += s->accel_q16;
        if (s->accel_q16 > 0 && s->step_q16 > s->step_end_q16) {
            s->step_q16 = s->step_end_q16;
        } else if (s->accel_q16 < 0 && s->step_q16 < s->step_end_q16) {
            s->step_q16 = s->step_end_q16;
        }
    }
    /* 阶跃：无需推进 */
}

int32_t wave_value_q16(const sitdbg_wave_t *w, const wave_slot_t *s)
{
    if (w->wave_type == (uint8_t)SITDBG_WAVE_STEP) {
        return (int32_t)w->amp;
    }
    if (w->wave_type == (uint8_t)SITDBG_WAVE_TRI) {
        return s->tri_value_q16;
    }
    if (w->wave_type == (uint8_t)SITDBG_WAVE_SWEEP) {
        const int64_t amp = (int64_t)(int32_t)w->amp;
        const int64_t sn = (int64_t)sin_lut_lerp_q16(s->phase);
        return (int32_t)((amp * sn) >> 16);
    }
    return 0;
}

/* ------------------------------------------------------------------
 * 纯整型软浮点
 * ------------------------------------------------------------------ */

uint32_t soft_q16_to_f32_bits(int32_t v_q16)
{
    uint32_t sign = 0u;
    uint32_t a;
    uint32_t mant;
    int p = 31;
    int e;

    if (v_q16 == 0) {
        return 0u;
    }
    if (v_q16 < 0) {
        sign = 0x80000000u;
        a = (uint32_t)(-(int64_t)v_q16);
    } else {
        a = (uint32_t)v_q16;
    }

    while ((a & (1u << p)) == 0u) {
        --p;
    }
    e = p - 16;                              /* 值 = a * 2^-16 */

    if (p <= 23) {
        mant = (a << (23 - p)) & 0x7FFFFFu;
    } else {
        const int shift = p - 23;
        const uint32_t rem = a & ((1u << shift) - 1u);
        const uint32_t half = 1u << (shift - 1u);

        mant = a >> shift;
        if (rem > half || (rem == half && (mant & 1u) != 0u)) {
            ++mant;
        }
        if (mant == (1u << 24)) {
            mant >>= 1;
            ++e;
        }
        mant &= 0x7FFFFFu;
    }

    if (e + 127 >= 255) {
        return sign | 0x7F800000u;           /* 上溢 -> inf */
    }
    if (e + 127 <= 0) {
        const int s2 = 1 - (e + 127);
        uint32_t m2;
        uint32_t rem;
        uint32_t half;

        if (s2 >= 24) {
            return sign;                     /* 下溢 -> 0 */
        }
        m2 = (mant | 0x800000u) >> s2;       /* 非规格化数 */
        rem = (mant | 0x800000u) & ((1u << s2) - 1u);
        half = 1u << (s2 - 1u);
        if (rem > half || (rem == half && (m2 & 1u) != 0u)) {
            ++m2;
        }
        return sign | (m2 & 0x7FFFFFu);      /* 非规格化数按 0 处理 */
    }
    return sign | ((uint32_t)(e + 127) << 23) | (mant & 0x7FFFFFu);
}

uint32_t soft_f32_add_bits(uint32_t a, uint32_t b)
{
    uint32_t sa;
    uint32_t sb;
    uint32_t ea;
    uint32_t eb;
    uint32_t ma;
    uint32_t mb;
    uint32_t sign;
    uint32_t m;
    int32_t  se;

    if ((a & 0x7FFFFFFFu) == 0u) {
        return b;
    }
    if ((b & 0x7FFFFFFFu) == 0u) {
        return a;
    }
    sa = a >> 31;
    sb = b >> 31;
    ea = (a >> 23) & 0xFFu;
    eb = (b >> 23) & 0xFFu;
    if (ea == 0xFFu) {
        return a;                            /* inf/nan：向左传播 */
    }
    if (eb == 0xFFu) {
        return b;
    }
    if (ea == 0u || eb == 0u) {
        /* 非规格化数按 0 处理：Q16 波形里不会出现 */
        if (ea == 0u && eb == 0u) {
            return 0u;
        }
        return (ea == 0u) ? b : a;
    }

    ma = (a & 0x7FFFFFu) | 0x800000u;
    mb = (b & 0x7FFFFFu) | 0x800000u;

    if (ea < eb || (ea == eb && ma < mb)) {  /* 按幅值排序 */
        uint32_t t;
        t = sa; sa = sb; sb = t;
        t = ea; ea = eb; eb = t;
        t = ma; ma = mb; mb = t;
    }
    sign = sa;
    se = (int32_t)ea;

    ma <<= 3;
    mb <<= 3;
    {
        const uint32_t d = ea - eb;
        if (d >= 28u) {
            mb = 1u;                          /* 只保留粘滞位 */
        } else if (d > 0u) {
            const uint32_t lost = mb & ((1u << d) - 1u);
            mb >>= d;
            if (lost != 0u) {
                mb |= 1u;
            }
        }
    }

    if (sa == sb) {
        m = ma + mb;
        if (m >= (1u << 27)) {
            m = (m >> 1) | (m & 1u);         /* 保留粘滞位 */
            ++se;
        }
    } else {
        m = ma - mb;
        if (m == 0u) {
            return 0u;
        }
        while ((m & (1u << 26)) == 0u) {
            m <<= 1;
            --se;
        }
    }

    {
        const uint32_t r = m & 7u;
        m >>= 3;
        if (r > 4u || (r == 4u && (m & 1u) != 0u)) {
            ++m;
        }
        if (m >= (1u << 24)) {
            m >>= 1;
            ++se;
        }
    }

    if (se >= 255) {
        return (sign << 31) | 0x7F800000u;
    }
    if (se <= 0) {
        return sign << 31;                   /* 下溢 -> 0 */
    }
    return (sign << 31) | ((uint32_t)se << 23) | (m & 0x7FFFFFu);
}

/* ------------------------------------------------------------------
 * 按目标变量类型做整型饱和
 * ------------------------------------------------------------------ */

uint32_t sat_i64_to_var_raw(int64_t v, uint8_t type, uint8_t width)
{
    int64_t mask;

    if (width == 0u || width > 4u) {
        return 0u;
    }
    mask = (width >= 4u)
        ? 0xFFFFFFFFLL
        : (((int64_t)1 << (8u * width)) - 1);

    if (type == (uint8_t)SIT_TYPE_BOOL) {
        return (v != 0) ? 1u : 0u;
    }
    if (type == (uint8_t)SIT_TYPE_F32 || type == (uint8_t)SIT_TYPE_F64) {
        return 0u;                            /* 调用方改用软浮点 */
    }
    if (type == (uint8_t)SIT_TYPE_I8 || type == (uint8_t)SIT_TYPE_I16
        || type == (uint8_t)SIT_TYPE_I32) {
        const int64_t lo = -(((int64_t)1 << (8u * width - 1u)));
        const int64_t hi = ((int64_t)1 << (8u * width - 1u)) - 1;

        if (v < lo) {
            v = lo;
        } else if (v > hi) {
            v = hi;
        }
        return (uint32_t)(v & mask);
    }
    if (v < 0) {
        v = 0;
    } else if (v > mask) {
        v = mask;
    }
    return (uint32_t)v;
}
