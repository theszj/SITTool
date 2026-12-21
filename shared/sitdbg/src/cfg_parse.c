/*
 * cfg_parse.c -- 配置 blob 解包、完整校验、分发 / 组表
 *                （TS19 v2.8 2.10.9 Q-20，2.10.11 Q-44，2.12）
 *
 * 线上布局由 00 附录 A / DebugConfigCompiler.cpp:226-306 固定，
 * 逐字段读取，绝不 memcpy 整个结构体：
 *   头 12 B    : magic(4) version(2) payload_len(2) seq(4)
 *   points     : cnt u8，每项 12 B：ppId/addr/enable/prio/trigger(u32)/duty
 *   samples    : cnt u16，每项 14 B：varId/addr/type/width/cpuId/ppId/slot
 *   writes     : cnt u16，每项 21 B：addr/type/width/target/start/end/ppId/slot
 *   waves      : cnt u16，每项 31 B（见下文）
 *   tail       : goMode u8，autoGoCycle u32
 *   块尾       : crc16 u16，覆盖 [0, 12 + payload_len)
 *
 * 校验策略（2026-11-30 商定）：
 *   - 任何格式违规都整块拒绝 -> SAFE_MODE，不做
 *     部分接受（Q-20）；
 *   - cpu_id 不等于本机的采样项被过滤并计数，因为
 *     一份 blob 供全部 6 个 CPU 使用（DebugConfigCompiler.cpp:247 按
 *     采样写 cpuId，TsRuntime.cpp:242-246 做过滤）。
 *
 * 源码为 UTF-8，不带 BOM。
 */

#include "sitdbg_cfg.h"
#include "sitdbg_ctx.h"
#include "sitdbg_wave.h"

#include "crc16.h"

#include <string.h>

/* ------------------------------------------------------------------
 * 带边界检查的大端读取器
 * ------------------------------------------------------------------ */

typedef struct {
    const uint8_t *p;
    uint32_t       n;
    uint32_t       off;
    int            bad;
} cfg_reader_t;

static void rd_init(cfg_reader_t *r, const uint8_t *p, uint32_t n)
{
    r->p = p;
    r->n = n;
    r->off = 0u;
    r->bad = 0;
}

static uint8_t rd_u8(cfg_reader_t *r)
{
    if (r->off + 1u > r->n) {
        r->bad = 1;
        return 0u;
    }
    return r->p[r->off++];
}

static uint16_t rd_u16(cfg_reader_t *r)
{
    uint16_t v;

    if (r->off + 2u > r->n) {
        r->bad = 1;
        r->off = r->n;
        return 0u;
    }
    v = (uint16_t)(((uint16_t)r->p[r->off] << 8) | (uint16_t)r->p[r->off + 1u]);
    r->off += 2u;
    return v;
}

static uint32_t rd_u32(cfg_reader_t *r)
{
    uint32_t v;

    if (r->off + 4u > r->n) {
        r->bad = 1;
        r->off = r->n;
        return 0u;
    }
    v = ((uint32_t)r->p[r->off] << 24)
      | ((uint32_t)r->p[r->off + 1u] << 16)
      | ((uint32_t)r->p[r->off + 2u] << 8)
      |  (uint32_t)r->p[r->off + 3u];
    r->off += 4u;
    return v;
}

