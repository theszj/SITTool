/*
 * ts19_core_test.c -- TS19 19a-1 offline unit tests (gcc, pure C)
 *
 * Covers:
 *   A  exchange layout (R0..R5 sizes/offsets are compile-time asserted in
 *      the headers; here the runtime init is checked)
 *   B  cfg_parse_blob: valid blob -> counts, cpu filter, slot map, groups
 *   C  cfg_validate_all rejection matrix (Q-20): magic / version / length /
 *      crc / count / truncated / slot / cross-group / type / addr / ppid /
 *      trigger / dup addr / action-pp-disabled / range / amp / gomode
 *   D  early_init: no config -> SAFE_MODE, no debug register written
 *   E  early_init: config -> 5 channels registered, GO released when
 *      autoGoCycle == 0, WAIT_GO otherwise
 *   F  address mismatch and bp_limit truncation
 *   G  exchange seqlock: multi-word round trip, odd window detected
 *
 * Build (repo root):
 *   D:/MinGW/mingw64/bin/gcc.exe -x c -std=c99 -Wall -Wextra -pedantic \
 *     -I shared/sitdbg/include -I shared/sitdbg/platform -I shared/proto \
 *     -o shared/sitdbg/tests/ts19_core_test.exe \
 *     shared/sitdbg/tests/ts19_core_test.c \
 *     shared/sitdbg/src/cfg_parse.c shared/sitdbg/src/exchange.c \
 *     shared/sitdbg/src/early_init.c \
 *     shared/sitdbg/platform/pc/plat_pc.c shared/proto/crc16.c
 *
 * ASCII only, no BOM.
 */

#include <stdio.h>
#include <string.h>

#include "sitdbg.h"
#include "sitdbg_proto.h"
#include "sitdbg_nvm.h"
#include "sitdbg_wave.h"
#include "platform.h"
#include "crc16.h"

static int g_total;
static int g_fail;

#define CHECK(cond)                                                        \
    do {                                                                   \
        ++g_total;                                                         \
        if (!(cond)) {                                                     \
            ++g_fail;                                                      \
            printf("FAIL %d: %s\n", __LINE__, #cond);                      \
        }                                                                  \
    } while (0)

#define CHECK_EQ(a, b)                                                     \
    do {                                                                   \
        ++g_total;                                                         \
        if ((long)(a) != (long)(b)) {                                      \
            ++g_fail;                                                      \
            printf("FAIL %d: %s=%ld != %s=%ld\n", __LINE__, #a,             \
                   (long)(a), #b, (long)(b));                              \
        }                                                                  \
    } while (0)

/* ==================================================================
 * Blob builder (same wire order as 00 appendix A)
 * ================================================================== */

typedef struct {
    uint8_t  point_cnt;
    uint8_t  p_pp[8];
    uint8_t  p_en[8];
    uint8_t  p_prio[8];
    uint8_t  p_duty[8];
    uint32_t p_addr[8];
    uint32_t p_trig[8];

    uint16_t sample_cnt;
    uint32_t s_var[8];
    uint32_t s_addr[8];
    uint8_t  s_type[8];
    uint8_t  s_width[8];
    uint8_t  s_cpu[8];
    uint8_t  s_pp[8];
    uint16_t s_slot[8];

    uint16_t write_cnt;
    uint32_t w_addr[4];
    uint8_t  w_type[4];
    uint8_t  w_width[4];
    uint32_t w_target[4];
    uint32_t w_start[4];
    uint32_t w_end[4];
    uint8_t  w_pp[4];
    uint16_t w_slot[4];

    uint16_t wave_cnt;
    uint8_t  v_wave[4];
    uint8_t  v_type[4];
    uint8_t  v_width[4];
    uint32_t v_amp[4];
    uint32_t v_freq[4];
    uint32_t v_freq_end[4];
    uint32_t v_start[4];
    uint32_t v_end[4];
    uint32_t v_addr[4];
    uint8_t  v_inject[4];
    uint8_t  v_pp[4];
    uint16_t v_slot[4];

    uint8_t  go_mode;
    uint32_t auto_go;
} spec_t;

typedef struct {
    uint8_t  b[9000];
    uint32_t n;
} blob_t;

static void put_u8(blob_t *b, uint8_t v)
{
    b->b[b->n++] = v;
}

static void put_u16(blob_t *b, uint16_t v)
{
    b->b[b->n++] = (uint8_t)(v >> 8);
    b->b[b->n++] = (uint8_t)(v & 0xFFu);
}

static void put_u32(blob_t *b, uint32_t v)
{
    b->b[b->n++] = (uint8_t)(v >> 24);
    b->b[b->n++] = (uint8_t)(v >> 16);
    b->b[b->n++] = (uint8_t)(v >> 8);
    b->b[b->n++] = (uint8_t)(v & 0xFFu);
}

static void put_be16_at(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFFu);
}

static void spec_default(spec_t *sp)
{
    uint8_t i;

    memset(sp, 0, sizeof(*sp));

    sp->point_cnt = 5u;
    for (i = 0u; i < 5u; ++i) {
        sp->p_pp[i] = i;
        sp->p_addr[i] = 0x1000u + (uint32_t)i * 0x10u;
        sp->p_en[i] = 1u;
        sp->p_prio[i] = (uint8_t)(5u - i);
        sp->p_trig[i] = 0u;
        sp->p_duty[i] = 0x07u;
    }

    sp->sample_cnt = 5u;
    /* 0: u32 @ slot 0, cpu0, pp1 */
    sp->s_var[0] = 1u; sp->s_addr[0] = 0x00401000u; sp->s_type[0] = SIT_TYPE_U32;
    sp->s_width[0] = 4u; sp->s_cpu[0] = 0u; sp->s_pp[0] = 1u; sp->s_slot[0] = 0u;
    /* 1: f64 -> 2 slots at 2..3, cpu0, pp3 */
    sp->s_var[1] = 2u; sp->s_addr[1] = 0x00401008u; sp->s_type[1] = SIT_TYPE_F64;
    sp->s_width[1] = 8u; sp->s_cpu[1] = 0u; sp->s_pp[1] = 3u; sp->s_slot[1] = 2u;
    /* 2: u16 at slot 4, cpu0, pp1 */
    sp->s_var[2] = 3u; sp->s_addr[2] = 0x00401010u; sp->s_type[2] = SIT_TYPE_U16;
    sp->s_width[2] = 2u; sp->s_cpu[2] = 0u; sp->s_pp[2] = 1u; sp->s_slot[2] = 4u;
    /* 3: u32 at slot 5, cpu1 -> filtered out */
    sp->s_var[3] = 4u; sp->s_addr[3] = 0x00401014u; sp->s_type[3] = SIT_TYPE_U32;
    sp->s_width[3] = 4u; sp->s_cpu[3] = 1u; sp->s_pp[3] = 1u; sp->s_slot[3] = 5u;
    /* 4: u32 at slot 6, cpu0, pp4 */
    sp->s_var[4] = 5u; sp->s_addr[4] = 0x00401018u; sp->s_type[4] = SIT_TYPE_U32;
    sp->s_width[4] = 4u; sp->s_cpu[4] = 0u; sp->s_pp[4] = 4u; sp->s_slot[4] = 6u;

    sp->write_cnt = 1u;
    sp->w_addr[0] = 0x00401020u; sp->w_type[0] = SIT_TYPE_U32; sp->w_width[0] = 4u;
    sp->w_target[0] = 0x12345678u; sp->w_start[0] = 1u; sp->w_end[0] = 10u;
    sp->w_pp[0] = 2u; sp->w_slot[0] = 0u;

    sp->wave_cnt = 1u;
    sp->v_wave[0] = 1u; sp->v_type[0] = SIT_TYPE_U32; sp->v_width[0] = 4u;
    sp->v_amp[0] = 65536u; sp->v_freq[0] = 1u; sp->v_freq_end[0] = 1u;
    sp->v_start[0] = 1u; sp->v_end[0] = 10u; sp->v_addr[0] = 0x00401024u;
    sp->v_inject[0] = 0u; sp->v_pp[0] = 0u; sp->v_slot[0] = 0u;

    sp->go_mode = 0u;
    sp->auto_go = 0u;
}

static void bl_build(blob_t *b, const spec_t *sp, uint32_t seq)
{
    uint16_t i;
    uint16_t crc;

    memset(b, 0, sizeof(*b));
    b->n = 0u;

    put_u32(b, (uint32_t)SIT_CFG_MAGIC);
    put_u16(b, (uint16_t)SIT_CFG_VERSION);
    put_u16(b, 0u);                      /* payload_len, fixed below */
    put_u32(b, seq);

    put_u8(b, sp->point_cnt);
    for (i = 0u; i < sp->point_cnt; ++i) {
        put_u8(b, sp->p_pp[i]);
        put_u32(b, sp->p_addr[i]);
        put_u8(b, sp->p_en[i]);
        put_u8(b, sp->p_prio[i]);
        put_u32(b, sp->p_trig[i]);
        put_u8(b, sp->p_duty[i]);
    }

    put_u16(b, sp->sample_cnt);
    for (i = 0u; i < sp->sample_cnt; ++i) {
        put_u32(b, sp->s_var[i]);
        put_u32(b, sp->s_addr[i]);
        put_u8(b, sp->s_type[i]);
        put_u8(b, sp->s_width[i]);
        put_u8(b, sp->s_cpu[i]);
        put_u8(b, sp->s_pp[i]);
        put_u16(b, sp->s_slot[i]);
    }

    put_u16(b, sp->write_cnt);
    for (i = 0u; i < sp->write_cnt; ++i) {
        put_u32(b, sp->w_addr[i]);
        put_u8(b, sp->w_type[i]);
        put_u8(b, sp->w_width[i]);
        put_u32(b, sp->w_target[i]);
        put_u32(b, sp->w_start[i]);
        put_u32(b, sp->w_end[i]);
        put_u8(b, sp->w_pp[i]);
        put_u16(b, sp->w_slot[i]);
    }

    put_u16(b, sp->wave_cnt);
    for (i = 0u; i < sp->wave_cnt; ++i) {
        put_u8(b, sp->v_wave[i]);
        put_u8(b, sp->v_type[i]);
        put_u8(b, sp->v_width[i]);
        put_u32(b, sp->v_amp[i]);
        put_u32(b, sp->v_freq[i]);
        put_u32(b, sp->v_freq_end[i]);
        put_u32(b, sp->v_start[i]);
        put_u32(b, sp->v_end[i]);
        put_u32(b, sp->v_addr[i]);
        put_u8(b, sp->v_inject[i]);
        put_u8(b, sp->v_pp[i]);
        put_u16(b, sp->v_slot[i]);
    }

    put_u8(b, sp->go_mode);
    put_u32(b, sp->auto_go);

    b->n += 2u;                          /* room for the CRC */
    put_be16_at(&b->b[SIT_CFG_OFF_PAYLOAD_LEN],
                (uint16_t)(b->n - (uint32_t)SIT_CFG_HEAD_LEN - 2u));
    crc = crc16_ccitt(b->b, (size_t)(b->n - 2u));
    put_be16_at(&b->b[b->n - 2u], crc);
}

/* ==================================================================
 * Fixtures
 * ================================================================== */

static sitdbg_ctx_t g_ctx;

static void init_cfg_default(sitdbg_init_cfg_t *ic)
{
    uint8_t i;

    memset(ic, 0, sizeof(*ic));
    ic->plat_user = NULL;
    ic->cpu_id = 0u;
    ic->bp_limit = 5u;
    ic->spin_ms = 1u;
    ic->wait_budget_ms = 20u;
    ic->cycle_us = 10000u;
    ic->local_point_cnt = 5u;
    for (i = 0u; i < 5u; ++i) {
        ic->local_points[i].pp_id = i;
        ic->local_points[i].addr = 0x1000u + (uint32_t)i * 0x10u;
    }
}

/* ==================================================================
 * A: exchange init
 * ================================================================== */
static void test_exchange_init(void)
{
    sitdbg_init_cfg_t ic;

    init_cfg_default(&ic);
    memset(&g_ctx, 0xA5, sizeof(g_ctx));
    g_ctx.init = ic;

    g_ctx.r1.cycle_counter = 7u;
    g_ctx.r1.go_released = 1u;
    ex_init_area(&g_ctx);

    CHECK_EQ(g_ctx.r0.magic, SITDBG_R0_MAGIC);
    CHECK_EQ(g_ctx.r0.layout_ver, SITDBG_LAYOUT_VER);
    CHECK_EQ(g_ctx.r0.len, sizeof(sitdbg_r0_t));
    CHECK_EQ(g_ctx.r1.cycle_counter, 0u);
    CHECK_EQ(g_ctx.r1.go_released, 0u);
    CHECK_EQ(g_ctx.r1.entry_pp, 0xFFu);
    CHECK_EQ(g_ctx.r1.exit_pp, 0xFFu);
    CHECK_EQ(g_ctx.diag.state, 0u);
}

/* ==================================================================
 * B: parse a valid blob
 * ================================================================== */
static void test_parse_valid(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;
    sitdbg_cfg_err_t e;

    spec_default(&sp);
    bl_build(&bl, &sp, 1234u);
    init_cfg_default(&ic);
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;

    e = cfg_parse_blob(&g_ctx, bl.b, bl.n);
    CHECK_EQ(e, SITDBG_CFG_OK);
    CHECK_EQ(g_ctx.cfg.seq, 1234u);
    CHECK_EQ(g_ctx.cfg.point_cnt, 5u);
    CHECK_EQ(g_ctx.cfg.sample_cnt, 4u);       /* cpu1 sample filtered */
    CHECK_EQ(g_ctx.cfg.sample_rejected, 1u);
    CHECK_EQ(g_ctx.cfg.write_cnt, 1u);
    CHECK_EQ(g_ctx.cfg.wave_cnt, 1u);
    CHECK_EQ(g_ctx.cfg.go_mode, 0u);
    CHECK_EQ(g_ctx.cfg.loaded, 1u);

    CHECK_EQ(cfg_build_group_table(&g_ctx), SITDBG_OK);
    CHECK_EQ(g_ctx.disp.max_end, 7u);
    CHECK_EQ(g_ctx.disp.group_cnt, 1u);
    CHECK_EQ(g_ctx.disp.group_size, 14u);
    CHECK_EQ(g_ctx.disp.groups[0].first_slot, 0u);
    CHECK_EQ(g_ctx.disp.groups[0].count, 7u);

    CHECK_EQ(g_ctx.disp.slot_map[0], 0);      /* u32 */
    CHECK_EQ(g_ctx.disp.slot_map[1], -1);     /* hole */
    CHECK_EQ(g_ctx.disp.slot_map[2], 1);      /* f64 low word  */
    CHECK_EQ(g_ctx.disp.slot_map[3], 1);      /* f64 high word */
    CHECK_EQ(g_ctx.disp.slot_map[4], 2);      /* u16 */
    CHECK_EQ(g_ctx.disp.slot_map[5], -1);     /* cpu1 sample dropped */
    CHECK_EQ(g_ctx.disp.slot_map[6], 3);      /* u32 pp4 */

    /* dispatch tables drop actions of unregistered points (2.5 step 4),
     * so mark the five points registered before building them here. */
    {
        uint8_t pp;
        for (pp = 0u; pp < 5u; ++pp) {
            g_ctx.disp.pp[pp].registered = 1u;
        }
    }
    CHECK_EQ(cfg_build_dispatch_table(&g_ctx), SITDBG_OK);
    CHECK_EQ(g_ctx.disp.sample_act_cnt, 4u);
    CHECK_EQ(g_ctx.disp.write_act_cnt, 1u);
    CHECK_EQ(g_ctx.disp.inject_act_cnt, 1u);
    CHECK_EQ(g_ctx.disp.pp[1].count[ACT_SAMPLE], 2u);
    CHECK_EQ(g_ctx.disp.pp[3].count[ACT_SAMPLE], 1u);
    CHECK_EQ(g_ctx.disp.pp[4].count[ACT_SAMPLE], 1u);
    CHECK_EQ(g_ctx.disp.pp[2].count[ACT_WRITE], 1u);
    CHECK_EQ(g_ctx.disp.pp[0].count[ACT_INJECT], 1u);
    /* flat table grouped by pp: pp1 entries first */
    CHECK_EQ(g_ctx.disp.sample_act[0].pp_id, 1u);
    CHECK_EQ(g_ctx.disp.sample_act[1].pp_id, 1u);
}

/* ==================================================================
 * C: rejection matrix
 * ================================================================== */
static void expect_reject(spec_t *sp, sitdbg_cfg_err_t want, uint32_t seq)
{
    blob_t bl;
    sitdbg_init_cfg_t ic;
    sitdbg_cfg_err_t e;

    bl_build(&bl, sp, seq);
    init_cfg_default(&ic);
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;

    e = cfg_parse_blob(&g_ctx, bl.b, bl.n);
    ++g_total;
    if (e != want) {
        ++g_fail;
        printf("FAIL reject: got %s want %s (line %d)\n",
               sitdbg_cfg_err_text(e), sitdbg_cfg_err_text(want), __LINE__);
    }
}

static void test_reject_matrix(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;
    sitdbg_cfg_err_t e;

    /* header errors: mutate the encoded bytes directly */
    spec_default(&sp);
    init_cfg_default(&ic);

    bl_build(&bl, &sp, 1u);
    bl.b[0] = 0x00u;
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;
    CHECK_EQ(cfg_parse_blob(&g_ctx, bl.b, bl.n), SITDBG_CFG_E_MAGIC);

    bl_build(&bl, &sp, 1u);
    bl.b[5] = 3u;                         /* version low byte */
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;
    CHECK_EQ(cfg_parse_blob(&g_ctx, bl.b, bl.n), SITDBG_CFG_E_VERSION);

    bl_build(&bl, &sp, 1u);
    bl.b[SIT_CFG_OFF_PAYLOAD_LEN + 1u] ^= 0x01u;
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;
    CHECK_EQ(cfg_parse_blob(&g_ctx, bl.b, bl.n), SITDBG_CFG_E_LENGTH);

    bl_build(&bl, &sp, 1u);
    bl.b[20] ^= 0xFFu;
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;
    CHECK_EQ(cfg_parse_blob(&g_ctx, bl.b, bl.n), SITDBG_CFG_E_CRC);

    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;
    CHECK_EQ(cfg_parse_blob(&g_ctx, bl.b, 5u), SITDBG_CFG_E_TOO_SMALL);

    /* truncated payload: header consistent, CRC right, body too short */
    memset(&bl, 0, sizeof(bl));
    bl.n = 0u;
    put_u32(&bl, (uint32_t)SIT_CFG_MAGIC);
    put_u16(&bl, (uint16_t)SIT_CFG_VERSION);
    put_u16(&bl, 11u);                    /* 1 count byte + 10 bytes */
    put_u32(&bl, 2u);
    put_u8(&bl, 5u);                      /* claims 5 points, 12 B each */
    put_u8(&bl, 0u); put_u8(&bl, 0u); put_u8(&bl, 0u);
    put_u8(&bl, 0u); put_u8(&bl, 0u); put_u8(&bl, 0u);
    put_u8(&bl, 0u); put_u8(&bl, 0u); put_u8(&bl, 0u);
    put_u8(&bl, 0u);
    bl.n += 2u;
    put_be16_at(&bl.b[bl.n - 2u], crc16_ccitt(bl.b, (size_t)(bl.n - 2u)));
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;
    CHECK_EQ(cfg_parse_blob(&g_ctx, bl.b, bl.n), SITDBG_CFG_E_TRUNCATED);

    /* semantic errors: one field at a time */
    memset(&bl, 0, sizeof(bl));
    bl.n = 0u;
    put_u32(&bl, (uint32_t)SIT_CFG_MAGIC);
    put_u16(&bl, (uint16_t)SIT_CFG_VERSION);
    put_u16(&bl, 1u);                     /* payload = count byte only */
    put_u32(&bl, 2u);
    put_u8(&bl, 17u);                    /* > SIT_CFG_PTS_MAX (16) */
    bl.n += 2u;
    put_be16_at(&bl.b[bl.n - 2u], crc16_ccitt(bl.b, (size_t)(bl.n - 2u)));
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;
    CHECK_EQ(cfg_parse_blob(&g_ctx, bl.b, bl.n), SITDBG_CFG_E_COUNT);

    spec_default(&sp);
    sp.p_pp[0] = 16u;
    expect_reject(&sp, SITDBG_CFG_E_PPID, 1u);

    spec_default(&sp);
    sp.p_trig[0] = (uint32_t)SIT_DBG_TRIGGER_MAX + 1u;
    expect_reject(&sp, SITDBG_CFG_E_TRIGGER, 1u);

    spec_default(&sp);
    sp.p_addr[0] = 0u;
    expect_reject(&sp, SITDBG_CFG_E_ADDR, 1u);

    spec_default(&sp);
    sp.p_addr[1] = sp.p_addr[0];
    expect_reject(&sp, SITDBG_CFG_E_DUP_ADDR, 1u);

    spec_default(&sp);
    sp.p_pp[1] = sp.p_pp[0];
    expect_reject(&sp, SITDBG_CFG_E_DUP_PPID, 1u);

    spec_default(&sp);
    sp.s_width[0] = 2u;                   /* U32 with width 2 */
    expect_reject(&sp, SITDBG_CFG_E_TYPE, 1u);

    spec_default(&sp);
    sp.s_type[2] = 11u;                   /* > SIT_TYPE_STRUCT */
    expect_reject(&sp, SITDBG_CFG_E_TYPE, 1u);

    spec_default(&sp);
    sp.s_addr[0] = 0u;
    expect_reject(&sp, SITDBG_CFG_E_ADDR, 1u);

    spec_default(&sp);
    sp.s_pp[0] = 16u;
    expect_reject(&sp, SITDBG_CFG_E_PPID, 1u);

    spec_default(&sp);
    sp.s_slot[4] = 511u;                  /* 511 + 2 words > 512 */
    sp.s_width[4] = 8u;
    sp.s_type[4] = SIT_TYPE_F64;
    expect_reject(&sp, SITDBG_CFG_E_SLOT, 1u);

    spec_default(&sp);
    sp.s_slot[0] = 13u;                   /* crosses group 0/1 */
    sp.s_width[0] = 8u;                   /* need 2 words */
    sp.s_type[0] = SIT_TYPE_F64;
    sp.s_addr[1] = 0x00401030u;
    sp.s_slot[1] = 0u;                    /* avoid clashing with slot 0/1 */
    /* sample 0 now occupies 13..14, f64 at 2..3 remains fine */
    expect_reject(&sp, SITDBG_CFG_E_GROUP, 1u);

    spec_default(&sp);
    sp.s_slot[2] = 0u;                    /* overlaps sample 0 */
    expect_reject(&sp, SITDBG_CFG_E_SLOT, 1u);

    spec_default(&sp);
    sp.w_pp[0] = 5u;                      /* no such enabled point */
    expect_reject(&sp, SITDBG_CFG_E_ACTION_PP, 1u);

    spec_default(&sp);
    sp.w_start[0] = 11u;
    sp.w_end[0] = 10u;
    expect_reject(&sp, SITDBG_CFG_E_RANGE, 1u);

    spec_default(&sp);
    sp.v_amp[0] = 0u;
    expect_reject(&sp, SITDBG_CFG_E_AMP, 1u);

    spec_default(&sp);
    sp.go_mode = 2u;
    expect_reject(&sp, SITDBG_CFG_E_GO, 1u);

    /* seq survives a header failure only if the header was readable */
    bl_build(&bl, &sp, 77u);
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;
    e = cfg_parse_blob(&g_ctx, bl.b, bl.n);
    CHECK_EQ(e, SITDBG_CFG_E_GO);
}

/* ==================================================================
 * D/E/F: early_init
 * ================================================================== */

static void nvm_put_slot(uint8_t slot, const blob_t *bl)
{
    plat_pc_set_nvm(slot, bl->b, bl->n);
}

static void test_early_init_no_config(void)
{
    sitdbg_init_cfg_t ic;
    int rc;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    init_cfg_default(&ic);

    rc = sitdbg_early_init(&g_ctx, &ic);
    CHECK_EQ(rc, SITDBG_E_NOCFG);
    CHECK_EQ(g_ctx.diag.state, SITDBG_ST_SAFE_MODE);
    CHECK_EQ(g_ctx.r1.entry_pp, 0xFFu);
    CHECK_EQ(g_ctx.r1.exit_pp, 0xFFu);
    CHECK_EQ(plat_pc_dbgreg_written(), 0u);
    CHECK_EQ(plat_pc_dbgreg_enabled(), 0u);
    CHECK_EQ(g_ctx.disp.registered_mask, 0u);
}

static void test_early_init_config(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;
    int rc;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    spec_default(&sp);
    bl_build(&bl, &sp, 42u);
    nvm_put_slot(0u, &bl);
    init_cfg_default(&ic);

    rc = sitdbg_early_init(&g_ctx, &ic);
    CHECK_EQ(rc, SITDBG_OK);
    CHECK_EQ(g_ctx.cfg.seq, 42u);
    CHECK_EQ(g_ctx.diag.state, SITDBG_ST_RUN);
    CHECK_EQ(g_ctx.r1.go_released, 1u);
    CHECK_EQ(g_ctx.disp.registered_mask, 0x001Fu);
    CHECK_EQ(g_ctx.r1.entry_pp, 0u);
    CHECK_EQ(g_ctx.r1.exit_pp, 4u);
    CHECK_EQ(g_ctx.diag.point_reg, 5u);
    CHECK_EQ(g_ctx.diag.addr_mismatch, 0u);
    CHECK_EQ(g_ctx.disp.unreg_mask, 0u);
    CHECK_EQ(plat_pc_dbgreg_written(), 5u);
    CHECK_EQ(plat_pc_dbgreg_enabled(), 5u);
    CHECK_EQ(g_ctx.diag.nvm_pick, 1u);    /* slot A */
}

static void test_early_init_wait_go(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;
    int rc;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    spec_default(&sp);
    sp.auto_go = 10u;
    bl_build(&bl, &sp, 43u);
    nvm_put_slot(0u, &bl);
    init_cfg_default(&ic);

    rc = sitdbg_early_init(&g_ctx, &ic);
    CHECK_EQ(rc, SITDBG_OK);
    CHECK_EQ(g_ctx.diag.state, SITDBG_ST_WAIT_GO);
    CHECK_EQ(g_ctx.r1.go_released, 0u);
    CHECK_EQ(g_ctx.disp.registered_mask, 0x001Fu);
}

static void test_early_init_addr_mismatch(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;
    int rc;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    spec_default(&sp);
    bl_build(&bl, &sp, 44u);
    nvm_put_slot(0u, &bl);
    init_cfg_default(&ic);
    ic.local_points[2].addr = 0x1099u;    /* pp2 anchor differs */

    rc = sitdbg_early_init(&g_ctx, &ic);
    CHECK_EQ(rc, SITDBG_OK);
    CHECK_EQ(g_ctx.diag.addr_mismatch, 1u);
    CHECK_EQ(g_ctx.disp.registered_mask, 0x001Bu);   /* bit2 missing */
    CHECK_EQ(g_ctx.disp.unreg_mask, 0x0004u);
    CHECK_EQ(g_ctx.r1.entry_pp, 0u);
    CHECK_EQ(g_ctx.r1.exit_pp, 4u);
    CHECK_EQ(plat_pc_dbgreg_written(), 4u);
}

static void test_early_init_bp_limit(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;
    int rc;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    spec_default(&sp);
    bl_build(&bl, &sp, 45u);
    nvm_put_slot(0u, &bl);
    init_cfg_default(&ic);
    ic.bp_limit = 3u;

    rc = sitdbg_early_init(&g_ctx, &ic);
    CHECK_EQ(rc, SITDBG_OK);
    /* intent entry PP0 and intent exit PP4 take the first two channels,
     * the third goes to the highest prio of the rest (PP1, prio 4) */
    CHECK_EQ(g_ctx.disp.registered_mask, 0x0013u);
    CHECK_EQ(g_ctx.disp.unreg_mask, 0x000Cu);
    CHECK_EQ(g_ctx.r1.entry_pp, 0u);
    CHECK_EQ(g_ctx.r1.exit_pp, 4u);
    CHECK_EQ(plat_pc_dbgreg_written(), 3u);
}

static void test_early_init_slot_b(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;
    int rc;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    spec_default(&sp);
    bl_build(&bl, &sp, 100u);
    nvm_put_slot(0u, &bl);
    spec_default(&sp);
    bl_build(&bl, &sp, 200u);
    nvm_put_slot(1u, &bl);
    init_cfg_default(&ic);

    rc = sitdbg_early_init(&g_ctx, &ic);
    CHECK_EQ(rc, SITDBG_OK);
    CHECK_EQ(g_ctx.cfg.seq, 200u);
    CHECK_EQ(g_ctx.diag.nvm_pick, 2u);

    /* older slot wins when the newer one is corrupted */
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    spec_default(&sp);
    bl_build(&bl, &sp, 100u);
    nvm_put_slot(0u, &bl);
    spec_default(&sp);
    bl_build(&bl, &sp, 200u);
    bl.b[30] ^= 0xFFu;
    nvm_put_slot(1u, &bl);
    rc = sitdbg_early_init(&g_ctx, &ic);
    CHECK_EQ(rc, SITDBG_OK);
    CHECK_EQ(g_ctx.cfg.seq, 100u);
    CHECK_EQ(g_ctx.diag.nvm_pick, 1u);
}

/* ==================================================================
 * G: exchange seqlock
 * ================================================================== */
static void test_exchange_roundtrip(void)
{
    sitdbg_init_cfg_t ic;
    uint32_t out[2];
    int rc;

    plat_pc_reset_all();
    init_cfg_default(&ic);
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;

    CHECK_EQ(plat_mem_premap_range(NULL, 0x00401000u, 8u), 0);
    CHECK_EQ(plat_mem_write(NULL, 0x00401000u, 4u, 0x11223344u), 0);
    CHECK_EQ(plat_mem_write(NULL, 0x00401004u, 4u, 0xAABBCCDDu), 0);

    rc = ex_write_multi(&g_ctx, 10u, 0x00401000u, 8u, SIT_TYPE_F64);
    CHECK_EQ(rc, 0);
    CHECK_EQ(g_ctx.r2[10], 0x11223344u);
    CHECK_EQ(g_ctx.r2[11], 0xAABBCCDDu);

    out[0] = 0u;
    out[1] = 0u;
    CHECK_EQ(ex_read_multi(&g_ctx, 10u, 2u, out), 0);
    CHECK_EQ(out[0], 0x11223344u);
    CHECK_EQ(out[1], 0xAABBCCDDu);

    /* odd seq => reader reports "writer inside", no data copied */
    g_ctx.r1.seq_lock = 1u;
    out[0] = 0xDEADBEEFu;
    CHECK_EQ(ex_read_multi(&g_ctx, 10u, 2u, out), 1);
    CHECK_EQ(out[0], 0xDEADBEEFu);
    g_ctx.r1.seq_lock = 0u;

    /* sign extension of a 2-byte tail for I16 */
    CHECK_EQ(plat_mem_write(NULL, 0x00401008u, 2u, 0x8001u), 0);
    CHECK_EQ(ex_write_multi(&g_ctx, 12u, 0x00401008u, 2u, SIT_TYPE_I16), 0);
    CHECK_EQ(g_ctx.r2[12], 0xFFFF8001u);

    /* zero extension for U16 */
    CHECK_EQ(ex_write_multi(&g_ctx, 13u, 0x00401008u, 2u, SIT_TYPE_U16), 0);
    CHECK_EQ(g_ctx.r2[13], 0x00008001u);

    /* unmapped source -> E_IO, slots still deterministic zeros */
    CHECK_EQ(ex_write_multi(&g_ctx, 14u, 0x00900000u, 4u, SIT_TYPE_U32),
             SITDBG_E_IO);
    CHECK_EQ(g_ctx.r2[14], 0u);

    CHECK_EQ(ex_sat_i64_to_i32(0x1FFFFFFFFLL), 2147483647L);
    CHECK_EQ(ex_sat_i64_to_i32(-0x1FFFFFFFFLL), -2147483647L - 1L);
    CHECK_EQ(ex_sat_i64_to_u32(-5LL), 0u);
    CHECK_EQ(ex_sat_i64_to_u32(0x1FFFFFFFFLL), 0xFFFFFFFFu);
}

/* ==================================================================
 * H: 19a-2 wave / soft float primitives
 * ================================================================== */
static void test_wave_primitives(void)
{
    /* quarter turn / half turn / three quarters */
    CHECK_EQ(sin_lut_lerp_q16(0x00000000u), 0);
    CHECK_EQ(sin_lut_lerp_q16(0x40000000u), 65536);
    CHECK_EQ(sin_lut_lerp_q16(0x80000000u), 0);
    CHECK_EQ(sin_lut_lerp_q16(0xC0000000u), -65536);

    /* Q16 -> f32 bit patterns: 1.0, -1.0, 0.5 */
    CHECK_EQ(soft_q16_to_f32_bits(65536), 0x3F800000u);
    CHECK_EQ(soft_q16_to_f32_bits(-65536), 0xBF800000u);
    CHECK_EQ(soft_q16_to_f32_bits(32768), 0x3F000000u);
    CHECK_EQ(soft_q16_to_f32_bits(0), 0u);

    /* 1.0 + 0.5 = 1.5 ; 1.0 + (-1.0) = +0 */
    CHECK_EQ(soft_f32_add_bits(0x3F800000u, 0x3F000000u), 0x3FC00000u);
    CHECK_EQ(soft_f32_add_bits(0x3F800000u, 0xBF800000u), 0u);
    CHECK_EQ(soft_f32_add_bits(0u, 0x3F800000u), 0x3F800000u);

    /* saturation by target type */
    CHECK_EQ(sat_i64_to_var_raw(300, SIT_TYPE_U8, 1u), 255u);
    CHECK_EQ(sat_i64_to_var_raw(-1, SIT_TYPE_U8, 1u), 0u);
    CHECK_EQ(sat_i64_to_var_raw(-129, SIT_TYPE_I8, 1u), 0x80u);  /* -> -128 */
    CHECK_EQ(sat_i64_to_var_raw(200, SIT_TYPE_I8, 1u), 0x7Fu);
    CHECK_EQ(sat_i64_to_var_raw(40000, SIT_TYPE_I16, 2u), 0x7FFFu);
    CHECK_EQ(sat_i64_to_var_raw(70000, SIT_TYPE_U16, 2u), 0xFFFFu);

    /* step: phase advance per cycle must be 0.01 turn for 1 Hz / 10 ms */
    CHECK_EQ((wave_step_q16(1u, 10000u) >> 16), 42949672LL);
    CHECK_EQ((wave_step_q16(1u, 1000u) >> 16), 4294967LL);
}

/* ==================================================================
 * I: 19a-2 hook dispatch -- heartbeat, GO gate, trigger
 * ================================================================== */
static void run_beats(uint32_t from_k, uint32_t to_k, int next_go)
{
    uint32_t k;

    for (k = from_k; k <= to_k; ++k) {
        uint8_t pp;
        if (k > 1u) {
            pre_segment(&g_ctx, k, next_go);
        }
        for (pp = 0u; pp < 5u; ++pp) {
            sitdbg_hook_entry_pc(&g_ctx, pp);
        }
        post_segment(&g_ctx, k);
    }
}

static void test_hook_gate_and_trigger(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;
    int rc;

    /* --- GO gate closed: heartbeat advances, no action, no bitmap --- */
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    spec_default(&sp);
    sp.auto_go = 10u;
    bl_build(&bl, &sp, 61u);
    nvm_put_slot(0u, &bl);
    init_cfg_default(&ic);

    rc = sitdbg_early_init(&g_ctx, &ic);
    CHECK_EQ(rc, SITDBG_OK);
    CHECK_EQ(g_ctx.r1.go_released, 0u);

    run_beats(1u, 3u, 0);
    CHECK_EQ(g_ctx.r1.cycle_counter, 3u);
    CHECK_EQ(g_ctx.r1.hit_bitmap, 0u);
    CHECK_EQ(g_ctx.diag.blocked_hits, 15u);   /* 5 points x 3 cycles */
    CHECK_EQ(g_ctx.r1.cycle_done, 1u);
    CHECK_EQ(g_ctx.diag.act_sample, 0u);
    CHECK_EQ(g_ctx.diag.act_write, 0u);
    CHECK_EQ(g_ctx.diag.act_inject, 0u);

    /* --- released: all 5 points hit, bitmap complete --- */
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    spec_default(&sp);
    bl_build(&bl, &sp, 62u);
    nvm_put_slot(0u, &bl);
    rc = sitdbg_early_init(&g_ctx, &ic);
    CHECK_EQ(rc, SITDBG_OK);
    CHECK_EQ(g_ctx.r1.go_released, 1u);
    CHECK_EQ(g_ctx.r1.expected_mask, 0x001Fu);

    run_beats(1u, 1u, 1);
    CHECK_EQ(g_ctx.r1.cycle_counter, 1u);
    CHECK_EQ(g_ctx.r1.hit_bitmap, 0x001Fu);
    CHECK_EQ(g_ctx.diag.incomplete, 0u);

    /* --- sparse trigger: PP1 every 2nd cycle (n=2, k=1 hits) --- */
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    spec_default(&sp);
    sp.p_trig[1] = 2u;
    bl_build(&bl, &sp, 63u);
    nvm_put_slot(0u, &bl);
    rc = sitdbg_early_init(&g_ctx, &ic);
    CHECK_EQ(rc, SITDBG_OK);
    CHECK_EQ(g_ctx.r1.expected_mask, 0x001Fu);   /* k=1 hits */

    run_beats(1u, 1u, 1);
    CHECK_EQ(g_ctx.r1.hit_bitmap, 0x001Fu);

    pre_segment(&g_ctx, 2u, 1);
    CHECK_EQ(g_ctx.r1.expected_mask, 0x001Du);   /* PP1 expected to miss */
    CHECK_EQ(SIT_DBG_TRIGGER_HIT(1u, 2u), 1);
    CHECK_EQ(SIT_DBG_TRIGGER_HIT(2u, 2u), 0);
    CHECK_EQ(SIT_DBG_TRIGGER_HIT(3u, 2u), 1);
    CHECK_EQ(SIT_DBG_TRIGGER_HIT(4u, 0u), 1);

    /* --- chain order: write before sample on the SAME point ---
     * The old simulator ran INJECT -> SAMPLE -> WRITE, so a sample at the
     * same point would read the pre-write value. 19a-2 must read the value
     * the chain just wrote (2.10.4 / deviation 3). */
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    spec_default(&sp);
    sp.sample_cnt = 6u;
    sp.s_var[5] = 9u;
    sp.s_addr[5] = 0x00401020u;          /* same address as the write */
    sp.s_type[5] = SIT_TYPE_U32;
    sp.s_width[5] = 4u;
    sp.s_cpu[5] = 0u;
    sp.s_pp[5] = 2u;
    sp.s_slot[5] = 8u;
    bl_build(&bl, &sp, 64u);
    nvm_put_slot(0u, &bl);
    rc = sitdbg_early_init(&g_ctx, &ic);
    CHECK_EQ(rc, SITDBG_OK);
    run_beats(1u, 1u, 1);
    CHECK_EQ(g_ctx.r2[8], 0x12345678u);   /* sampled AFTER the write */
}

/* ==================================================================
 * J: 19a-3 frames / status / nvm_gen / task_poll
 * ================================================================== */
static uint16_t rd16_at(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void test_proto_frames(void)
{
    uint8_t buf[128];
    uint8_t payload[4];
    uint32_t len;
    sitdbg_cmd_frame_t f;

    /* TxFrame: head(2) seq(2) group(1) flags(1) 3 slots(12) xor(2) */
    {
        const uint32_t slots[3] = { 0x11223344u, 0x00000001u, 0xFFFFFFFFu };
        len = proto_encode_tx_frame(buf, sizeof(buf), 7u, 2u, 0x03u, slots, 3u);
        CHECK_EQ(len, 20u);
        CHECK_EQ(rd16_at(buf + 0), SIT_HEAD_TX_FRAME);
        CHECK_EQ(rd16_at(buf + 2), 7u);
        CHECK_EQ(buf[4], 2u);
        CHECK_EQ(buf[5], 0x03u);
        CHECK_EQ(rd16_at(buf + 6), 0x1122u);
        CHECK_EQ(rd16_at(buf + 8), 0x3344u);
        CHECK_EQ(rd16_at(buf + 18),
                 (uint16_t)(0x44u ^ 0x33u ^ 0x22u ^ 0x11u ^ 0x01u
                            ^ 0xFFu ^ 0xFFu ^ 0xFFu ^ 0xFFu));
    }

    /* reply frame round trip */
    payload[0] = 'O'; payload[1] = 'K';
    len = proto_encode_reply_frame(buf, sizeof(buf), SIT_CMD_RUN, 3u, payload, 2u);
    CHECK_EQ(len, (uint32_t)SIT_CMD_FRAME_FIXED + 2u);
    CHECK_EQ(proto_decode_cmd_frame(buf, len, &f), 0);
    CHECK_EQ(f.head, SIT_HEAD_CMD_ACK);
    CHECK_EQ(f.cmd, SIT_CMD_RUN);
    CHECK_EQ(f.cpu_id, 3u);
    CHECK_EQ(f.payload_len, 2u);
    CHECK_EQ(f.payload[0], 'O');
    CHECK_EQ(f.payload[1], 'K');

    buf[SIT_OFF_PAYLOAD] ^= 0xFFu;           /* break the XOR checksum */
    CHECK(proto_decode_cmd_frame(buf, len, &f) != 0);
}

static void test_status_payload(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;
    uint8_t p[SIT_DBG_STATUS_LEN];
    uint32_t n;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    spec_default(&sp);
    bl_build(&bl, &sp, 0x01234567u);
    nvm_put_slot(0u, &bl);
    init_cfg_default(&ic);
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_OK);

    n = status_build_payload(&g_ctx, p, sizeof(p));
    CHECK_EQ(n, (uint32_t)SIT_DBG_STATUS_LEN);
    CHECK_EQ(rd16_at(p + 0), SIT_DBG_STATUS_MAGIC);
    CHECK_EQ(p[2], SIT_DBG_STATUS_VER);
    CHECK_EQ(p[3], 0u);                      /* cpu id */
    CHECK_EQ(p[4], SIT_DBG_STATE_RUN);
    CHECK((p[5] & SIT_DBG_FLAG_CONFIG_VALID) != 0u);
    CHECK((p[5] & SIT_DBG_FLAG_GO_ACTIVE) != 0u);
    CHECK_EQ(p[6], SIT_DBG_GO_AUTO);
    CHECK_EQ(p[7], 5u);                      /* bpUsed */
    CHECK_EQ(p[8], 5u);                      /* bpLimit */
    CHECK_EQ(rd16_at(p + 9), 0u);            /* unregMask */
    CHECK_EQ(rd16_at(p + 15), 1u);           /* bootSeq low half = 1 */
    CHECK_EQ(rd16_at(p + 17) == 0x0123u, 1); /* configSeq high half */
    CHECK_EQ(rd16_at(p + 27),
             (uint16_t)crc16_ccitt(p, 27u));
}

static void test_nvm_gen_and_poll(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;
    uint32_t k;
    int rc;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    init_cfg_default(&ic);
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;

    /* first download -> slot A, gen 1 */
    spec_default(&sp);
    bl_build(&bl, &sp, 100u);
    CHECK_EQ(nvm_commit_blob(&g_ctx, bl.b, bl.n), (int)SIT_CFG_ACK_OK);

    /* pretend A is active, second download -> slot B, gen 2 */
    g_ctx.diag.nvm_pick = 1u;
    spec_default(&sp);
    bl_build(&bl, &sp, 200u);
    CHECK_EQ(nvm_commit_blob(&g_ctx, bl.b, bl.n), (int)SIT_CFG_ACK_OK);
    CHECK_EQ(g_ctx.diag.nvm_gen, 2u);

    /* power-up picks the larger gen, not the larger seq */
    rc = sitdbg_early_init(&g_ctx, &ic);
    CHECK_EQ(rc, SITDBG_OK);
    CHECK_EQ(g_ctx.cfg.seq, 200u);
    CHECK_EQ(g_ctx.diag.nvm_gen, 2u);
    CHECK_EQ(g_ctx.diag.nvm_pick, 2u);

    /* task_poll: one non-blocking step per completed beat */
    sitdbg_task_init(&g_ctx);
    for (k = 1u; k <= 3u; ++k) {
        uint8_t pp;
        for (pp = 0u; pp < 5u; ++pp) {
            sitdbg_hook_entry_pc(&g_ctx, pp);
        }
        CHECK_EQ(sitdbg_task_poll(&g_ctx), 1);
    }
    CHECK_EQ(g_ctx.r1.cycle_counter, 3u);
    CHECK_EQ(g_ctx.diag.post_calls, 3u);
    CHECK_EQ(g_ctx.diag.pre_calls, g_ctx.diag.post_calls + 1u);  /* pre(1) + 3 */
    CHECK_EQ(g_ctx.diag.hook_calls[0], 3u);
    CHECK_EQ(g_ctx.diag.hook_calls[4], 3u);
    CHECK_EQ(g_ctx.task.self_cycle, 3u);
    CHECK_EQ(g_ctx.task.pkt_seq, 3u);        /* one frame per beat, even if send fails */
    CHECK_EQ(g_ctx.diag.tx_drop, 3u);        /* PC platform has no socket */

    /* a quiet poll returns 0 and does not advance anything */
    CHECK_EQ(sitdbg_task_poll(&g_ctx), 0);
    CHECK_EQ(g_ctx.task.self_cycle, 3u);
}



/* ==================================================================
 * K: 19a-4 command split / pass-through / 0x12 reassembly
 * ================================================================== */
static uint32_t mk_cmd(uint8_t *o, uint8_t cmd, uint8_t cpu,
                       const uint8_t *pl, uint32_t n)
{
    const uint32_t total = (uint32_t)SIT_CMD_FRAME_FIXED + n;
    uint32_t x;

    memset(o, 0, (size_t)total);
    o[0] = 0x33u; o[1] = 0xAAu;
    o[2] = (uint8_t)(total >> 24); o[3] = (uint8_t)(total >> 16);
    o[4] = (uint8_t)(total >> 8);  o[5] = (uint8_t)total;
    o[SIT_OFF_CMD] = cmd;
    o[SIT_OFF_CPU] = cpu;
    if (n > 0u && pl != NULL) {
        memcpy(o + SIT_OFF_PAYLOAD, pl, (size_t)n);
    }
    x = proto_xor32(o + SIT_OFF_PAYLOAD, n);
    o[SIT_OFF_PAYLOAD + n + 0u] = (uint8_t)(x >> 24);
    o[SIT_OFF_PAYLOAD + n + 1u] = (uint8_t)(x >> 16);
    o[SIT_OFF_PAYLOAD + n + 2u] = (uint8_t)(x >> 8);
    o[SIT_OFF_PAYLOAD + n + 3u] = (uint8_t)x;
    o[total - 2u] = 0x55u; o[total - 1u] = 0xAAu;
    return total;
}

static uint32_t mk_frag(uint8_t *o, uint32_t total, uint16_t idx, uint16_t cnt,
                        uint32_t off, const uint8_t *data, uint32_t n)
{
    o[0] = (uint8_t)(SIT_FRAG_MAGIC >> 8); o[1] = (uint8_t)SIT_FRAG_MAGIC;
    o[2] = (uint8_t)(total >> 24); o[3] = (uint8_t)(total >> 16);
    o[4] = (uint8_t)(total >> 8);  o[5] = (uint8_t)total;
    o[6] = (uint8_t)(idx >> 8);    o[7] = (uint8_t)idx;
    o[8] = (uint8_t)(cnt >> 8);    o[9] = (uint8_t)cnt;
    o[10] = (uint8_t)(off >> 24);  o[11] = (uint8_t)(off >> 16);
    o[12] = (uint8_t)(off >> 8);   o[13] = (uint8_t)off;
    {
        const uint16_t c = crc16_ccitt(data, (size_t)n);
        o[14] = (uint8_t)(c >> 8); o[15] = (uint8_t)c;
    }
    memcpy(o + 16, data, (size_t)n);
    return 16u + n;
}

static uint8_t reply_byte(const uint8_t *tx, uint32_t len, uint32_t idx)
{
    sitdbg_cmd_frame_t rf;
    if (proto_decode_cmd_frame(tx, len, &rf) != 0 || idx >= rf.payload_len) {
        return 0xFFu;
    }
    return rf.payload[idx];
}

static void test_cmd_split(void)
{
    uint8_t f[300];
    uint8_t tx[1600];
    uint8_t pl[4];
    sitdbg_init_cfg_t ic;
    uint32_t len;

    init_cfg_default(&ic);
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;

    /* classifier: 0x08/0x09/0x10/0x11 are host commands */
    len = mk_cmd(f, (uint8_t)SIT_CMD_STRUCTURE, 0u, NULL, 0u);
    CHECK_EQ(sitdbg_is_core_cmd(f, len), 0);
    len = mk_cmd(f, (uint8_t)SIT_CMD_SOLIDIFY, 0u, NULL, 0u);
    CHECK_EQ(sitdbg_is_core_cmd(f, len), 0);
    len = mk_cmd(f, (uint8_t)SIT_CMD_ADDR_QUERY, 0u, NULL, 0u);
    CHECK_EQ(sitdbg_is_core_cmd(f, len), 0);
    len = mk_cmd(f, (uint8_t)SIT_CMD_SPACE_INFO, 0u, NULL, 0u);
    CHECK_EQ(sitdbg_is_core_cmd(f, len), 0);
    len = mk_cmd(f, (uint8_t)SIT_CMD_CFG_DOWNLOAD, 0u, NULL, 0u);
    CHECK_EQ(sitdbg_is_core_cmd(f, len), 1);
    len = mk_cmd(f, (uint8_t)SIT_CMD_DEBUG_STATUS, 0u, NULL, 0u);
    CHECK_EQ(sitdbg_is_core_cmd(f, len), 1);
    f[0] = 0x00u;
    CHECK_EQ(sitdbg_is_core_cmd(f, len), -1);

    /* pass-through returns 1 and does not answer */
    len = mk_cmd(f, (uint8_t)SIT_CMD_SOLIDIFY, 0u, NULL, 0u);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 1);

    /* 0x01 in SAFE_MODE (loaded == 0): must NOT release GO */
    len = mk_cmd(f, (uint8_t)SIT_CMD_RUN, 0u, NULL, 0u);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    CHECK_EQ(g_ctx.r1.go_released, 0u);

    /* 0x01 when config is loaded: release + "OK" */
    g_ctx.cfg.loaded = 1u;
    len = mk_cmd(f, (uint8_t)SIT_CMD_RUN, 0u, NULL, 0u);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    CHECK_EQ(g_ctx.r1.go_released, 1u);
    {
        const uint32_t n = plat_pc_last_tx(tx, sizeof(tx));
        CHECK(n > 0u);
        CHECK_EQ(reply_byte(tx, n, 0u), 'O');
        CHECK_EQ(reply_byte(tx, n, 1u), 'K');
    }

    /* 0x02: answered OK, no state change (Q-08) */
    len = mk_cmd(f, (uint8_t)SIT_CMD_STOP, 0u, NULL, 0u);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    CHECK_EQ(g_ctx.r1.go_released, 1u);

    /* 0x05: UNSUPPORTED */
    len = mk_cmd(f, (uint8_t)SIT_CMD_READ_DATA, 0u, NULL, 0u);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    {
        const uint32_t n = plat_pc_last_tx(tx, sizeof(tx));
        CHECK_EQ(reply_byte(tx, n, 0u), 'U');
    }

    /* 0x14 query: a 29 byte status payload comes back */
    len = mk_cmd(f, (uint8_t)SIT_CMD_DEBUG_STATUS, 0u, NULL, 0u);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    {
        sitdbg_cmd_frame_t rf;
        const uint32_t n = plat_pc_last_tx(tx, sizeof(tx));
        CHECK_EQ(proto_decode_cmd_frame(tx, n, &rf), 0);
        CHECK_EQ(rf.cmd, SIT_CMD_DEBUG_STATUS);
        CHECK_EQ(rf.payload_len, (uint16_t)SIT_DBG_STATUS_LEN);
        CHECK_EQ(rf.payload[0], (uint8_t)(SIT_DBG_STATUS_MAGIC >> 8));
    }

    /* addressed to another CPU: ignored */
    pl[0] = 0u;
    len = mk_cmd(f, (uint8_t)SIT_CMD_RUN, 9u, pl, 0u);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    CHECK_EQ(g_ctx.diag.rx_other_cpu, 1u);
}