static uint32_t be32_at(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
         | ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

static uint16_t be16_at(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

/* ------------------------------------------------------------------
 * 小工具函数
 * ------------------------------------------------------------------ */

static uint16_t cfg_slot_need(uint8_t width)
{
    return (uint16_t)(((uint16_t)width + 3u) / 4u);
}

static int cfg_pp_enabled(const sitdbg_cfg_t *cfg, uint8_t pp_id)
{
    uint16_t i;

    for (i = 0u; i < cfg->point_cnt; ++i) {
        if (cfg->points[i].pp_id == pp_id && cfg->points[i].enable != 0u) {
            return 1;
        }
    }
    return 0;
}

/* 类型 / 宽度一致性：标量类型的 width 必须与 sit_type_width 完全一致；
 * ARRAY/STRUCT 携带的是原始字节数，只受槽容量
 * 约束（TsRuntime.cpp:247 也是同样接受它们的）。 */
static int cfg_type_width_ok(uint8_t type, uint8_t width, uint16_t *need_out)
{
    uint8_t w;

    if (type > (uint8_t)SIT_TYPE_STRUCT || width == 0u) {
        return 0;
    }
    if (type == (uint8_t)SIT_TYPE_ARRAY || type == (uint8_t)SIT_TYPE_STRUCT) {
        if (need_out != NULL) {
            *need_out = cfg_slot_need(width);
        }
        return 1;
    }
    w = sit_type_width(type);
    if (w == 0u || w != width) {
        return 0;
    }
    if (need_out != NULL) {
        *need_out = cfg_slot_need(width);
    }
    return 1;
}

const char *sitdbg_cfg_err_text(sitdbg_cfg_err_t e)
{
    switch (e) {
    case SITDBG_CFG_OK:          return "ok";
    case SITDBG_CFG_E_ARG:       return "arg";
    case SITDBG_CFG_E_TOO_SMALL: return "too_small";
    case SITDBG_CFG_E_MAGIC:     return "bad_magic";
    case SITDBG_CFG_E_VERSION:   return "bad_version";
    case SITDBG_CFG_E_LENGTH:    return "bad_length";
    case SITDBG_CFG_E_CRC:       return "bad_crc";
    case SITDBG_CFG_E_COUNT:     return "bad_count";
    case SITDBG_CFG_E_TRUNCATED: return "truncated";
    case SITDBG_CFG_E_SLOT:      return "bad_slot";
    case SITDBG_CFG_E_GROUP:     return "cross_group";
    case SITDBG_CFG_E_TYPE:      return "bad_type";
    case SITDBG_CFG_E_ADDR:      return "bad_addr";
    case SITDBG_CFG_E_PPID:      return "bad_ppid";
    case SITDBG_CFG_E_TRIGGER:   return "bad_trigger";
    case SITDBG_CFG_E_DUP_ADDR:  return "dup_addr";
    case SITDBG_CFG_E_DUP_PPID:  return "dup_ppid";
    case SITDBG_CFG_E_ACTION_PP: return "action_pp_disabled";
    case SITDBG_CFG_E_RANGE:     return "bad_cycle_range";
    case SITDBG_CFG_E_AMP:       return "bad_amp";
    case SITDBG_CFG_E_GO:        return "bad_gomode";
    default:                     return "unknown";
    }
}

/* ------------------------------------------------------------------
 * 完整校验（不需要 ctx：可直接作用于已解析的镜像）
 * ------------------------------------------------------------------ */

sitdbg_cfg_err_t cfg_validate_all(const sitdbg_cfg_t *cfg)
{
    uint16_t i;
    uint16_t k;
    uint16_t need;
    uint8_t  wocc[(SIT_R3_CAP + 7) / 8];
    uint8_t  vocc[(SIT_R4_CAP + 7) / 8];

    if (cfg == NULL) {
        return SITDBG_CFG_E_ARG;
    }
    if (cfg->point_cnt > (uint16_t)SIT_CFG_PTS_MAX
        || cfg->sample_cnt > (uint16_t)SIT_CFG_SAMPLES_MAX
        || cfg->write_cnt > (uint16_t)SIT_CFG_WRITES_MAX
        || cfg->wave_cnt > (uint16_t)SIT_CFG_WAVES_MAX) {
        return SITDBG_CFG_E_COUNT;
    }
    if (cfg->go_mode > 1u) {
        return SITDBG_CFG_E_GO;
    }

    /* ---- points：id 范围、触发上限、使能集合唯一性 ---- */
    for (i = 0u; i < cfg->point_cnt; ++i) {
        const sitdbg_pp_t *p = &cfg->points[i];

        if (p->pp_id >= (uint8_t)SIT_PP_MAX) {
            return SITDBG_CFG_E_PPID;
        }
        if (p->trigger_cycle > (uint32_t)SIT_DBG_TRIGGER_MAX) {
            return SITDBG_CFG_E_TRIGGER;
        }
        if (p->enable == 0u) {
            continue;
        }
        if (p->addr == 0u) {
            return SITDBG_CFG_E_ADDR;
        }
        for (k = (uint16_t)(i + 1u); k < cfg->point_cnt; ++k) {
            if (cfg->points[k].enable == 0u) {
                continue;
            }
            if (cfg->points[k].pp_id == p->pp_id) {
                return SITDBG_CFG_E_DUP_PPID;
            }
            if (cfg->points[k].addr == p->addr) {
                return SITDBG_CFG_E_DUP_ADDR;
            }
        }
    }

    /* Q-37：心跳记账（hook.c 步骤 ③/⑧）与 on_trigger（步骤 ⑤）已解耦，
     * 不再对首/末使能点施加 trigger_cycle <= 1 拒载。 */

    /* ---- samples：只做格式校验；cpu_id 归属与 pp 使能检查在过滤后完成 ---- */
    for (i = 0u; i < cfg->sample_cnt; ++i) {
        const sitdbg_sample_t *s = &cfg->samples[i];

        need = 0u;
        if (cfg_type_width_ok(s->type, s->width, &need) == 0) {
            return SITDBG_CFG_E_TYPE;
        }
        if (s->addr == 0u) {
            return SITDBG_CFG_E_ADDR;
        }
        if (s->pp_id >= (uint8_t)SIT_PP_MAX) {
            return SITDBG_CFG_E_PPID;
        }
        if (need == 0u || need > (uint16_t)SIT_R2_CAP
            || (uint32_t)s->slot > (uint32_t)SIT_R2_CAP - (uint32_t)need) {
            return SITDBG_CFG_E_SLOT;
        }
        if ((uint32_t)s->slot / (uint32_t)SIT_GROUP_WORDS_MAX
            != ((uint32_t)s->slot + (uint32_t)need - 1u)
               / (uint32_t)SIT_GROUP_WORDS_MAX) {
            return SITDBG_CFG_E_GROUP;
        }
    }

    /* ---- writes ---- */
    memset(wocc, 0, sizeof(wocc));
    for (i = 0u; i < cfg->write_cnt; ++i) {
        const sitdbg_write_t *w = &cfg->writes[i];

        if (w->addr == 0u) {
            return SITDBG_CFG_E_ADDR;
        }
        if (cfg_type_width_ok(w->type, w->width, &need) == 0 || need > 1u) {
            return SITDBG_CFG_E_TYPE;
        }
        if (w->start_cycle > w->end_cycle) {
            return SITDBG_CFG_E_RANGE;
        }
        if (w->pp_id >= (uint8_t)SIT_PP_MAX) {
            return SITDBG_CFG_E_PPID;
        }
        if (cfg_pp_enabled(cfg, w->pp_id) == 0) {
            return SITDBG_CFG_E_ACTION_PP;
        }
        if (w->slot >= (uint16_t)SIT_R3_CAP) {
            return SITDBG_CFG_E_SLOT;
        }
        if ((wocc[w->slot >> 3] & (uint8_t)(1u << (w->slot & 7u))) != 0u) {
            return SITDBG_CFG_E_SLOT;
        }
        wocc[w->slot >> 3] =
            (uint8_t)(wocc[w->slot >> 3] | (uint8_t)(1u << (w->slot & 7u)));
    }

    /* ---- waves ---- */
    memset(vocc, 0, sizeof(vocc));
    for (i = 0u; i < cfg->wave_cnt; ++i) {
        const sitdbg_wave_t *w = &cfg->waves[i];

        if (w->target_addr == 0u) {
            return SITDBG_CFG_E_ADDR;
        }
        if (w->wave_type < (uint8_t)SITDBG_WAVE_STEP
            || w->wave_type > (uint8_t)SITDBG_WAVE_SWEEP
            || w->inject_mode > 1u) {
            return SITDBG_CFG_E_TYPE;
        }
        if (cfg_type_width_ok(w->target_type, w->target_width, &need) == 0
            || need > 1u) {
            return SITDBG_CFG_E_TYPE;
        }
        if (w->start_cycle > w->end_cycle) {
            return SITDBG_CFG_E_RANGE;
        }
        if (w->amp == 0u) {
            return SITDBG_CFG_E_AMP;
        }
        if (w->pp_id >= (uint8_t)SIT_PP_MAX) {
            return SITDBG_CFG_E_PPID;
        }
        if (cfg_pp_enabled(cfg, w->pp_id) == 0) {
            return SITDBG_CFG_E_ACTION_PP;
        }
        if (w->slot >= (uint16_t)SIT_R4_CAP) {
            return SITDBG_CFG_E_SLOT;
        }
        if ((vocc[w->slot >> 3] & (uint8_t)(1u << (w->slot & 7u))) != 0u) {
            return SITDBG_CFG_E_SLOT;
        }
        vocc[w->slot >> 3] =
            (uint8_t)(vocc[w->slot >> 3] | (uint8_t)(1u << (w->slot & 7u)));
    }

    return SITDBG_CFG_OK;
}

/* ------------------------------------------------------------------
 * 解析
 * ------------------------------------------------------------------ */

static sitdbg_cfg_err_t cfg_parse_payload(cfg_reader_t *r, sitdbg_cfg_t *cfg)
{
    uint32_t cnt;
    uint32_t i;

    /* ---- points ---- */
    cnt = (uint32_t)rd_u8(r);
    if (r->bad != 0) {
        return SITDBG_CFG_E_TRUNCATED;
    }
    if (cnt > (uint32_t)SIT_CFG_PTS_MAX) {
        return SITDBG_CFG_E_COUNT;
    }
    cfg->point_cnt = (uint16_t)cnt;
    for (i = 0u; i < cnt; ++i) {
        sitdbg_pp_t *p = &cfg->points[i];

        p->pp_id = rd_u8(r);
        p->addr = rd_u32(r);
        p->enable = (uint8_t)((rd_u8(r) != 0u) ? 1u : 0u);
        p->prio = rd_u8(r);
        p->trigger_cycle = rd_u32(r);
        p->duty_mask = rd_u8(r);
    }
    if (r->bad != 0) {
        return SITDBG_CFG_E_TRUNCATED;
    }

    /* ---- samples ---- */
    cnt = (uint32_t)rd_u16(r);
    if (r->bad != 0) {
        return SITDBG_CFG_E_TRUNCATED;
    }
    if (cnt > (uint32_t)SIT_CFG_SAMPLES_MAX) {
        return SITDBG_CFG_E_COUNT;
    }
    cfg->sample_cnt = (uint16_t)cnt;
    for (i = 0u; i < cnt; ++i) {
        sitdbg_sample_t *s = &cfg->samples[i];

        s->var_id = rd_u32(r);
        s->addr = rd_u32(r);
        s->type = rd_u8(r);
        s->width = rd_u8(r);
        s->cpu_id = rd_u8(r);
        s->pp_id = rd_u8(r);
        s->slot = rd_u16(r);
    }
    if (r->bad != 0) {
        return SITDBG_CFG_E_TRUNCATED;
    }

    /* ---- writes ---- */
    cnt = (uint32_t)rd_u16(r);
    if (r->bad != 0) {
        return SITDBG_CFG_E_TRUNCATED;
    }
    if (cnt > (uint32_t)SIT_CFG_WRITES_MAX) {
        return SITDBG_CFG_E_COUNT;
    }
    cfg->write_cnt = (uint16_t)cnt;
    for (i = 0u; i < cnt; ++i) {
        sitdbg_write_t *w = &cfg->writes[i];

        w->addr = rd_u32(r);
        w->type = rd_u8(r);
        w->width = rd_u8(r);
        w->target = rd_u32(r);
        w->start_cycle = rd_u32(r);
        w->end_cycle = rd_u32(r);
        w->pp_id = rd_u8(r);
        w->slot = rd_u16(r);
    }
    if (r->bad != 0) {
        return SITDBG_CFG_E_TRUNCATED;
    }

    /* ---- waves ---- */
    cnt = (uint32_t)rd_u16(r);
    if (r->bad != 0) {
        return SITDBG_CFG_E_TRUNCATED;
    }
    if (cnt > (uint32_t)SIT_CFG_WAVES_MAX) {
        return SITDBG_CFG_E_COUNT;
    }
    cfg->wave_cnt = (uint16_t)cnt;
    for (i = 0u; i < cnt; ++i) {
        sitdbg_wave_t *w = &cfg->waves[i];

        w->wave_type = rd_u8(r);
        w->target_type = rd_u8(r);
        w->target_width = rd_u8(r);
        w->amp = rd_u32(r);
        w->freq = rd_u32(r);
        w->freq_end = rd_u32(r);
        w->start_cycle = rd_u32(r);
        w->end_cycle = rd_u32(r);
        w->target_addr = rd_u32(r);
        w->inject_mode = rd_u8(r);
        w->pp_id = rd_u8(r);
        w->slot = rd_u16(r);
    }
    if (r->bad != 0) {
        return SITDBG_CFG_E_TRUNCATED;
    }

    cfg->go_mode = rd_u8(r);
    cfg->auto_go_cycle = rd_u32(r);
    if (r->bad != 0) {
        return SITDBG_CFG_E_TRUNCATED;
    }
    if (r->off != r->n) {
        return SITDBG_CFG_E_LENGTH;          /* 尾部残留多余字节 */
    }

    return SITDBG_CFG_OK;
}

sitdbg_cfg_err_t cfg_parse_blob(sitdbg_ctx_t *ctx, const uint8_t *blob,
                                uint32_t len)
{
    cfg_reader_t r;
    sitdbg_cfg_err_t e;
    uint16_t payload_len;
    uint16_t crc_calc;
    uint16_t crc_wire;
    uint16_t i;
    uint16_t kept;
    uint8_t  occ[(SIT_R2_CAP + 7) / 8];

    if (ctx == NULL || blob == NULL || len == 0u) {
        return SITDBG_CFG_E_ARG;
    }

    memset(&ctx->cfg, 0, sizeof(ctx->cfg));

    if (len < (uint32_t)SIT_CFG_HEAD_LEN + 2u) {
        return SITDBG_CFG_E_TOO_SMALL;
    }
    if (be32_at(blob + SIT_CFG_OFF_MAGIC) != (uint32_t)SIT_CFG_MAGIC) {
        return SITDBG_CFG_E_MAGIC;
    }
    if (be16_at(blob + SIT_CFG_OFF_VERSION) != (uint16_t)SIT_CFG_VERSION) {
        return SITDBG_CFG_E_VERSION;
    }
    payload_len = be16_at(blob + SIT_CFG_OFF_PAYLOAD_LEN);
    if ((uint32_t)payload_len > (uint32_t)SIT_CFG_MAX_LEN
        || (uint32_t)payload_len + (uint32_t)SIT_CFG_HEAD_LEN + 2u != len) {
        return SITDBG_CFG_E_LENGTH;
    }
    ctx->cfg.seq = be32_at(blob + SIT_CFG_OFF_SEQ);   /* 后续出错时仍可上报 */

    crc_wire = be16_at(blob + SIT_CFG_HEAD_LEN + payload_len);
    crc_calc = crc16_ccitt(blob, (size_t)SIT_CFG_HEAD_LEN + (size_t)payload_len);
    if (crc_wire != crc_calc) {
        return SITDBG_CFG_E_CRC;
    }

    rd_init(&r, blob + SIT_CFG_HEAD_LEN, (uint32_t)payload_len);
    e = cfg_parse_payload(&r, &ctx->cfg);
    if (e != SITDBG_CFG_OK) {
        return e;
    }

    e = cfg_validate_all(&ctx->cfg);
    if (e != SITDBG_CFG_OK) {
        return e;
    }

    /* ---- 归属过滤：只保留本 CPU 的采样项 ---- */
    memset(occ, 0, sizeof(occ));
    kept = 0u;
    for (i = 0u; i < ctx->cfg.sample_cnt; ++i) {
        const sitdbg_sample_t s = ctx->cfg.samples[i];

        if (s.cpu_id != ctx->init.cpu_id) {
            ++ctx->cfg.sample_rejected;
            continue;
        }
        if (cfg_pp_enabled(&ctx->cfg, s.pp_id) == 0) {
            return SITDBG_CFG_E_ACTION_PP;   /* 本机采样引用了未使能的点（Q-20） */
        }

        {
            const uint16_t need = cfg_slot_need(s.width);
            uint16_t k;
            int clash = 0;

            for (k = 0u; k < need; ++k) {
                const uint16_t bit = (uint16_t)(s.slot + k);
                if ((occ[bit >> 3] & (uint8_t)(1u << (bit & 7u))) != 0u) {
                    clash = 1;
                    break;
                }
            }
            if (clash != 0) {
                return SITDBG_CFG_E_SLOT;   /* 本机槽位重叠：整块拒绝 */
            }
            for (k = 0u; k < need; ++k) {
                const uint16_t bit = (uint16_t)(s.slot + k);
                occ[bit >> 3] = (uint8_t)(occ[bit >> 3] | (uint8_t)(1u << (bit & 7u)));
            }
        }

        ctx->cfg.samples[kept] = s;
        ++kept;
    }
    ctx->cfg.sample_cnt = kept;

    ctx->cfg.loaded = 1u;
    ctx->cfg.valid = 1u;
    return SITDBG_CFG_OK;
}

/* ------------------------------------------------------------------
 * 组表 + 槽映射（2.10.11）
 * ------------------------------------------------------------------ */

int cfg_build_group_table(sitdbg_ctx_t *ctx)
{
    uint32_t max_end = 0u;
    uint16_t i;
    uint16_t g;

    if (ctx == NULL) {
        return SITDBG_E_PARAM;
    }

    ctx->disp.group_size = (uint16_t)SIT_GROUP_WORDS_MAX;
    ctx->disp.group_cnt = 0u;
    ctx->disp.max_end = 0u;
    for (i = 0u; i < (uint16_t)SIT_R2_CAP; ++i) {
        ctx->disp.slot_map[i] = -1;
    }
    for (i = 0u; i < (uint16_t)SIT_GROUP_MAX; ++i) {
        ctx->disp.groups[i].first_slot = 0u;
        ctx->disp.groups[i].count = 0u;
    }

    /* 1) 在保留的采样项中求最高占用槽 */
    for (i = 0u; i < ctx->cfg.sample_cnt; ++i) {
        const uint32_t end = (uint32_t)ctx->cfg.samples[i].slot
                           + (uint32_t)cfg_slot_need(ctx->cfg.samples[i].width);
        if (end > max_end) {
            max_end = end;
        }
    }
    ctx->disp.max_end = (uint16_t)max_end;

    /* 2) 组数与区间：每包 G = 14 个字 */
    if (max_end > 0u) {
        const uint32_t gcnt =
            (max_end + (uint32_t)SIT_GROUP_WORDS_MAX - 1u) / (uint32_t)SIT_GROUP_WORDS_MAX;
        if (gcnt > (uint32_t)SIT_GROUP_MAX) {
            return SITDBG_E_PARAM;
        }
        ctx->disp.group_cnt = (uint16_t)gcnt;
        for (g = 0u; g < (uint16_t)gcnt; ++g) {
            const uint32_t first = (uint32_t)g * (uint32_t)SIT_GROUP_WORDS_MAX;
            const uint32_t remain = max_end - first;
            ctx->disp.groups[g].first_slot = (uint16_t)first;
            ctx->disp.groups[g].count =
                (uint16_t)((remain > (uint32_t)SIT_GROUP_WORDS_MAX)
                           ? (uint32_t)SIT_GROUP_WORDS_MAX : remain);
        }
    }

    /* 3) slot -> samples 下标，空洞保持 -1 */
    for (i = 0u; i < ctx->cfg.sample_cnt; ++i) {
        const uint16_t need = cfg_slot_need(ctx->cfg.samples[i].width);
        uint16_t k;

        for (k = 0u; k < need; ++k) {
            ctx->disp.slot_map[ctx->cfg.samples[i].slot + k] = (int16_t)i;
        }
    }

    return SITDBG_OK;
}

/* ------------------------------------------------------------------
 * 分发表（PpEntry + 三张扁平动作表）
 * ------------------------------------------------------------------ */

int cfg_build_dispatch_table(sitdbg_ctx_t *ctx)
{
    uint16_t cur[ACT_KIND_CNT][SIT_PP_MAX];
    uint16_t run[ACT_KIND_CNT];
    uint16_t i;
    uint8_t  pp;
    uint8_t  k;

    if (ctx == NULL) {
        return SITDBG_E_PARAM;
    }

/* PpEntry 承载两类状态：表区间（在此构建）和
 * 注册结果（由 early_init 第 3 步设置，必须在本调用后
 * 存活）。这里只清区间。 */
    for (pp = 0u; pp < (uint8_t)SIT_PP_MAX; ++pp) {
        for (k = 0u; k < (uint8_t)ACT_KIND_CNT; ++k) {
            ctx->disp.pp[pp].first[k] = 0u;
            ctx->disp.pp[pp].count[k] = 0u;
        }
        ctx->disp.pp[pp].pp_id = pp;
    }
    memset(&ctx->disp.sample_act, 0, sizeof(ctx->disp.sample_act));
    memset(&ctx->disp.write_act, 0, sizeof(ctx->disp.write_act));
    memset(&ctx->disp.inject_act, 0, sizeof(ctx->disp.inject_act));
    ctx->disp.sample_act_cnt = 0u;
    ctx->disp.write_act_cnt = 0u;
    ctx->disp.inject_act_cnt = 0u;

/* 1) 按 pp_id 与动作种类计数 —— 未注册点的动作在此丢弃
 * （2.5 第 4 步：“未注册点的动作被移除”），
 * 这样钩子路径永远不会遍历一个不可能触发的表项。 */
    for (i = 0u; i < ctx->cfg.sample_cnt; ++i) {
        const uint8_t p = ctx->cfg.samples[i].pp_id;
        if (ctx->disp.pp[p].registered != 0u) {
            ++ctx->disp.pp[p].count[ACT_SAMPLE];
        }
    }
    for (i = 0u; i < ctx->cfg.write_cnt; ++i) {
        const uint8_t p = ctx->cfg.writes[i].pp_id;
        if (ctx->disp.pp[p].registered != 0u) {
            ++ctx->disp.pp[p].count[ACT_WRITE];
        }
    }
    for (i = 0u; i < ctx->cfg.wave_cnt; ++i) {
        const uint8_t p = ctx->cfg.waves[i].pp_id;
        if (ctx->disp.pp[p].registered != 0u) {
            ++ctx->disp.pp[p].count[ACT_INJECT];
        }
    }

    /* 2) 各扁平表内的累计起始偏移 */
    for (k = 0u; k < (uint8_t)ACT_KIND_CNT; ++k) {
        uint16_t total = 0u;
        for (pp = 0u; pp < (uint8_t)SIT_PP_MAX; ++pp) {
            ctx->disp.pp[pp].first[k] = total;
            cur[k][pp] = total;
            total = (uint16_t)(total + ctx->disp.pp[pp].count[k]);
        }
        run[k] = total;
    }
    ctx->disp.sample_act_cnt = run[ACT_SAMPLE];
    ctx->disp.write_act_cnt = run[ACT_WRITE];
    ctx->disp.inject_act_cnt = run[ACT_INJECT];

    /* 3) 填充扁平表，按 pp_id 分组 */
    for (i = 0u; i < ctx->cfg.sample_cnt; ++i) {
        const sitdbg_sample_t *s = &ctx->cfg.samples[i];
        sitdbg_act_t *a;

        if (ctx->disp.pp[s->pp_id].registered == 0u) {
            continue;
        }
        a = &ctx->disp.sample_act[cur[ACT_SAMPLE][s->pp_id]++];
        a->idx = i;
        a->slot = s->slot;
        a->width = s->width;
        a->type = s->type;
        a->pp_id = s->pp_id;
    }
    for (i = 0u; i < ctx->cfg.write_cnt; ++i) {
        const sitdbg_write_t *w = &ctx->cfg.writes[i];
        sitdbg_act_t *a;

        if (ctx->disp.pp[w->pp_id].registered == 0u) {
            continue;
        }
        a = &ctx->disp.write_act[cur[ACT_WRITE][w->pp_id]++];
        a->idx = i;
        a->slot = w->slot;
        a->width = w->width;
        a->type = w->type;
        a->pp_id = w->pp_id;
    }
    for (i = 0u; i < ctx->cfg.wave_cnt; ++i) {
        const sitdbg_wave_t *w = &ctx->cfg.waves[i];
        sitdbg_act_t *a;

        if (ctx->disp.pp[w->pp_id].registered == 0u) {
            continue;
        }
        a = &ctx->disp.inject_act[cur[ACT_INJECT][w->pp_id]++];
        a->idx = i;
        a->slot = w->slot;
        a->width = w->target_width;
        a->type = w->target_type;
        a->pp_id = w->pp_id;
    }

    /* 4) 每个点的 duty 掩码（19a-2 的 run_actions 使用） */
    for (i = 0u; i < ctx->cfg.point_cnt; ++i) {
        const sitdbg_pp_t *p = &ctx->cfg.points[i];
        ctx->disp.pp[p->pp_id].duty_mask = p->duty_mask;
    }

    return SITDBG_OK;
}