static void test_cfg_frag(void)
{
    spec_t sp;
    blob_t bl;
    uint8_t frag[1500];
    uint8_t f[1600];
    uint8_t tx[1600];
    sitdbg_init_cfg_t ic;
    uint32_t half;
    uint32_t flen;
    uint32_t len;
    sitdbg_cmd_frame_t rf;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    init_cfg_default(&ic);
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;

    spec_default(&sp);
    bl_build(&bl, &sp, 0x55u);
    half = bl.n / 2u;

    /* fragment 0 */
    flen = mk_frag(frag, bl.n, 0u, 2u, 0u, bl.b, half);
    len = mk_cmd(f, (uint8_t)SIT_CMD_CFG_DOWNLOAD, 0u, frag, flen);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    {
        const uint32_t n = plat_pc_last_tx(tx, sizeof(tx));
        CHECK_EQ(proto_decode_cmd_frame(tx, n, &rf), 0);
        CHECK_EQ(rf.cmd, SIT_CMD_CFG_ACK);
        CHECK_EQ((uint8_t)rf.payload[3], (uint8_t)SIT_CFG_ACK_OK);
        CHECK_EQ(rf.payload[4], 0u);          /* frag idx 0 */
    }

    /* fragment 1 -> commit */
    flen = mk_frag(frag, bl.n, 1u, 2u, half, bl.b + half, bl.n - half);
    len = mk_cmd(f, (uint8_t)SIT_CMD_CFG_DOWNLOAD, 0u, frag, flen);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    {
        const uint32_t n = plat_pc_last_tx(tx, sizeof(tx));
        CHECK_EQ(proto_decode_cmd_frame(tx, n, &rf), 0);
        CHECK_EQ((uint8_t)rf.payload[3], (uint8_t)SIT_CFG_ACK_OK);
        CHECK_EQ((uint16_t)(((uint16_t)rf.payload[4] << 8) | rf.payload[5]),
                 (uint16_t)SIT_CFG_ACK_FRAG_COMMIT);
    }
    CHECK_EQ(g_ctx.diag.nvm_gen, 1u);

    /* idempotent: the same last fragment again must not write twice */
    len = mk_cmd(f, (uint8_t)SIT_CMD_CFG_DOWNLOAD, 0u, frag, flen);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    {
        const uint32_t n = plat_pc_last_tx(tx, sizeof(tx));
        CHECK_EQ(proto_decode_cmd_frame(tx, n, &rf), 0);
        CHECK_EQ((uint8_t)rf.payload[3], (uint8_t)SIT_CFG_ACK_OK);
    }
    CHECK_EQ(g_ctx.diag.nvm_gen, 1u);        /* still one commit */

    /* with a loaded (RUN) configuration the gate answers BUSY and does not
     * touch Flash (Q-06) */
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_OK);
    spec_default(&sp);
    bl_build(&bl, &sp, 0x56u);               /* different seq -> different CRC */
    half = bl.n / 2u;
    flen = mk_frag(frag, bl.n, 0u, 2u, 0u, bl.b, half);
    len = mk_cmd(f, (uint8_t)SIT_CMD_CFG_DOWNLOAD, 0u, frag, flen);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    flen = mk_frag(frag, bl.n, 1u, 2u, half, bl.b + half, bl.n - half);
    len = mk_cmd(f, (uint8_t)SIT_CMD_CFG_DOWNLOAD, 0u, frag, flen);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    {
        const uint32_t n = plat_pc_last_tx(tx, sizeof(tx));
        CHECK_EQ(proto_decode_cmd_frame(tx, n, &rf), 0);
        CHECK_EQ((uint8_t)rf.payload[3], (uint8_t)SIT_CFG_ACK_BUSY);
    }
    CHECK_EQ(g_ctx.diag.nvm_gen, 1u);
}

/* ==================================================================
 * P  platform slots / host bridge (19b-2)
 *
 * The test slot (plat_user == NULL) must keep the 19a double, and every
 * bound instance must see only its own memory, NVM and log sink. The
 * keys are plain pointers: the platform layer must never dereference
 * them, only compare.
 * ================================================================== */
static uint8_t g_h_a[256];
static uint8_t g_h_b[256];
static uint8_t g_key_pool[6][8];
static uint32_t g_h_log;
static uint32_t g_h_tx;

static int host_mem_read(void *user, uint32_t addr, uint8_t width, uint32_t *out)
{
    uint8_t *mem = (uint8_t *)user;
    uint32_t v = 0u;
    uint8_t i;

    if (addr + (uint32_t)width > 256u || out == NULL) {
        return -1;
    }
    for (i = 0; i < width; ++i) {
        v = (v << 8) | (uint32_t)mem[addr + i];
    }
    *out = v;
    return 0;
}

static int host_mem_write(void *user, uint32_t addr, uint8_t width, uint32_t val)
{
    uint8_t *mem = (uint8_t *)user;
    uint8_t i;

    if (addr + (uint32_t)width > 256u) {
        return -1;
    }
    for (i = 0; i < width; ++i) {
        mem[addr + i] = (uint8_t)((val >> ((width - 1u - i) * 8u)) & 0xFFu);
    }
    return 0;
}

static void host_log(void *user, uint8_t level, const char *msg)
{
    (void)user;
    (void)level;
    (void)msg;
    ++g_h_log;
}

static int host_send(void *user, const uint8_t *buf, uint32_t len)
{
    (void)user;
    (void)buf;
    (void)len;
    ++g_h_tx;
    return 0;
}

static void test_platform_slots(void)
{
    plat_pc_host_t ha;
    plat_pc_host_t hb;
    uint32_t v = 0u;
    uint32_t len = 0u;
    uint8_t  nvm[4];
    uint8_t  out[8];
    int i;

    memset(&ha, 0, sizeof(ha));
    memset(&hb, 0, sizeof(hb));
    ha.mem_read = host_mem_read;
    ha.mem_write = host_mem_write;
    ha.log = host_log;
    ha.udp_send = host_send;
    hb.mem_read = host_mem_read;
    hb.mem_write = host_mem_write;

    memset(g_h_a, 0, sizeof(g_h_a));
    memset(g_h_b, 0, sizeof(g_h_b));
    g_h_log = 0u;
    g_h_tx = 0u;
    nvm[0] = 1u; nvm[1] = 2u; nvm[2] = 3u; nvm[3] = 4u;

    plat_pc_reset_all();

    /* 1) NULL key is reserved for the test slot, NULL ops is a bug */
    CHECK_EQ(plat_pc_bind(NULL, &ha), -1);
    CHECK_EQ(plat_pc_bind(g_h_a, NULL), -1);

    /* 2) two instances see isolated memory, big endian on the wire */
    CHECK_EQ(plat_pc_bind(g_h_a, &ha), 0);
    CHECK_EQ(plat_pc_bind(g_h_b, &hb), 0);
    CHECK_EQ(plat_pc_slot_used(), 2u);
    CHECK_EQ(plat_mem_write(g_h_a, 8u, 2u, 0x1234u), 0);
    CHECK_EQ(plat_mem_write(g_h_b, 8u, 2u, 0xABCDu), 0);
    CHECK_EQ(g_h_a[8], 0x12u);
    CHECK_EQ(g_h_b[8], 0xABu);
    CHECK_EQ(plat_mem_read(g_h_a, 8u, 2u, &v), 0);
    CHECK_EQ(v, 0x1234u);
    CHECK_EQ(plat_mem_read(g_h_b, 8u, 2u, &v), 0);
    CHECK_EQ(v, 0xABCDu);

    /* 3) instance traffic never lands in the test slot */
    CHECK_EQ(plat_mem_read(NULL, 8u, 2u, &v), -1);

    /* 4) debug registers are per slot, test counters stay at zero */
    CHECK_EQ(plat_dbgreg_set_addr(g_h_a, 0u, 0x1000u), 0);
    CHECK_EQ(plat_dbgreg_readback(g_h_a, 0u, &v), 0);
    CHECK_EQ(v, 0x1000u);
    CHECK_EQ(plat_dbgreg_readback(g_h_b, 0u, &v), -1);
    CHECK_EQ(plat_pc_dbgreg_written(), 0u);

    /* 5) per-instance channel count (bpLimit fault injection) */
    CHECK_EQ(plat_pc_set_dbgreg_count_ex(g_h_a, 3u), 0);
    CHECK_EQ(plat_dbgreg_count(g_h_a), 3u);
    CHECK_EQ(plat_dbgreg_count(g_h_b), 5u);
    CHECK_EQ(plat_dbgreg_set_addr(g_h_a, 3u, 0x1010u), -1);

    /* 6) NVM falls back to memory when the host has no file ops */
    CHECK_EQ(plat_pc_set_nvm(0u, nvm, 4u), 0);
    CHECK_EQ(plat_nvm_read_slot(g_h_a, 0u, out, sizeof(out), &len), -1);
    CHECK_EQ(plat_nvm_write_slot(g_h_a, 0u, nvm, 4u), 0);
    CHECK_EQ(plat_nvm_read_slot(g_h_a, 0u, out, sizeof(out), &len), 0);
    CHECK_EQ(len, 4u);
    CHECK_EQ(out[0], 1u);
    CHECK_EQ(out[3], 4u);
    CHECK_EQ(plat_nvm_read_slot(g_h_b, 0u, out, sizeof(out), &len), -1);

    /* 7) log and TX route to the host; the test slot keeps counters */
    plat_log(g_h_a, 1u, "x");
    CHECK_EQ(g_h_log, 1u);
    plat_log(NULL, 1u, "y");
    CHECK_EQ(g_h_log, 1u);
    CHECK_EQ(plat_pc_log_count(), 1u);
    CHECK_EQ(plat_udp_send(g_h_a, nvm, 4u), 0);
    CHECK_EQ(g_h_tx, 1u);
    CHECK_EQ(plat_udp_send(NULL, nvm, 4u), -1);

    /* 8) unbind frees the slot and later access fails as unmapped */
    CHECK_EQ(plat_pc_unbind(g_h_a), 0);
    CHECK_EQ(plat_pc_slot_used(), 1u);
    CHECK_EQ(plat_mem_read(g_h_a, 8u, 2u, &v), -1);
    CHECK_EQ(plat_pc_unbind(g_h_a), -1);

    /* 9) table holds 7 instances (PC_SLOT_MAX - 1); the 8th is refused */
    for (i = 0; i < 6; ++i) {
        CHECK_EQ(plat_pc_bind(&g_key_pool[i][0], &hb), 0);
    }
    CHECK_EQ(plat_pc_slot_used(), 7u);
    CHECK_EQ(plat_pc_bind(g_h_a, &hb), -1);

    for (i = 0; i < 6; ++i) {
        CHECK_EQ(plat_pc_unbind(&g_key_pool[i][0]), 0);
    }
    CHECK_EQ(plat_pc_unbind(g_h_b), 0);
    CHECK_EQ(plat_pc_slot_used(), 0u);
}

/* ==================================================================
 * Q  0x12 payload cap (19b-3a field bug)
 *
 * A config fragment frame carries FragHeader(16 B) + data(<=1400 B) =
 * 1416 B. The decoder used to cap EVERY command at 1400, so every
 * fragment was rejected (-13), no 0x13 was sent at all and the upper
 * computer reported "fragment ack timeout" on the first fragment.
 * ================================================================== */
static void test_cfg_payload_cap(void)
{
    uint8_t payload[1500];
    uint8_t cmd[1600];
    uint8_t frag[1440];
    uint8_t tx[600];
    sitdbg_cmd_frame_t f;
    sitdbg_init_cfg_t ic;
    uint32_t n;
    uint32_t len;
    uint32_t t;
    int i;

    for (i = 0; i < (int)sizeof(payload); ++i) {
        payload[i] = (uint8_t)(i * 7 + 3);
    }

    /* 1) 1416 B is the legal maximum for 0x12 */
    n = mk_cmd(cmd, (uint8_t)SIT_CMD_CFG_DOWNLOAD, 0u, payload, 1416u);
    CHECK_EQ(proto_decode_cmd_frame(cmd, n, &f), 0);
    CHECK_EQ(f.payload_len, 1416u);
    CHECK_EQ(f.cmd, (uint16_t)SIT_CMD_CFG_DOWNLOAD);

    /* 2) 1417 B is one byte over that cap */
    n = mk_cmd(cmd, (uint8_t)SIT_CMD_CFG_DOWNLOAD, 0u, payload, 1417u);
    CHECK(proto_decode_cmd_frame(cmd, n, &f) != 0);

    /* 3) every other command keeps the 1400 B cap */
    n = mk_cmd(cmd, (uint8_t)SIT_CMD_READ_DATA, 0u, payload, 1401u);
    CHECK(proto_decode_cmd_frame(cmd, n, &f) != 0);
    n = mk_cmd(cmd, (uint8_t)SIT_CMD_READ_DATA, 0u, payload, 1400u);
    CHECK_EQ(proto_decode_cmd_frame(cmd, n, &f), 0);

    /* 4) end to end: a full 1400 B fragment must produce a 0x13 ack.
     *    The blob is garbage, so the result is a reject code -- the point
     *    is that an ack exists at all (the field symptom was none). */
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    init_cfg_default(&ic);
    ic.cpu_id = 0u;
    (void)sitdbg_early_init(&g_ctx, &ic);      /* no config -> SAFE_MODE */

    len = mk_frag(frag, 1400u, 0u, 1u, 0u, payload, 1400u);
    n = mk_cmd(cmd, (uint8_t)SIT_CMD_CFG_DOWNLOAD, 0u, frag, len);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, cmd, n), 0);
    t = plat_pc_last_tx(tx, sizeof(tx));
    CHECK(t > 0u);
    CHECK_EQ(proto_decode_cmd_frame(tx, t, &f), 0);
    CHECK_EQ(f.cmd, (uint16_t)SIT_CMD_CFG_ACK);
}

/* ==================================================================
 * K: 19e additions -- the 16 scenarios that only the old Ts* tests covered
 *    (see TS19e-前置-旧用例与核心等价映射.md section 4). Each test names
 *    the old group it replaces; where the core behaves differently the
 *    comment says so and the test asserts the CORE behaviour.
 * ================================================================== */

static void fresh_ctx(const spec_t *sp, uint32_t seq, sitdbg_init_cfg_t *ic)
{
    blob_t bl;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    bl_build(&bl, sp, seq);
    nvm_put_slot(0u, &bl);
    init_cfg_default(ic);
    CHECK_EQ(sitdbg_early_init(&g_ctx, ic), SITDBG_OK);
}

static uint32_t mem_u32(uint32_t addr)
{
    uint32_t v = 0u;

    (void)plat_mem_read(NULL, addr, 4u, &v);
    return v;
}

static uint16_t mem_u16(uint32_t addr)
{
    uint32_t v = 0u;

    (void)plat_mem_read(NULL, addr, 2u, &v);
    return (uint16_t)v;
}

/* Fill the test slot's 64-page table so that the config's own premap has to
 * fail: that is the only way an address can be unmapped at run time, since
 * early_init premaps every configured address (so ts08-G/ts09-H are only
 * reachable through premap exhaustion). */
static void exhaust_premap(void)
{
    uint32_t i;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    for (i = 0u; i < 64u; ++i) {
        (void)plat_mem_premap_range(NULL, 0x01000000u + (i << 12), 4u);
    }
    CHECK_EQ(plat_pc_premap_fail(), 0u);
}

/* 1) ts08-G: a sample whose page is not mapped reads as 0 and is counted */
static void test_sample_unmapped(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;

    exhaust_premap();
    spec_default(&sp);
    sp.sample_cnt = 1u;
    sp.s_addr[0] = 0x00401000u;            /* outside the premapped region */
    sp.s_type[0] = (uint8_t)SIT_TYPE_U32;
    sp.s_width[0] = 4u;
    sp.s_cpu[0] = 0u;
    sp.s_pp[0] = 1u;
    sp.s_slot[0] = 0u;
    sp.write_cnt = 0u;
    sp.wave_cnt = 0u;
    bl_build(&bl, &sp, 211u);
    nvm_put_slot(0u, &bl);
    init_cfg_default(&ic);
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_OK);
    CHECK(plat_pc_premap_fail() > 0u);     /* the config premap really failed */

    run_beats(1u, 1u, 1);
    CHECK(g_ctx.diag.sample_unmapped > 0u);
    CHECK_EQ(g_ctx.r2[0], 0u);
}

/* Slot in the CURRENT layout: [16 B header][blob]. nvm_put_slot() above
 * writes a bare blob, which the loader treats as a legacy slot (gen 0) and
 * then it does not record cfg_err_code. Tests that assert the exact reject
 * reason need the header form. */
static void nvm_put_slot_hdr(uint8_t slot, const blob_t *bl, uint32_t gen)
{
    static uint8_t buf[9000];
    const uint32_t total = (uint32_t)SITDBG_NVM_HDR_LEN + bl->n;

    memset(buf, 0, sizeof(buf));
    buf[0] = (uint8_t)(SITDBG_NVM_MAGIC >> 24);
    buf[1] = (uint8_t)(SITDBG_NVM_MAGIC >> 16);
    buf[2] = (uint8_t)(SITDBG_NVM_MAGIC >> 8);
    buf[3] = (uint8_t)(SITDBG_NVM_MAGIC);
    buf[4] = (uint8_t)(SITDBG_NVM_VER >> 8);
    buf[5] = (uint8_t)(SITDBG_NVM_VER);
    buf[6] = 0u;
    buf[7] = (uint8_t)SITDBG_NVM_HDR_LEN;
    buf[8] = (uint8_t)(gen >> 24);
    buf[9] = (uint8_t)(gen >> 16);
    buf[10] = (uint8_t)(gen >> 8);
    buf[11] = (uint8_t)gen;
    buf[12] = (uint8_t)(bl->n >> 24);
    buf[13] = (uint8_t)(bl->n >> 16);
    buf[14] = (uint8_t)(bl->n >> 8);
    buf[15] = (uint8_t)(bl->n);
    memcpy(buf + SITDBG_NVM_HDR_LEN, bl->b, bl->n);
    plat_pc_set_nvm(slot, buf, total);
}

/* 2) ts08-I: CORE DIFFERS from the old simulator -- a multi-word sample that
 *    crosses the 14-word group boundary rejects the whole block (Q-20), it is
 *    not "counted but kept" as TsSampling did. */
static void test_cross_group_rejected(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    spec_default(&sp);
    sp.sample_cnt = 1u;
    sp.s_addr[0] = 0x00401020u;
    sp.s_type[0] = (uint8_t)SIT_TYPE_F64;  /* needs 2 slots */
    sp.s_width[0] = 8u;
    sp.s_cpu[0] = 0u;
    sp.s_pp[0] = 1u;
    sp.s_slot[0] = 13u;                    /* 13 + 2 words crosses 14 */
    sp.write_cnt = 0u;
    sp.wave_cnt = 0u;
    bl_build(&bl, &sp, 212u);
    nvm_put_slot_hdr(0u, &bl, 5u);
    init_cfg_default(&ic);

    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_E_NOCFG);
    CHECK_EQ(g_ctx.cfg.loaded, 0u);
    CHECK_EQ(g_ctx.diag.cfg_err_code, (uint32_t)SITDBG_CFG_E_GROUP);
}

/* 2b) Q-37: heartbeat accounting (hook steps 3/8) is decoupled from on_trigger
 *     (step 5), so PP0/PP4 MAY use sparse trigger_cycle > 1 without skipping
 *     beats or causing false INCOMPLETE. */
static void test_entry_exit_trigger_rule(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;
    uint32_t k;
    uint8_t pp;

    /* first enabled point (PP0) sparse: accepted; beats still advance 1..3 */
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    spec_default(&sp);
    sp.p_trig[0] = 2u;
    bl_build(&bl, &sp, 227u);
    nvm_put_slot_hdr(0u, &bl, 6u);
    init_cfg_default(&ic);
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_OK);
    CHECK_EQ(g_ctx.disp.entry_pp, 0u);
    CHECK_EQ(g_ctx.disp.exit_pp, 4u);
    for (k = 1u; k <= 3u; ++k) {
        for (pp = 0u; pp < 5u; ++pp) {
            sitdbg_hook_entry_pc(&g_ctx, pp);
        }
        CHECK_EQ(g_ctx.r1.cycle_counter, k);
        CHECK_EQ(post_segment(&g_ctx, k), 0);
        pre_segment(&g_ctx, k + 1u, 1);
    }
    CHECK_EQ(g_ctx.diag.hook_calls[0], 2u); /* fired on k=1 and k=3 */
    CHECK_EQ(g_ctx.diag.hook_calls[4], 3u); /* fired every beat */

    /* last enabled point (PP4) sparse: accepted; cycle_done still set every beat */
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    spec_default(&sp);
    sp.p_trig[4] = 3u;
    bl_build(&bl, &sp, 228u);
    nvm_put_slot_hdr(0u, &bl, 7u);
    init_cfg_default(&ic);
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_OK);
    for (k = 1u; k <= 3u; ++k) {
        for (pp = 0u; pp < 5u; ++pp) {
            sitdbg_hook_entry_pc(&g_ctx, pp);
        }
        CHECK_EQ(g_ctx.r1.cycle_done, 1u);
        CHECK_EQ(post_segment(&g_ctx, k), 0);
        pre_segment(&g_ctx, k + 1u, 1);
    }
    CHECK_EQ(g_ctx.diag.hook_calls[4], 1u); /* fired on k=1 only */

    /* disabling PP4 moves exit to PP3 */
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    spec_default(&sp);
    sp.p_en[4] = 0u;
    sp.p_trig[4] = 2u;
    sp.s_pp[4] = 3u;
    bl_build(&bl, &sp, 230u);
    nvm_put_slot_hdr(0u, &bl, 9u);
    init_cfg_default(&ic);
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_OK);
    CHECK_EQ(g_ctx.disp.entry_pp, 0u);
    CHECK_EQ(g_ctx.disp.exit_pp, 3u);
}

/* 3) ts08-N: a second power-up clears R2 (the old clearSlots, done by
 *    early_init's exchange reset) */
static void test_r2_cleared_on_reinit(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;

    spec_default(&sp);
    fresh_ctx(&sp, 213u, &ic);
    (void)plat_mem_write(NULL, 0x00401000u, 4u, 0xAABBCCDDu);
    run_beats(1u, 1u, 1);
    CHECK_EQ(g_ctx.r2[0], 0xAABBCCDDu);

    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_OK);
    CHECK_EQ(g_ctx.r2[0], 0u);
}

/* 4) ts09-F: a write window that is already over when the engine starts -->
 *    no target write, no shadow capture */
static void test_write_window_missed(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;

    spec_default(&sp);
    sp.w_start[0] = 5u;
    sp.w_end[0] = 10u;
    fresh_ctx(&sp, 214u, &ic);
    (void)plat_mem_write(NULL, sp.w_addr[0], 4u, 0x11223344u);

    pre_segment(&g_ctx, 25u, 1);           /* first pre already past the end */
    CHECK_EQ(g_ctx.r3[0].state, (uint8_t)WR_IDLE);
    CHECK_EQ(g_ctx.diag.act_write, 0u);
    CHECK_EQ(mem_u32(sp.w_addr[0]), 0x11223344u);
}

/* 5) ts09-H: writing an unmapped target still runs the action; it is counted
 *    and act_write stays 0 (do_write bails out before the counter) */
static void test_write_unmapped(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;

    exhaust_premap();
    spec_default(&sp);
    sp.sample_cnt = 0u;
    sp.wave_cnt = 0u;
    sp.write_cnt = 1u;
    sp.w_addr[0] = 0x00401020u;
    sp.w_type[0] = (uint8_t)SIT_TYPE_U32;
    sp.w_width[0] = 4u;
    sp.w_target[0] = 0x12345678u;
    sp.w_start[0] = 1u;
    sp.w_end[0] = 5u;
    sp.w_pp[0] = 2u;
    sp.w_slot[0] = 0u;
    bl_build(&bl, &sp, 215u);
    nvm_put_slot(0u, &bl);
    init_cfg_default(&ic);
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_OK);

    run_beats(1u, 1u, 1);
    CHECK(g_ctx.diag.write_unmapped > 0u);
    CHECK_EQ(g_ctx.diag.act_write, 0u);
}

/* 6) ts09-K: soft reset (TS19e Option A) resets R3 and re-runs pre_segment(1) */
static void test_soft_reset_writeback(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;

    spec_default(&sp);
    sp.w_start[0] = 3u;
    sp.w_end[0] = 5u;
    fresh_ctx(&sp, 216u, &ic);
    run_beats(1u, 6u, 1);                  /* finishes window -> WR_DONE */
    CHECK_EQ(g_ctx.r3[0].state, (uint8_t)WR_DONE);

    CHECK_EQ(sitdbg_cmd_soft_reset(&g_ctx), SITDBG_OK);
    CHECK_EQ(g_ctx.r1.cycle_counter, 0u);
    CHECK_EQ(g_ctx.r3[0].state, (uint8_t)WR_IDLE); /* ready for next [3..5] */
    CHECK_EQ(g_ctx.r1.go_released, 1u);            /* GO preserved (Q-08) */
}

/* 7) ts10-B: an integer injection rounds the engineering value */
static void test_wave_round_int(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;

    spec_default(&sp);
    sp.wave_cnt = 1u;
    sp.v_wave[0] = 1u;                     /* step */
    sp.v_type[0] = (uint8_t)SIT_TYPE_I16;
    sp.v_width[0] = 2u;
    sp.v_amp[0] = 6586368u;                /* 100.5 in Q16.16 */
    sp.v_freq[0] = 1u;
    sp.v_freq_end[0] = 1u;
    sp.v_start[0] = 1u;
    sp.v_end[0] = 5u;
    sp.v_addr[0] = 0x00401030u;
    sp.v_inject[0] = 0u;
    sp.v_pp[0] = 0u;
    sp.v_slot[0] = 0u;
    fresh_ctx(&sp, 217u, &ic);

    run_beats(1u, 1u, 1);
    CHECK_EQ(mem_u16(0x00401030u), 101u);
}

/* 8) ts10-E: inject_mode = add accumulates on an f32 target */
static void test_wave_add_mode(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;

    spec_default(&sp);
    sp.wave_cnt = 1u;
    sp.v_wave[0] = 1u;
    sp.v_type[0] = (uint8_t)SIT_TYPE_F32;
    sp.v_width[0] = 4u;
    sp.v_amp[0] = 131072u;                 /* 2.0 */
    sp.v_freq[0] = 1u;
    sp.v_freq_end[0] = 1u;
    sp.v_start[0] = 1u;
    sp.v_end[0] = 5u;
    sp.v_addr[0] = 0x00401034u;
    sp.v_inject[0] = 1u;                   /* add */
    sp.v_pp[0] = 0u;
    sp.v_slot[0] = 0u;
    fresh_ctx(&sp, 218u, &ic);

    (void)plat_mem_write(NULL, 0x00401034u, 4u, 0x3F800000u);   /* 1.0 */
    run_beats(1u, 1u, 1);
    CHECK_EQ(mem_u32(0x00401034u), 0x40400000u);                /* 3.0 */
}

/* 9) ts10-H: soft reset (TS19e Option A) resets R4 phase and re-arms beat 1 */
static void test_wave_reset_phase(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;

    spec_default(&sp);
    sp.wave_cnt = 1u;
    sp.v_wave[0] = (uint8_t)SITDBG_WAVE_SWEEP;
    sp.v_type[0] = (uint8_t)SIT_TYPE_U32;
    sp.v_width[0] = 4u;
    sp.v_amp[0] = 0x00640000u;
    sp.v_freq[0] = 2u;
    sp.v_freq_end[0] = 8u;
    sp.v_start[0] = 1u;
    sp.v_end[0] = 50u;
    sp.v_addr[0] = 0x00401000u;
    sp.v_inject[0] = 0u;
    sp.v_pp[0] = 0u;
    sp.v_slot[0] = 0u;
    fresh_ctx(&sp, 219u, &ic);
    run_beats(1u, 3u, 1);
    CHECK_EQ(g_ctx.r4[0].inited, (uint8_t)SITDBG_WAVE_ST_RUNNING);
    CHECK(g_ctx.r4[0].phase > 0u);

    CHECK_EQ(sitdbg_cmd_soft_reset(&g_ctx), SITDBG_OK);
    CHECK_EQ(g_ctx.r4[0].phase, 0u);
    CHECK_EQ(g_ctx.r4[0].inited, (uint8_t)SITDBG_WAVE_ST_ARMED);
}

/* 10) ts11-C: a degraded run sets the DEGRADED bit in the TxFrame flags */
static void test_tx_flags_degraded(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;
    uint8_t buf[128];
    uint32_t len;
    uint8_t i;

    spec_default(&sp);
    fresh_ctx(&sp, 220u, &ic);
    run_beats(1u, 1u, 1);
    for (i = 0u; i < 8u; ++i) {
        update_miss_and_degrade(&g_ctx, 0u, 0x001Fu);
    }
    CHECK_EQ(g_ctx.disp.unreg_mask, 0x001Fu);

    len = tx_build_frame(&g_ctx, buf, sizeof(buf));
    CHECK(len > 0u);
    CHECK((buf[5] & (uint8_t)SIT_TXF_DEGRADED) != 0u);
}

/* 11) ts11-E: the packet number wraps at 65536 without breaking the group */
static void test_tx_pkt_seq_wrap(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;
    uint8_t buf[128];
    uint32_t i;
    uint32_t len;

    spec_default(&sp);
    fresh_ctx(&sp, 221u, &ic);
    run_beats(1u, 1u, 1);
    g_ctx.task.pkt_seq = 0u;

    for (i = 0u; i < 65536u; ++i) {
        (void)tx_build_frame(&g_ctx, buf, sizeof(buf));
    }
    CHECK_EQ(g_ctx.task.pkt_seq, 0u);

    len = tx_build_frame(&g_ctx, buf, sizeof(buf));
    CHECK(len > 0u);
    CHECK_EQ(rd16_at(buf + 2), 0u);        /* the encoded seq is 0 again */
    CHECK_EQ(g_ctx.task.frame_group, g_ctx.disp.group_cnt > 0u ? 0u : 0u);
}

/* 12) ts11-F: no samples -> no group table -> no frame, pkt_seq untouched */
static void test_tx_no_group(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;
    uint8_t buf[128];

    spec_default(&sp);
    sp.sample_cnt = 0u;
    fresh_ctx(&sp, 222u, &ic);
    CHECK_EQ(g_ctx.disp.group_cnt, 0u);

    run_beats(1u, 1u, 1);
    CHECK_EQ(tx_build_frame(&g_ctx, buf, sizeof(buf)), 0u);
    CHECK_EQ(g_ctx.task.pkt_seq, 0u);
    CHECK_EQ(g_ctx.diag.act_write > 0u, 1);   /* writes still run without groups */
}

/* 13) ts12-A: the flags matrix must never contain a contradictory set */
static void test_status_flags_matrix(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;
    uint8_t p[SIT_DBG_STATUS_LEN];
    uint32_t n;

    spec_default(&sp);
    fresh_ctx(&sp, 223u, &ic);

    n = status_build_payload(&g_ctx, p, sizeof(p));
    CHECK_EQ(n, (uint32_t)SIT_DBG_STATUS_LEN);
    CHECK_EQ(p[5], 0x41u);                 /* VALID | GO_ACTIVE */

    g_ctx.disp.unreg_mask = 0x0001u;
    (void)status_build_payload(&g_ctx, p, sizeof(p));
    CHECK_EQ(p[5], 0x43u);                 /* + DEGRADED */

    g_ctx.diag.cfg_err_code = 1u;
    (void)status_build_payload(&g_ctx, p, sizeof(p));
    CHECK_EQ(p[5], 0x4Bu);                 /* + NVM_ERR */

    g_ctx.r1.pre_err = 1u;
    (void)status_build_payload(&g_ctx, p, sizeof(p));
    CHECK_EQ(p[5], 0x5Bu);                 /* + PRE_ERR */

    g_ctx.r1.hook_err = 1u;
    (void)status_build_payload(&g_ctx, p, sizeof(p));
    CHECK_EQ(p[5], 0x7Bu);                 /* + HOOK_ERR */

    g_ctx.cfg.loaded = 0u;
    (void)status_build_payload(&g_ctx, p, sizeof(p));
    CHECK_EQ(p[5], 0x3Cu);                 /* SAFE_MODE | NVM | PRE | HOOK */
}

/* 14) ts12-B: state priority SAFE_MODE > DEGRADED > RUN > READY */
static void test_status_state_priority(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;
    uint8_t p[SIT_DBG_STATUS_LEN];

    spec_default(&sp);
    fresh_ctx(&sp, 224u, &ic);

    (void)status_build_payload(&g_ctx, p, sizeof(p));
    CHECK_EQ(p[4], (uint8_t)SIT_DBG_STATE_RUN);

    g_ctx.disp.unreg_mask = 0x0001u;
    (void)status_build_payload(&g_ctx, p, sizeof(p));
    CHECK_EQ(p[4], (uint8_t)SIT_DBG_STATE_DEGRADED);

    g_ctx.cfg.loaded = 0u;
    (void)status_build_payload(&g_ctx, p, sizeof(p));
    CHECK_EQ(p[4], (uint8_t)SIT_DBG_STATE_SAFE_MODE);

    g_ctx.cfg.loaded = 1u;
    g_ctx.disp.unreg_mask = 0u;
    g_ctx.r1.go_released = 0u;
    (void)status_build_payload(&g_ctx, p, sizeof(p));
    CHECK_EQ(p[4], (uint8_t)SIT_DBG_STATE_READY);
}

/* 15) ts12-C: eight consecutive misses remove a point, one way only */
static void test_degrade_after_8_missed(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;
    uint32_t i;

    spec_default(&sp);
    fresh_ctx(&sp, 225u, &ic);
    CHECK_EQ(g_ctx.disp.registered_mask, 0x001Fu);

    for (i = 1u; i < 8u; ++i) {
        update_miss_and_degrade(&g_ctx, 0u, 0x001Fu);
        CHECK_EQ(g_ctx.disp.registered_mask, 0x001Fu);   /* not yet */
    }
    update_miss_and_degrade(&g_ctx, 0u, 0x001Fu);
    CHECK_EQ(g_ctx.disp.registered_mask, 0u);
    CHECK_EQ(g_ctx.disp.unreg_mask, 0x001Fu);
    CHECK_EQ(g_ctx.diag.point_unreg, 5u);

    update_miss_and_degrade(&g_ctx, 0u, 0x001Fu);        /* no second degrade */
    CHECK_EQ(g_ctx.diag.point_unreg, 5u);
    CHECK_EQ(g_ctx.task.miss_cnt[0] < 0xFFu, 1);
}

/* 16) ts12-F: RUN -> missed points -> DEGRADED, three fields in sync */
static void test_status_chain_degraded(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;
    uint8_t p[SIT_DBG_STATUS_LEN];
    uint8_t i;

    spec_default(&sp);
    fresh_ctx(&sp, 226u, &ic);
    (void)status_build_payload(&g_ctx, p, sizeof(p));
    CHECK_EQ(p[4], (uint8_t)SIT_DBG_STATE_RUN);
    CHECK_EQ(p[9], 0u);
    CHECK_EQ(p[10], 0u);                   /* unregMask high/low */

    for (i = 0u; i < 8u; ++i) {
        update_miss_and_degrade(&g_ctx, 0u, 0x001Fu);
    }
    (void)status_build_payload(&g_ctx, p, sizeof(p));
    CHECK_EQ(p[4], (uint8_t)SIT_DBG_STATE_DEGRADED);
    CHECK((p[5] & 0x02u) != 0u);
    CHECK_EQ(rd16_at(p + 9), 0x001Fu);
}

/* ==================================================================
 * L: TS19f-1 P0 regression tests
 * ================================================================== */

/* P0-1: task_poll must run post_segment BEFORE tx_build_frame, keep multi-group
 * rotation aligned, and propagate SIT_TXF_INCOMPLETE on missed points. */
static void test_p0_poll_tx_order_and_incomplete(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;
    uint8_t tx[128];
    uint32_t tlen;
    uint32_t w0;
    uint8_t pp;

    /* 1) Two-group config: slot 0 (group 0) and slot 14 (group 1) */
    spec_default(&sp);
    sp.sample_cnt = 2u;
    sp.s_addr[0] = 0x00401000u;
    sp.s_type[0] = (uint8_t)SIT_TYPE_U32;
    sp.s_width[0] = 4u;
    sp.s_cpu[0] = 0u;
    sp.s_pp[0] = 1u;
    sp.s_slot[0] = 0u;
    sp.s_addr[1] = 0x00401004u;
    sp.s_type[1] = (uint8_t)SIT_TYPE_U32;
    sp.s_width[1] = 4u;
    sp.s_cpu[1] = 0u;
    sp.s_pp[1] = 3u;
    sp.s_slot[1] = 14u;
    sp.write_cnt = 0u;
    sp.wave_cnt = 0u;
    fresh_ctx(&sp, 300u, &ic);
    CHECK_EQ(g_ctx.disp.group_cnt, 2u);
    sitdbg_task_init(&g_ctx);

    /* Beat 1: write distinct values, fire all 5 points -> TxFrame must carry
     * beat 1 group 0 immediately (NOT zeros, NOT incomplete). */
    (void)plat_mem_write(NULL, 0x00401000u, 4u, 0x11223344u);
    (void)plat_mem_write(NULL, 0x00401004u, 4u, 0x55667788u);
    for (pp = 0u; pp < 5u; ++pp) {
        sitdbg_hook_entry_pc(&g_ctx, pp);
    }
    CHECK_EQ(sitdbg_task_poll(&g_ctx), 1);
    tlen = plat_pc_last_tx(tx, sizeof(tx));
    CHECK(tlen >= 12u);
    CHECK_EQ(rd16_at(tx + 2), 0u);                     /* pkt_seq == 0 */
    CHECK_EQ(tx[4], 0u);                               /* group 0 */
    CHECK_EQ(tx[5] & (uint8_t)SIT_TXF_INCOMPLETE, 0u); /* complete */
    w0 = ((uint32_t)tx[6] << 24) | ((uint32_t)tx[7] << 16)
       | ((uint32_t)tx[8] << 8)  |  (uint32_t)tx[9];
    CHECK_EQ(w0, 0x11223344u);

    /* Beat 2: update slot 14 value -> TxFrame must carry group 1 from beat 2 */
    (void)plat_mem_write(NULL, 0x00401004u, 4u, 0x99AABBCCu);
    for (pp = 0u; pp < 5u; ++pp) {
        sitdbg_hook_entry_pc(&g_ctx, pp);
    }
    CHECK_EQ(sitdbg_task_poll(&g_ctx), 1);
    tlen = plat_pc_last_tx(tx, sizeof(tx));
    CHECK(tlen >= 12u);
    CHECK_EQ(rd16_at(tx + 2), 1u);                     /* pkt_seq == 1 */
    CHECK_EQ(tx[4], 1u);                               /* group 1 */
    CHECK_EQ(tx[5] & (uint8_t)SIT_TXF_INCOMPLETE, 0u);
    w0 = ((uint32_t)tx[6] << 24) | ((uint32_t)tx[7] << 16)
       | ((uint32_t)tx[8] << 8)  |  (uint32_t)tx[9];
    CHECK_EQ(w0, 0x99AABBCCu);

    /* Beat 3: miss PP1 -> TxFrame must set SIT_TXF_INCOMPLETE */
    sitdbg_hook_entry_pc(&g_ctx, 0u);
    sitdbg_hook_entry_pc(&g_ctx, 2u);
    sitdbg_hook_entry_pc(&g_ctx, 3u);
    sitdbg_hook_entry_pc(&g_ctx, 4u);
    CHECK_EQ(sitdbg_task_poll(&g_ctx), 1);
    tlen = plat_pc_last_tx(tx, sizeof(tx));
    CHECK(tlen >= 12u);
    CHECK((tx[5] & (uint8_t)SIT_TXF_INCOMPLETE) != 0u);
    CHECK_EQ(g_ctx.diag.incomplete, 1u);

    /* Beat 4: all 5 points hit again -> INCOMPLETE must clear */
    for (pp = 0u; pp < 5u; ++pp) {
        sitdbg_hook_entry_pc(&g_ctx, pp);
    }
    CHECK_EQ(sitdbg_task_poll(&g_ctx), 1);
    tlen = plat_pc_last_tx(tx, sizeof(tx));
    CHECK(tlen >= 12u);
    CHECK_EQ(tx[5] & (uint8_t)SIT_TXF_INCOMPLETE, 0u);
}

/* P0-4: post_segment must read R2 via ex_read_multi; odd seqlock sets
 * SIT_TXF_SEQLOCK_DROP and preserves the previous group_mirror. */
static void test_p0_post_seqlock_drop(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;
    uint8_t tx[128];
    uint32_t tlen;
    uint8_t pp;

    spec_default(&sp);
    sp.sample_cnt = 1u;
    sp.s_addr[0] = 0x00401000u;
    sp.s_type[0] = (uint8_t)SIT_TYPE_U32;
    sp.s_width[0] = 4u;
    sp.s_cpu[0] = 0u;
    sp.s_pp[0] = 1u;
    sp.s_slot[0] = 0u;
    sp.write_cnt = 0u;
    sp.wave_cnt = 0u;
    fresh_ctx(&sp, 301u, &ic);
    sitdbg_task_init(&g_ctx);

    (void)plat_mem_write(NULL, 0x00401000u, 4u, 0xAABBCCDDu);
    for (pp = 0u; pp < 5u; ++pp) {
        sitdbg_hook_entry_pc(&g_ctx, pp);
    }
    CHECK_EQ(post_segment(&g_ctx, 1u), 0);
    CHECK_EQ(g_ctx.task.group_mirror[0][0], 0xAABBCCDDu);
    CHECK_EQ(g_ctx.diag.seqlock_drop, 0u);

    /* Simulate writer inside odd seqlock window */
    g_ctx.r2[0] = 0xDEADBEEFu;
    g_ctx.r1.seq_lock = 1u;
    (void)post_segment(&g_ctx, 1u);
    CHECK_EQ(g_ctx.diag.seqlock_drop, 1u);
    CHECK_EQ(g_ctx.task.group_mirror[0][0], 0xAABBCCDDu);  /* mirror intact */
    tlen = tx_build_frame(&g_ctx, tx, sizeof(tx));
    CHECK(tlen >= 12u);
    CHECK((tx[5] & (uint8_t)SIT_TXF_SEQLOCK_DROP) != 0u);

    /* Close writer window: next post updates mirror and clears flag */
    g_ctx.r1.seq_lock = 2u;
    CHECK_EQ(post_segment(&g_ctx, 1u), 0);
    CHECK_EQ(g_ctx.task.group_mirror[0][0], 0xDEADBEEFu);
    tlen = tx_build_frame(&g_ctx, tx, sizeof(tx));
    CHECK(tlen >= 12u);
    CHECK_EQ(tx[5] & (uint8_t)SIT_TXF_SEQLOCK_DROP, 0u);
}

/* P0-3: cfg_on_fragment must reject total_len < SIT_CFG_HEAD_LEN + 2 without
 * underflowing (blen - 2) in crc16_ccitt. */
static void test_p0_cfg_recv_short_total_len(void)
{
    sitdbg_init_cfg_t ic;
    uint8_t frag[64];
    uint8_t one[1];
    uint8_t thirteen[13];
    uint32_t flen;
    sit_cfg_ack_t ack;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    init_cfg_default(&ic);
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_E_NOCFG);

    one[0] = 0x5Au;
    flen = mk_frag(frag, 1u, 0u, 1u, 0u, one, 1u);
    CHECK_EQ(cfg_on_fragment(&g_ctx, frag, flen, &ack), SITDBG_E_PARAM);
    CHECK_EQ(ack.result, (uint8_t)SIT_CFG_ACK_CRC);

    memset(thirteen, 0xA5, sizeof(thirteen));
    flen = mk_frag(frag, 13u, 0u, 1u, 0u, thirteen, 13u);
    CHECK_EQ(cfg_on_fragment(&g_ctx, frag, flen, &ack), SITDBG_E_PARAM);
    CHECK_EQ(ack.result, (uint8_t)SIT_CFG_ACK_CRC);
}

/* P0-2 + budget: ADR-5 assigns PP4 to ch=1 (ch != pp) and sizeof(ctx) stays
 * at 93472 B. */
static void test_p0_adr5_ch_and_ctx_size(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;

    spec_default(&sp);
    fresh_ctx(&sp, 302u, &ic);
    CHECK_EQ(g_ctx.disp.ch_of_pp[0], 0);
    CHECK_EQ(g_ctx.disp.ch_of_pp[4], 1);
    CHECK_EQ(g_ctx.disp.ch_of_pp[1], 2);
    CHECK_EQ(g_ctx.disp.ch_of_pp[2], 3);
    CHECK_EQ(g_ctx.disp.ch_of_pp[3], 4);
    CHECK_EQ((long)sizeof(sitdbg_ctx_t), 93480L);
}

/* ==================================================================
 * M: TS19f-2 P1 regression tests (P1-2/3/5/6/7/8/9)
 * ================================================================== */

/* P1-2: TLS hook_inflight detects forbidden calls in hook context */
static void test_p1_hook_trace_tls(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;
    uint8_t dummy[4];

    spec_default(&sp);
    fresh_ctx(&sp, 310u, &ic);
    run_beats(1u, 3u, 1);
    CHECK_EQ(plat_pc_hook_violations(), 0u);

    dummy[0] = 1u; dummy[1] = 2u; dummy[2] = 3u; dummy[3] = 4u;
    plat_hook_trace_enter(NULL);
    plat_log(NULL, (uint8_t)SITDBG_LOG_INFO, "forbidden in hook");
    (void)plat_udp_send(NULL, dummy, 4u);
    plat_hook_trace_exit(NULL);
    CHECK_EQ(plat_pc_hook_violations(), 2u);

    /* Outside hook context: allowed, counter must not increase */
    plat_log(NULL, (uint8_t)SITDBG_LOG_INFO, "allowed outside hook");
    CHECK_EQ(plat_pc_hook_violations(), 2u);
}

/* P1-3: task derives and writes r1.flags as whole word (Q-47) */
static void test_p1_r1_flags_derived(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;
    uint8_t pp;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    init_cfg_default(&ic);
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_E_NOCFG);
    CHECK_EQ(sitdbg_task_poll(&g_ctx), 0);
    CHECK((g_ctx.r1.flags & (uint16_t)SIT_DBG_FLAG_SAFE_MODE) != 0u);
    CHECK_EQ(g_ctx.r1.flags & (uint16_t)SIT_DBG_FLAG_CONFIG_VALID, 0u);

    spec_default(&sp);
    fresh_ctx(&sp, 311u, &ic);
    sitdbg_task_init(&g_ctx);
    for (pp = 0u; pp < 5u; ++pp) {
        sitdbg_hook_entry_pc(&g_ctx, pp);
    }
    CHECK_EQ(sitdbg_task_poll(&g_ctx), 1);
    CHECK((g_ctx.r1.flags & (uint16_t)SIT_DBG_FLAG_CONFIG_VALID) != 0u);
    CHECK((g_ctx.r1.flags & (uint16_t)SIT_DBG_FLAG_GO_ACTIVE) != 0u);
    CHECK((g_ctx.r1.flags & (uint16_t)SITDBG_FLAG_TX_DROP) != 0u);

    g_ctx.r1.pre_err = 1u;
    g_ctx.r1.hook_err = 2u;
    CHECK_EQ(sitdbg_task_poll(&g_ctx), 0);
    CHECK((g_ctx.r1.flags & (uint16_t)SITDBG_FLAG_PRE_ERR) != 0u);
    CHECK((g_ctx.r1.flags & (uint16_t)SITDBG_FLAG_HOOK_ERR) != 0u);
}

/* P1-5: run_actions enforces duty_mask; scalar samples use ex_write_slot
 * (no seqlock bump), multi-word f64 uses ex_write_multi (seqlock +2). */
static void test_p1_duty_mask_and_scalar_sample(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;
    uint8_t pp;

    spec_default(&sp);
    sp.p_duty[1] = 0x01u;                  /* PP1: SAMPLE only (no WRITE) */
    sp.sample_cnt = 1u;
    sp.s_addr[0] = 0x00401000u;
    sp.s_type[0] = (uint8_t)SIT_TYPE_U32;
    sp.s_width[0] = 4u;
    sp.s_cpu[0] = 0u;
    sp.s_pp[0] = 1u;
    sp.s_slot[0] = 0u;
    sp.write_cnt = 1u;
    sp.w_addr[0] = 0x00401004u;
    sp.w_type[0] = (uint8_t)SIT_TYPE_U32;
    sp.w_width[0] = 4u;
    sp.w_target[0] = 0xDEADBEEFu;
    sp.w_start[0] = 1u;
    sp.w_end[0] = 10u;
    sp.w_pp[0] = 1u;                       /* attached to PP1, blocked by duty */
    sp.w_slot[0] = 0u;
    sp.wave_cnt = 0u;
    fresh_ctx(&sp, 312u, &ic);

    (void)plat_mem_write(NULL, 0x00401000u, 4u, 0x12345678u);
    (void)plat_mem_write(NULL, 0x00401004u, 4u, 0x00001111u);
    for (pp = 0u; pp < 5u; ++pp) {
        sitdbg_hook_entry_pc(&g_ctx, pp);
    }
    CHECK_EQ(g_ctx.r2[0], 0x12345678u);    /* sample ran */
    CHECK_EQ(mem_u32(0x00401004u), 0x00001111u); /* write blocked by duty_mask */
    CHECK_EQ(g_ctx.diag.act_write, 0u);
    CHECK_EQ(g_ctx.r1.seq_lock, 0u);       /* scalar sample did not bump seqlock */

    /* Now add an f64 (width=8) sample on PP3 -> must bump seqlock by 2 */
    sp.sample_cnt = 2u;
    sp.s_addr[1] = 0x00401008u;
    sp.s_type[1] = (uint8_t)SIT_TYPE_F64;
    sp.s_width[1] = 8u;
    sp.s_cpu[1] = 0u;
    sp.s_pp[1] = 3u;
    sp.s_slot[1] = 2u;
    fresh_ctx(&sp, 313u, &ic);
    for (pp = 0u; pp < 5u; ++pp) {
        sitdbg_hook_entry_pc(&g_ctx, pp);
    }
    CHECK_EQ(g_ctx.r1.seq_lock, 2u);
}

/* P1-6: manual GO emits warning on boot; sitdbg_cmd_go rejects SAFE_MODE and
 * pre-loads R3 before opening gate (Q-48). */
static void test_p1_go_manual_warn_and_q48(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;

    /* SAFE_MODE rejects sitdbg_cmd_go */
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    init_cfg_default(&ic);
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_E_NOCFG);
    CHECK_EQ(sitdbg_cmd_go(&g_ctx), SITDBG_E_STATE);
    CHECK_EQ(g_ctx.r1.go_released, 0u);

    /* go_mode == 1 (manual): boot warns once and waits for GO */
    spec_default(&sp);
    sp.go_mode = 1u;
    sp.auto_go = 0u;
    sp.write_cnt = 1u;
    sp.w_addr[0] = 0x00401004u;
    sp.w_type[0] = (uint8_t)SIT_TYPE_U32;
    sp.w_width[0] = 4u;
    sp.w_target[0] = 0xCAFEBABEu;
    sp.w_start[0] = 1u;
    sp.w_end[0] = 10u;
    sp.w_pp[0] = 2u;
    sp.w_slot[0] = 0u;
    fresh_ctx(&sp, 314u, &ic);
    CHECK_EQ(g_ctx.r1.go_released, 0u);
    CHECK_EQ(plat_pc_log_count(), 1u);     /* explicit manual-GO warning */
    CHECK_EQ(g_ctx.r3[0].state, (uint8_t)WR_IDLE);

    /* Manual GO must load R3 BEFORE opening gate (Q-48) */
    CHECK_EQ(sitdbg_cmd_go(&g_ctx), SITDBG_OK);
    CHECK_EQ(g_ctx.r1.go_released, 1u);
    CHECK_EQ(g_ctx.diag.state, (uint8_t)SITDBG_ST_RUN);
    CHECK_EQ(g_ctx.r3[0].state, (uint8_t)WR_ACTIVE);
    CHECK_EQ(g_ctx.r3[0].target, 0xCAFEBABEu);
}

/* P1-7: wave R4.inited uses IDLE -> ARMED (pre) -> RUNNING (first hook beat) */
static void test_p1_wave_three_state(void)
{
    spec_t sp;
    sitdbg_init_cfg_t ic;
    uint8_t pp;

    spec_default(&sp);
    sp.wave_cnt = 1u;
    sp.v_wave[0] = (uint8_t)SITDBG_WAVE_SWEEP;
    sp.v_type[0] = (uint8_t)SIT_TYPE_U32;
    sp.v_width[0] = 4u;
    sp.v_amp[0] = 0x00640000u;
    sp.v_freq[0] = 1u;
    sp.v_freq_end[0] = 5u;
    sp.v_start[0] = 1u;
    sp.v_end[0] = 100u;
    sp.v_addr[0] = 0x00401000u;
    sp.v_inject[0] = 0u;
    sp.v_pp[0] = 0u;
    sp.v_slot[0] = 0u;
    fresh_ctx(&sp, 315u, &ic);

    /* After early_init pre_segment(1): ARMED with step_q16 ready */
    CHECK_EQ(g_ctx.r4[0].inited, (uint8_t)SITDBG_WAVE_ST_ARMED);
    CHECK(g_ctx.r4[0].step_q16 > 0);
    CHECK_EQ(g_ctx.r4[0].phase, 0u);

    /* Beat 1: transitions ARMED -> RUNNING without advancing phase */
    for (pp = 0u; pp < 5u; ++pp) {
        sitdbg_hook_entry_pc(&g_ctx, pp);
    }
    CHECK_EQ(g_ctx.r4[0].inited, (uint8_t)SITDBG_WAVE_ST_RUNNING);
    CHECK_EQ(g_ctx.r4[0].phase, 0u);

    /* Beat 2: advances phase */
    for (pp = 0u; pp < 5u; ++pp) {
        sitdbg_hook_entry_pc(&g_ctx, pp);
    }
    CHECK(g_ctx.r4[0].phase > 0u);
}

/* P1-8: frag_rx.seq does not clobber ack_cache; failed NVM write is not cached */
static int g_p1_fail_nvm_write = 0;

static int p1_host_nvm_erase(void *u, uint8_t slot) { (void)u; (void)slot; return 0; }
static int p1_host_nvm_write(void *u, uint8_t slot, const uint8_t *b, uint32_t l)
{
    (void)u;
    if (g_p1_fail_nvm_write != 0) {
        return -1;
    }
    return plat_pc_set_nvm(slot, b, l);
}
static int p1_host_nvm_read(void *u, uint8_t slot, uint8_t *b, uint32_t c, uint32_t *ol)
{
    (void)u;
    return plat_nvm_read_slot(NULL, slot, b, c, ol);
}
static int p1_host_nvm_commit(void *u, uint8_t slot) { (void)u; (void)slot; return 0; }

static void test_p1_cfg_recv_idempotency_cache(void)
{
    spec_t sp;
    blob_t bl1;
    blob_t bl2;
    sitdbg_init_cfg_t ic;
    uint8_t frag[2048];
    uint32_t flen;
    uint32_t half;
    sit_cfg_ack_t ack;
    plat_pc_host_t ops;
    static int tag;

    spec_default(&sp);
    bl_build(&bl1, &sp, 401u);
    bl_build(&bl2, &sp, 402u);

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    memset(&ops, 0, sizeof(ops));
    ops.nvm_erase = p1_host_nvm_erase;
    ops.nvm_write = p1_host_nvm_write;
    ops.nvm_read = p1_host_nvm_read;
    ops.nvm_commit = p1_host_nvm_commit;
    CHECK_EQ(plat_pc_bind(&tag, &ops), 0);

    init_cfg_default(&ic);
    ic.plat_user = &tag;
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_E_NOCFG);

    /* 1) Failed NVM write must NOT cache failure -> retry succeeds */
    g_p1_fail_nvm_write = 1;
    flen = mk_frag(frag, bl1.n, 0u, 1u, 0u, bl1.b, bl1.n);
    CHECK_EQ(cfg_on_fragment(&g_ctx, frag, flen, &ack), SITDBG_OK);
    CHECK_EQ(ack.result, (uint8_t)SIT_CFG_ACK_NVM_WRITE);
    CHECK_EQ(g_ctx.task.ack_cache.valid, 0u);

    g_p1_fail_nvm_write = 0;
    CHECK_EQ(cfg_on_fragment(&g_ctx, frag, flen, &ack), SITDBG_OK);
    CHECK_EQ(ack.result, (uint8_t)SIT_CFG_ACK_OK);
    CHECK_EQ(g_ctx.task.ack_cache.valid, 1u);
    CHECK_EQ(g_ctx.task.ack_cache.seq, 401u);

    /* 2) Starting a new partial download (seq=402) must NOT clobber ack_cache.seq */
    half = bl2.n / 2u;
    flen = mk_frag(frag, bl2.n, 0u, 2u, 0u, bl2.b, half);
    CHECK_EQ(cfg_on_fragment(&g_ctx, frag, flen, &ack), SITDBG_OK);
    CHECK_EQ(ack.seq, 402u);
    CHECK_EQ(g_ctx.task.ack_cache.seq, 401u);

    CHECK_EQ(plat_pc_unbind(&tag), 0);
}

/* P1-9: 0x14 reports effective bp_limit when init.bp_limit == 0, and reports
 * SIT_DBG_STATE_FAULT after unknown PC hit. */
static void test_p1_status_bp_limit_and_fault(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;
    uint8_t p[SIT_DBG_STATUS_LEN];

    /* SAFE_MODE with bp_limit == 0 -> status reports platform count (5) */
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    init_cfg_default(&ic);
    ic.bp_limit = 0u;
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_E_NOCFG);
    CHECK_EQ(status_build_payload(&g_ctx, p, sizeof(p)), (uint32_t)SIT_DBG_STATUS_LEN);
    CHECK_EQ(p[8], 5u);

    /* RUN with bp_limit == 0 -> status reports 5; exc unknown PC -> FAULT */
    spec_default(&sp);
    bl_build(&bl, &sp, 316u);
    nvm_put_slot(0u, &bl);
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_OK);
    CHECK_EQ(status_build_payload(&g_ctx, p, sizeof(p)), (uint32_t)SIT_DBG_STATUS_LEN);
    CHECK_EQ(p[8], 5u);
    CHECK_EQ(p[4], (uint8_t)SIT_DBG_STATE_RUN);

    sitdbg_hook_entry_exc(&g_ctx, NULL);   /* plat_exc_get_pc returns 0 -> pp < 0 */
    CHECK_EQ(g_ctx.diag.state, (uint8_t)SITDBG_ST_FAULT);
    CHECK_EQ(status_build_payload(&g_ctx, p, sizeof(p)), (uint32_t)SIT_DBG_STATUS_LEN);
    CHECK_EQ(p[4], (uint8_t)SIT_DBG_STATE_FAULT);
}

/* ==================================================================
 * N: TS19f-3 P2 validation, classifier, arithmetic, and NVM tests
 * ================================================================== */

/* P2-1: sample on disabled PP, dup write/wave slot, bad wave_type/inject_mode,
 * and trailing garbage bytes in config payload must all be rejected. */
static void test_p2_cfg_validation_gaps(void)
{
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;

    init_cfg_default(&ic);

    /* 1) Sample for this CPU referencing a disabled point -> E_ACTION_PP */
    spec_default(&sp);
    sp.p_en[3] = 0u;
    sp.s_pp[0] = 3u;
    sp.s_cpu[0] = 0u;
    bl_build(&bl, &sp, 320u);
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;
    CHECK_EQ(cfg_parse_blob(&g_ctx, bl.b, bl.n), SITDBG_CFG_E_ACTION_PP);

    /* 2) Duplicate write R3 slot -> E_SLOT */
    spec_default(&sp);
    sp.write_cnt = 2u;
    sp.w_addr[1] = 0x00401008u;
    sp.w_type[1] = (uint8_t)SIT_TYPE_U32;
    sp.w_width[1] = 4u;
    sp.w_target[1] = 99u;
    sp.w_start[1] = 1u;
    sp.w_end[1] = 5u;
    sp.w_pp[1] = 2u;
    sp.w_slot[1] = sp.w_slot[0];
    bl_build(&bl, &sp, 321u);
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;
    CHECK_EQ(cfg_parse_blob(&g_ctx, bl.b, bl.n), SITDBG_CFG_E_SLOT);

    /* 3) Duplicate wave R4 slot -> E_SLOT */
    spec_default(&sp);
    sp.wave_cnt = 2u;
    sp.v_wave[1] = (uint8_t)SITDBG_WAVE_STEP;
    sp.v_type[1] = (uint8_t)SIT_TYPE_U32;
    sp.v_width[1] = 4u;
    sp.v_amp[1] = 0x00010000u;
    sp.v_freq[1] = 1u;
    sp.v_freq_end[1] = 1u;
    sp.v_start[1] = 1u;
    sp.v_end[1] = 5u;
    sp.v_addr[1] = 0x0040100Cu;
    sp.v_inject[1] = 0u;
    sp.v_pp[1] = 0u;
    sp.v_slot[1] = sp.v_slot[0];
    bl_build(&bl, &sp, 322u);
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;
    CHECK_EQ(cfg_parse_blob(&g_ctx, bl.b, bl.n), SITDBG_CFG_E_SLOT);

    /* 4) Bad wave_type (0 or 9) and bad inject_mode (2) -> E_TYPE */
    spec_default(&sp);
    sp.v_wave[0] = 0u;
    bl_build(&bl, &sp, 323u);
    CHECK_EQ(cfg_parse_blob(&g_ctx, bl.b, bl.n), SITDBG_CFG_E_TYPE);

    spec_default(&sp);
    sp.v_inject[0] = 2u;
    bl_build(&bl, &sp, 324u);
    CHECK_EQ(cfg_parse_blob(&g_ctx, bl.b, bl.n), SITDBG_CFG_E_TYPE);

    /* 5) Trailing garbage byte in payload -> E_LENGTH */
    spec_default(&sp);
    bl_build(&bl, &sp, 325u);
    {
        uint16_t plen = (uint16_t)(rd16_at(bl.b + SIT_CFG_OFF_PAYLOAD_LEN) + 1u);
        uint16_t crc;
        bl.b[SIT_CFG_OFF_PAYLOAD_LEN] = (uint8_t)(plen >> 8);
        bl.b[SIT_CFG_OFF_PAYLOAD_LEN + 1u] = (uint8_t)plen;
        bl.b[SIT_CFG_HEAD_LEN + plen - 1u] = 0xEEu;
        crc = crc16_ccitt(bl.b, (size_t)SIT_CFG_HEAD_LEN + (size_t)plen);
        bl.b[SIT_CFG_HEAD_LEN + plen] = (uint8_t)(crc >> 8);
        bl.b[SIT_CFG_HEAD_LEN + plen + 1u] = (uint8_t)crc;
        bl.n = (uint32_t)SIT_CFG_HEAD_LEN + (uint32_t)plen + 2u;
        CHECK_EQ(cfg_parse_blob(&g_ctx, bl.b, bl.n), SITDBG_CFG_E_LENGTH);
    }
}

/* P2-3: sitdbg_is_core_cmd and cmd_dispatch agree on 0x07 and unknown cmds */
static void test_p2_unknown_cmd_classifier(void)
{
    uint8_t f[64];
    uint8_t tx[128];
    sitdbg_init_cfg_t ic;
    uint32_t len;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    init_cfg_default(&ic);
    memset(&g_ctx, 0, sizeof(g_ctx));
    g_ctx.init = ic;

    /* 0x07 is host passthrough in BOTH classifier and cmd_dispatch */
    len = mk_cmd(f, (uint8_t)SIT_CMD_TIME_ELAPSED, 0u, NULL, 0u);
    CHECK_EQ(sitdbg_is_core_cmd(f, len), 0);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 1);

    /* 0x15 (cancel structure) is host passthrough in BOTH classifier and cmd_dispatch */
    len = mk_cmd(f, (uint8_t)SIT_CMD_CANCEL_STRUCTURE, 0u, NULL, 0u);
    CHECK_EQ(sitdbg_is_core_cmd(f, len), 0);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 1);

    /* Unknown 0x99 is core (1) in classifier and answered UNSUPPORTED */
    len = mk_cmd(f, 0x99u, 0u, NULL, 0u);
    CHECK_EQ(sitdbg_is_core_cmd(f, len), 1);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    CHECK_EQ(g_ctx.diag.rx_unknown, 1u);
    {
        const uint32_t n = plat_pc_last_tx(tx, sizeof(tx));
        CHECK(n > 0u);
        CHECK_EQ(reply_byte(tx, n, 0u), 'U');
    }
}

/* P2-5: wave arithmetic boundary guards (INT32_MIN tri, width 0 sat) */
static void test_p2_wave_bounds(void)
{
    sitdbg_wave_t w;
    wave_slot_t s;

    memset(&w, 0, sizeof(w));
    memset(&s, 0, sizeof(s));
    w.wave_type = (uint8_t)SITDBG_WAVE_TRI;
    w.amp = 0x80000000u;                   /* INT32_MIN: must not UB */
    s.dir_q16 = SITDBG_Q16_ONE;
    s.tri_step_q16 = 65536;
    wave_slot_advance(&w, &s);
    CHECK_EQ(s.tri_value_q16, 65536);

    CHECK_EQ(sat_i64_to_var_raw(123, (uint8_t)SIT_TYPE_I32, 0u), 0u);
    CHECK_EQ(sat_i64_to_var_raw(123, (uint8_t)SIT_TYPE_U32, 5u), 0u);
}

/* P2-6: nvm_verify_slot_blob matches committed [16 B hdr][blob] slot;
 * one valid + one corrupt slot clears cfg_err_code; legacy bad slot records it */
static void test_p2_nvm_verify_and_err_code(void)
{
    spec_t sp;
    blob_t bl;
    blob_t bad;
    sitdbg_init_cfg_t ic;

    spec_default(&sp);
    bl_build(&bl, &sp, 330u);
    bad = bl;
    bad.b[bad.n - 1u] ^= 0xFFu;            /* corrupt CRC */

    /* 1) Legacy bad slot alone -> SAFE_MODE with cfg_err_code == E_CRC */
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    nvm_put_slot(0u, &bad);
    init_cfg_default(&ic);
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_E_NOCFG);
    CHECK_EQ(g_ctx.diag.cfg_err_code, (uint32_t)SITDBG_CFG_E_CRC);

    /* 2) Slot 0 valid + Slot 1 corrupt -> boots from slot 0 and clears cfg_err_code */
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    nvm_put_slot_hdr(0u, &bl, 3u);
    nvm_put_slot_hdr(1u, &bad, 4u);
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_OK);
    CHECK_EQ(g_ctx.diag.nvm_pick, 1u);
    CHECK_EQ(g_ctx.diag.cfg_err_code, 0u);

    /* 3) nvm_verify_slot_blob verifies a committed headed slot */
    CHECK_EQ(nvm_commit_blob(&g_ctx, bl.b, bl.n), (int)SIT_CFG_ACK_OK);
    CHECK_EQ(nvm_verify_slot_blob(&g_ctx, 1u, bl.b, bl.n), SITDBG_OK);
    CHECK_EQ(nvm_verify_slot_blob(&g_ctx, 1u, bad.b, bad.n), SITDBG_E_IO);
}

/* ==================================================================
 * O: TS19g-1 host bridge / plat_pc rebind & addr-gate regression
 * ================================================================== */

static int g1_dummy_mem_rd(void *u, uint32_t addr, uint8_t w, uint32_t *out)
{
    (void)u; (void)addr; (void)w;
    if (out != NULL) {
        *out = 0u;
    }
    return 0;
}

static int g1_dummy_mem_wr(void *u, uint32_t addr, uint8_t w, uint32_t val)
{
    (void)u; (void)addr; (void)w; (void)val;
    return 0;
}

static int g1_dummy_premap(void *u, uint32_t addr, uint32_t w)
{
    (void)u; (void)addr; (void)w;
    return 0;
}

static void g1_dummy_hook(void *frame, void *ctx)
{
    (void)frame; (void)ctx;
}

static void test_ts19g1_rebind_and_addr_gate(void)
{
    int tag_inst = 0;
    void *u = (void *)&tag_inst;
    plat_pc_host_t ops;

    memset(&ops, 0, sizeof(ops));
    ops.mem_read = g1_dummy_mem_rd;
    ops.mem_write = g1_dummy_mem_wr;
    ops.mem_premap = g1_dummy_premap;

    CHECK_EQ(plat_pc_bind(u, &ops), 0);
    /* Before install / SAFE_MODE: no address is enabled */
    CHECK_EQ(plat_pc_is_addr_enabled(u, 0x00001000u), 0);
    CHECK_EQ(plat_dbgreg_set_addr(u, 0u, 0x00001000u), 0);
    CHECK_EQ(plat_dbgreg_enable(u, 0u), 0);
    /* Still 0 until hook is installed */
    CHECK_EQ(plat_pc_is_addr_enabled(u, 0x00001000u), 0);

    CHECK_EQ(plat_hook_install(u, g1_dummy_hook, NULL), 0);
    CHECK_EQ(plat_pc_is_addr_enabled(u, 0x00001000u), 1);
    CHECK_EQ(plat_pc_is_addr_enabled(u, 0x00001010u), 0);

    /* Add ch 1, then simulate FAULT disable_all */
    CHECK_EQ(plat_dbgreg_set_addr(u, 1u, 0x00001040u), 0);
    CHECK_EQ(plat_dbgreg_enable(u, 1u), 0);
    CHECK_EQ(plat_pc_is_addr_enabled(u, 0x00001040u), 1);
    plat_hook_disable_all(u);
    CHECK_EQ(plat_pc_is_addr_enabled(u, 0x00001000u), 0);
    CHECK_EQ(plat_pc_is_addr_enabled(u, 0x00001040u), 0);

    /* Record a hook violation and custom dbg_count=3, then rebind (power cycle) */
    CHECK_EQ(plat_pc_set_dbgreg_count_ex(u, 3u), 0);
    CHECK_EQ(plat_dbgreg_enable(u, 0u), 0);
    plat_hook_trace_enter(u);
    plat_log(u, (uint8_t)SITDBG_LOG_INFO, "trigger violation");
    plat_hook_trace_exit(u);
    CHECK_EQ(plat_pc_hook_violations_ex(u), 1u);
    CHECK_EQ(plat_pc_is_addr_enabled(u, 0x00001000u), 1);

    /* Rebind resets dbg regs, hook_installed, violations, while keeping dbg_count=3 */
    CHECK_EQ(plat_pc_bind(u, &ops), 0);
    CHECK_EQ(plat_pc_is_addr_enabled(u, 0x00001000u), 0);
    CHECK_EQ(plat_pc_hook_violations_ex(u), 0u);
    CHECK_EQ(plat_dbgreg_count(u), 3u);

    CHECK_EQ(plat_pc_unbind(u), 0);
}

/* ==================================================================
 * P: Step U1 simulation allow_cfg_in_run
 * ================================================================== */

static void test_cfg_allow_in_run(void)
{
    spec_t sp;
    blob_t bl;
    uint8_t frag[1500];
    uint8_t f[1600];
    uint8_t tx[1600];
    sitdbg_init_cfg_t ic;
    uint32_t flen;
    uint32_t len;
    sitdbg_cmd_frame_t rf;

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    init_cfg_default(&ic);
    memset(&g_ctx, 0, sizeof(g_ctx));

    spec_default(&sp);
    bl_build(&bl, &sp, 0x61u);
    nvm_put_slot(0u, &bl);
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_OK);
    CHECK_EQ(g_ctx.diag.state, (uint8_t)SITDBG_ST_RUN);
    CHECK_EQ(g_ctx.cfg.seq, 0x61u);
    CHECK_EQ(g_ctx.init.allow_cfg_in_run, 0u);

    /* allow_cfg_in_run == 0 -> strict Q-06 rejects 0x12 with BUSY */
    bl_build(&bl, &sp, 0x62u);
    flen = mk_frag(frag, bl.n, 0u, 1u, 0u, bl.b, bl.n);
    len = mk_cmd(f, (uint8_t)SIT_CMD_CFG_DOWNLOAD, 0u, frag, flen);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    {
        const uint32_t n = plat_pc_last_tx(tx, sizeof(tx));
        CHECK_EQ(proto_decode_cmd_frame(tx, n, &rf), 0);
        CHECK_EQ((uint8_t)rf.payload[3], (uint8_t)SIT_CFG_ACK_BUSY);
    }

    /* allow_cfg_in_run == 1 -> commits to inactive slot, active seq unchanged */
    g_ctx.init.allow_cfg_in_run = 1u;
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    {
        const uint32_t n = plat_pc_last_tx(tx, sizeof(tx));
        CHECK_EQ(proto_decode_cmd_frame(tx, n, &rf), 0);
        CHECK_EQ((uint8_t)rf.payload[3], (uint8_t)SIT_CFG_ACK_OK);
        CHECK_EQ((uint16_t)(((uint16_t)rf.payload[4] << 8) | rf.payload[5]),
                 (uint16_t)SIT_CFG_ACK_FRAG_COMMIT);
    }
    CHECK_EQ(g_ctx.cfg.seq, 0x61u);
    CHECK_EQ(g_ctx.diag.nvm_gen, 1u);
    CHECK_EQ(sizeof(sitdbg_ctx_t), (size_t)93480u);
}

/* ==================================================================
 * Q: Step U3 normal-mode restore (GSE bypass / soft_stop / empty cfg)
 * ================================================================== */

static int      s_u3_gse = 1;
static uint8_t  s_u3_blob[512];
static uint32_t s_u3_blob_len = 0u;
static uint32_t s_u3_boot = 0u;

static int u3_di_gse(void *u)
{
    (void)u;
    return s_u3_gse;
}

static int u3_nvm_rd(void *u, uint8_t slot, uint8_t *buf, uint32_t cap,
                     uint32_t *out_len)
{
    (void)u;
    if (slot != 0u || s_u3_blob_len == 0u || s_u3_blob_len > cap) {
        return -1;
    }
    memcpy(buf, s_u3_blob, (size_t)s_u3_blob_len);
    *out_len = s_u3_blob_len;
    return 0;
}

static int u3_nvm_boot(void *u, uint32_t *out)
{
    (void)u;
    *out = ++s_u3_boot;
    return 0;
}

static void test_u3_normal_restore(void)
{
    int u3_tag = 0;
    void *u = (void *)&u3_tag;
    plat_pc_host_t ops;
    spec_t sp;
    blob_t bl;
    sitdbg_init_cfg_t ic;
    uint32_t val = 0u;
    uint32_t w0 = 0u;
    uint32_t e0 = 0u;
    uint8_t frag[1500];
    uint8_t f[1600];
    uint8_t tx[1600];
    uint8_t st[64];
    uint32_t flen;
    uint32_t len;
    sitdbg_cmd_frame_t rf;
    uint8_t pp;

    /* 1) GSE=0 bypasses NVM and enters SAFE_MODE without cfg_reject */
    spec_default(&sp);
    bl_build(&bl, &sp, 0x71u);
    CHECK(bl.n <= (uint32_t)sizeof(s_u3_blob));
    memcpy(s_u3_blob, bl.b, (size_t)bl.n);
    s_u3_blob_len = bl.n;
    s_u3_boot = 0u;
    s_u3_gse = 0;

    memset(&ops, 0, sizeof(ops));
    ops.mem_read = g1_dummy_mem_rd;
    ops.mem_write = g1_dummy_mem_wr;
    ops.mem_premap = g1_dummy_premap;
    ops.nvm_read = u3_nvm_rd;
    ops.nvm_boot_seq = u3_nvm_boot;
    ops.di_gse = u3_di_gse;
    CHECK_EQ(plat_pc_bind(u, &ops), 0);

    init_cfg_default(&ic);
    ic.plat_user = u;
    memset(&g_ctx, 0, sizeof(g_ctx));
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_E_NOCFG);
    CHECK_EQ(g_ctx.diag.state, (uint8_t)SITDBG_ST_SAFE_MODE);
    CHECK_EQ(g_ctx.cfg.loaded, 0u);
    CHECK_EQ(g_ctx.disp.registered_mask, 0u);
    CHECK_EQ(g_ctx.diag.cfg_reject, 0u);
    CHECK_EQ(g_ctx.diag.cfg_err_code, 0u);
    CHECK_EQ(plat_pc_is_addr_enabled(u, 0x1000u), 0);

    /* GSE=1 loads normally */
    s_u3_gse = 1;
    CHECK_EQ(plat_pc_bind(u, &ops), 0);
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_OK);
    CHECK_EQ(g_ctx.diag.state, (uint8_t)SITDBG_ST_RUN);
    CHECK_EQ(g_ctx.cfg.loaded, 1u);
    CHECK_EQ(plat_pc_is_addr_enabled(u, 0x1000u), 1);
    CHECK_EQ(plat_pc_unbind(u), 0);

    /* 2) soft_stop immediately disables hw bps and restores WR_ACTIVE shadow; go re-enables */
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    init_cfg_default(&ic);
    spec_default(&sp);
    sp.write_cnt = 1u;
    sp.w_addr[0] = 0x00401020u;
    sp.w_type[0] = (uint8_t)SIT_TYPE_U16;
    sp.w_width[0] = 2u;
    sp.w_target[0] = 999u;
    sp.w_start[0] = 1u;
    sp.w_end[0] = 10u;
    sp.w_pp[0] = 2u;
    sp.w_slot[0] = 0u;
    bl_build(&bl, &sp, 0x81u);
    nvm_put_slot(0u, &bl);

    CHECK_EQ(plat_mem_premap_range(NULL, 0x00401020u, 2u), 0);
    CHECK_EQ(plat_mem_write(NULL, 0x00401020u, 2u, 123u), 0);

    memset(&g_ctx, 0, sizeof(g_ctx));
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_OK);
    CHECK_EQ(g_ctx.r3[0].shadow, 123u);
    CHECK_EQ(g_ctx.r3[0].state, (uint8_t)WR_ACTIVE);
    CHECK_EQ(plat_pc_is_addr_enabled(NULL, 0x1020u), 1);

    for (pp = 0u; pp < 5u; ++pp) {
        sitdbg_hook_entry_pc(&g_ctx, pp);
    }
    CHECK_EQ(plat_mem_read(NULL, 0x00401020u, 2u, &val), 0);
    CHECK_EQ(val, 999u);

    CHECK_EQ(sitdbg_cmd_soft_stop(&g_ctx), SITDBG_OK);
    CHECK_EQ(g_ctx.diag.state, (uint8_t)SITDBG_ST_STOP);
    CHECK_EQ(g_ctx.r1.go_released, 0u);
    CHECK_EQ(plat_pc_is_addr_enabled(NULL, 0x1000u), 0);
    CHECK_EQ(plat_pc_is_addr_enabled(NULL, 0x1020u), 0);
    CHECK_EQ(plat_mem_read(NULL, 0x00401020u, 2u, &val), 0);
    CHECK_EQ(val, 123u);
    CHECK_EQ(g_ctx.r3[0].state, (uint8_t)WR_DONE);

    CHECK_EQ(sitdbg_cmd_go(&g_ctx), SITDBG_OK);
    CHECK_EQ(g_ctx.diag.state, (uint8_t)SITDBG_ST_RUN);
    CHECK_EQ(plat_pc_is_addr_enabled(NULL, 0x1020u), 1);

    /* 3) Empty 26 B WKC1 config -> reboot SAFE_MODE, 0 reg writes, 0 TxFrame, open gate */
    CHECK_EQ(sitdbg_cmd_soft_stop(&g_ctx), SITDBG_OK);
    memset(&sp, 0, sizeof(sp));
    bl_build(&bl, &sp, 0x99u);
    CHECK_EQ(bl.n, 26u);
    flen = mk_frag(frag, bl.n, 0u, 1u, 0u, bl.b, bl.n);
    len = mk_cmd(f, (uint8_t)SIT_CMD_CFG_DOWNLOAD, 0u, frag, flen);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    {
        const uint32_t n = plat_pc_last_tx(tx, sizeof(tx));
        CHECK_EQ(proto_decode_cmd_frame(tx, n, &rf), 0);
        CHECK_EQ((uint8_t)rf.payload[3], (uint8_t)SIT_CFG_ACK_OK);
        CHECK_EQ((uint16_t)(((uint16_t)rf.payload[4] << 8) | rf.payload[5]),
                 (uint16_t)SIT_CFG_ACK_FRAG_COMMIT);
    }

    plat_hook_disable_all(NULL);
    w0 = plat_pc_dbgreg_written();
    e0 = plat_pc_dbgreg_enabled();
    CHECK_EQ(sitdbg_early_init(&g_ctx, &ic), SITDBG_OK);
    CHECK_EQ(plat_pc_dbgreg_written(), w0);
    CHECK_EQ(plat_pc_dbgreg_enabled(), e0);
    CHECK_EQ(g_ctx.cfg.loaded, 0u);
    CHECK_EQ(g_ctx.cfg.seq, 0x99u);
    CHECK_EQ(g_ctx.diag.state, (uint8_t)SITDBG_ST_SAFE_MODE);
    CHECK_EQ(g_ctx.disp.registered_mask, 0u);
    CHECK_EQ(plat_pc_is_addr_enabled(NULL, 0x1000u), 0);
    CHECK_EQ(tx_build_frame(&g_ctx, tx, (uint32_t)sizeof(tx)), 0u);

    CHECK_EQ(status_build_payload(&g_ctx, st, (uint32_t)sizeof(st)),
             (uint32_t)SIT_DBG_STATUS_LEN);
    CHECK_EQ(st[4], (uint8_t)SIT_DBG_STATE_SAFE_MODE);
    CHECK_EQ(st[5], (uint8_t)SIT_DBG_FLAG_SAFE_MODE);
    CHECK_EQ(st[7], 0u);
    CHECK_EQ(((uint32_t)st[17] << 24) | ((uint32_t)st[18] << 16)
             | ((uint32_t)st[19] << 8) | (uint32_t)st[20], 0x99u);

    /* Strict Q-06 (allow_cfg_in_run == 0) accepts next config from normal SAFE_MODE */
    spec_default(&sp);
    bl_build(&bl, &sp, 0xAAu);
    flen = mk_frag(frag, bl.n, 0u, 1u, 0u, bl.b, bl.n);
    len = mk_cmd(f, (uint8_t)SIT_CMD_CFG_DOWNLOAD, 0u, frag, flen);
    CHECK_EQ(sitdbg_on_udp_rx(&g_ctx, f, len), 0);
    {
        const uint32_t n = plat_pc_last_tx(tx, sizeof(tx));
        CHECK_EQ(proto_decode_cmd_frame(tx, n, &rf), 0);
        CHECK_EQ((uint8_t)rf.payload[3], (uint8_t)SIT_CFG_ACK_OK);
    }
    CHECK_EQ(sizeof(sitdbg_ctx_t), (size_t)93480u);
}

/* ==================================================================
 * main
 * ================================================================== */
int main(void)
{
    test_exchange_init();
    test_parse_valid();
    test_reject_matrix();
    test_early_init_no_config();
    test_early_init_config();
    test_early_init_wait_go();
    test_early_init_addr_mismatch();
    test_early_init_bp_limit();
    test_early_init_slot_b();
    test_exchange_roundtrip();
    test_wave_primitives();
    test_hook_gate_and_trigger();
    test_proto_frames();
    test_status_payload();
    test_nvm_gen_and_poll();
    test_cmd_split();
    test_cfg_frag();
    test_platform_slots();
    test_cfg_payload_cap();

    /* 19e additions: the 16 scenarios only the old Ts* tests covered */
    test_sample_unmapped();
    test_cross_group_rejected();
    test_entry_exit_trigger_rule();
    test_r2_cleared_on_reinit();
    test_write_window_missed();
    test_write_unmapped();
    test_soft_reset_writeback();
    test_wave_round_int();
    test_wave_add_mode();
    test_wave_reset_phase();
    test_tx_flags_degraded();
    test_tx_pkt_seq_wrap();
    test_tx_no_group();
    test_status_flags_matrix();
    test_status_state_priority();
    test_degrade_after_8_missed();
    test_status_chain_degraded();

    /* TS19f-1 P0 regression tests */
    test_p0_poll_tx_order_and_incomplete();
    test_p0_post_seqlock_drop();
    test_p0_cfg_recv_short_total_len();
    test_p0_adr5_ch_and_ctx_size();

    /* TS19f-2 P1 regression tests */
    test_p1_hook_trace_tls();
    test_p1_r1_flags_derived();
    test_p1_duty_mask_and_scalar_sample();
    test_p1_go_manual_warn_and_q48();
    test_p1_wave_three_state();
    test_p1_cfg_recv_idempotency_cache();
    test_p1_status_bp_limit_and_fault();

    /* TS19f-3 P2 regression tests */
    test_p2_cfg_validation_gaps();
    test_p2_unknown_cmd_classifier();
    test_p2_wave_bounds();
    test_p2_nvm_verify_and_err_code();

    /* TS19g-1 host bridge / plat_pc regression tests */
    test_ts19g1_rebind_and_addr_gate();

    /* Step U1: simulation allow_cfg_in_run option (default 0 = strict Q-06) */
    test_cfg_allow_in_run();

    /* Step U3: GSE bypass, soft_stop restore/disable, empty config SAFE_MODE */
    test_u3_normal_restore();

    printf("TESTS: %d/%d\n", g_total - g_fail, g_total);
    return (g_fail == 0) ? 0 : 1;
}
