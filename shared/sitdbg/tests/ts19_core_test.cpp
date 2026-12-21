/*
 * ts19_core_test.cpp -- TS19 19a-1 differential test (g++, same process)
 *
 * Purpose: prove that the C core and the existing C++ simulation produce
 * the SAME configuration-derived state for the same blob:
 *     groupCount / maxEnd / slotMap / registeredMask / unregMask / addrMismatch
 *
 * Why a separate C++ file: ts19_core_test.c is compiled by gcc (pure C
 * gate), and cannot link the C++ TsRuntime class. This driver is test
 * only -- it is never part of the core library.
 *
 * Build (repo root):
 *   D:/MinGW/mingw64/bin/g++.exe -std=c++11 -Wall -Wextra \
 *     -I UMSim_Convert/TargetSim -I shared/proto -I shared/sitdbg/include \
 *     -I shared/sitdbg/platform \
 *     -o shared/sitdbg/tests/ts19_core_test_cpp.exe \
 *     shared/sitdbg/tests/ts19_core_test.cpp \
 *     shared/sitdbg/src/cfg_parse.c shared/sitdbg/src/exchange.c \
 *     shared/sitdbg/src/early_init.c \
 *     shared/sitdbg/platform/pc/plat_pc.c \
 *     UMSim_Convert/TargetSim/TsRuntime.cpp \
 *     UMSim_Convert/TargetSim/TsRuntimeConfig.cpp \
 *     UMSim_Convert/TargetSim/TsNvm.cpp \
 *     UMSim_Convert/TargetSim/TsFaults.cpp \
 *     shared/proto/crc16.c
 *
 * Note: the .c files are compiled by g++ here (it treats them as C++),
 * which is acceptable for this driver because the strict C gate is
 * already run separately with gcc -x c -std=c99 -pedantic.
 *
 * ASCII only, no BOM.
 */

#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "TsRuntime.h"
#include "TsRuntimeConfig.h"
#include "TsNvm.h"
#include "TsTypes.h"
#include "TsMemory.h"
#include "TsSampling.h"
#include "TsWriteback.h"
#include "TsWave.h"
#include "TsProtocol.h"
#include "TsStatus.h"

extern "C" {
#include "sitdbg.h"
#include "sitdbg_proto.h"
#include "platform.h"
#include "crc16.h"
}

static int g_total;
static int g_fail;

static void check_eq(const char *what, const char *scenario, long got, long want)
{
    ++g_total;
    if (got != want) {
        ++g_fail;
        printf("DIFF [%s] %s: core=%ld sim=%ld\n", scenario, what, got, want);
    }
}

/* ------------------------------------------------------------------ */
struct Spec
{
    struct P { uint8_t pp, en, prio, duty; uint32_t addr, trig; };
    struct S { uint32_t var, addr; uint8_t type, width, cpu, pp; uint16_t slot; };
    struct W { uint32_t addr, target, start, end; uint8_t type, width, pp; uint16_t slot; };
    struct V { uint8_t wave, type, width, inject, pp; uint32_t amp, freq, freq_end, start, end, addr; uint16_t slot; };

    std::vector<P> points;
    std::vector<S> samples;
    std::vector<W> writes;
    std::vector<V> waves;
    uint8_t go_mode;
    uint32_t auto_go;

    Spec() : go_mode(0), auto_go(0) {}
};

static void put_u8(std::vector<uint8_t> &b, uint8_t v) { b.push_back(v); }
static void put_u16(std::vector<uint8_t> &b, uint16_t v)
{
    b.push_back((uint8_t)(v >> 8));
    b.push_back((uint8_t)(v & 0xFF));
}
static void put_u32(std::vector<uint8_t> &b, uint32_t v)
{
    b.push_back((uint8_t)(v >> 24));
    b.push_back((uint8_t)(v >> 16));
    b.push_back((uint8_t)(v >> 8));
    b.push_back((uint8_t)(v & 0xFF));
}

static std::vector<uint8_t> build_blob(const Spec &sp, uint32_t seq)
{
    std::vector<uint8_t> b;

    put_u32(b, SIT_CFG_MAGIC);
    put_u16(b, SIT_CFG_VERSION);
    put_u16(b, 0);                        /* payload_len later */
    put_u32(b, seq);

    put_u8(b, (uint8_t)sp.points.size());
    for (size_t i = 0; i < sp.points.size(); ++i) {
        put_u8(b, sp.points[i].pp);
        put_u32(b, sp.points[i].addr);
        put_u8(b, sp.points[i].en);
        put_u8(b, sp.points[i].prio);
        put_u32(b, sp.points[i].trig);
        put_u8(b, sp.points[i].duty);
    }

    put_u16(b, (uint16_t)sp.samples.size());
    for (size_t i = 0; i < sp.samples.size(); ++i) {
        put_u32(b, sp.samples[i].var);
        put_u32(b, sp.samples[i].addr);
        put_u8(b, sp.samples[i].type);
        put_u8(b, sp.samples[i].width);
        put_u8(b, sp.samples[i].cpu);
        put_u8(b, sp.samples[i].pp);
        put_u16(b, sp.samples[i].slot);
    }

    put_u16(b, (uint16_t)sp.writes.size());
    for (size_t i = 0; i < sp.writes.size(); ++i) {
        put_u32(b, sp.writes[i].addr);
        put_u8(b, sp.writes[i].type);
        put_u8(b, sp.writes[i].width);
        put_u32(b, sp.writes[i].target);
        put_u32(b, sp.writes[i].start);
        put_u32(b, sp.writes[i].end);
        put_u8(b, sp.writes[i].pp);
        put_u16(b, sp.writes[i].slot);
    }

    put_u16(b, (uint16_t)sp.waves.size());
    for (size_t i = 0; i < sp.waves.size(); ++i) {
        put_u8(b, sp.waves[i].wave);
        put_u8(b, sp.waves[i].type);
        put_u8(b, sp.waves[i].width);
        put_u32(b, sp.waves[i].amp);
        put_u32(b, sp.waves[i].freq);
        put_u32(b, sp.waves[i].freq_end);
        put_u32(b, sp.waves[i].start);
        put_u32(b, sp.waves[i].end);
        put_u32(b, sp.waves[i].addr);
        put_u8(b, sp.waves[i].inject);
        put_u8(b, sp.waves[i].pp);
        put_u16(b, sp.waves[i].slot);
    }

    put_u8(b, sp.go_mode);
    put_u32(b, sp.auto_go);

    const uint16_t payload = (uint16_t)(b.size() - SIT_CFG_HEAD_LEN);
    b[SIT_CFG_OFF_PAYLOAD_LEN] = (uint8_t)(payload >> 8);
    b[SIT_CFG_OFF_PAYLOAD_LEN + 1] = (uint8_t)(payload & 0xFF);
    const uint16_t crc = crc16_ccitt(&b[0], b.size());
    put_u16(b, crc);

    return b;
}

/* ------------------------------------------------------------------ */
static sitdbg_ctx_t g_ctx;

struct Fixture
{
    std::vector<ts::LocalPoint> local;
    sitdbg_init_cfg_t ic;

    Fixture()
    {
        memset(&ic, 0, sizeof(ic));
        ic.cpu_id = 0;
        ic.bp_limit = 5;
        ic.spin_ms = 1;
        ic.wait_budget_ms = 20;
        ic.cycle_us = 10000;
        ic.local_point_cnt = 5;
        for (uint8_t i = 0; i < 5; ++i) {
            ts::LocalPoint lp(i, 0x1000u + (uint32_t)i * 0x10u);
            local.push_back(lp);
            ic.local_points[i].pp_id = i;
            ic.local_points[i].addr = lp.addr;
        }
    }

    void mismatch(uint8_t pp, uint32_t addr)
    {
        for (size_t i = 0; i < local.size(); ++i) {
            if (local[i].id == pp) {
                local[i].addr = addr;
            }
        }
        for (uint8_t i = 0; i < ic.local_point_cnt; ++i) {
            if (ic.local_points[i].pp_id == pp) {
                ic.local_points[i].addr = addr;
            }
        }
    }
};

static void run_one(const char *name, const Spec &sp, Fixture &fx)
{
    const std::string dir = std::string("shared/sitdbg/tests/_nvm_diff/") + name;
    std::vector<uint8_t> blob = build_blob(sp, 4242);

    /* ---- simulation side ---- */
    ts::Nvm nvm;
    std::string err;
    if (nvm.open(dir, err) != ts::Ok) {
        printf("DIFF [%s] nvm.open failed: %s\n", name, err.c_str());
        ++g_fail; ++g_total;
        return;
    }
    nvm.clearAll(err);
    const uint16_t crc = crc16_ccitt(&blob[0], blob.size() - 2);
    if (nvm.commit(&blob[0], blob.size(), 4242, crc, err) != ts::Ok) {
        printf("DIFF [%s] nvm.commit failed: %s\n", name, err.c_str());
        ++g_fail; ++g_total;
        return;
    }
    ts::Runtime rt;
    if (!rt.powerOn(nvm, 0, fx.ic.bp_limit, fx.local, err)) {
        printf("DIFF [%s] sim powerOn rejected: %s\n", name, err.c_str());
        ++g_fail; ++g_total;
        return;
    }

    /* ---- core side ---- */
    plat_pc_reset_all();
    plat_pc_clear_nvm();
    plat_pc_set_nvm(0, &blob[0], (uint32_t)blob.size());
    const int rc = sitdbg_early_init(&g_ctx, &fx.ic);
    ++g_total;
    if (rc != SITDBG_OK) {
        ++g_fail;
        printf("DIFF [%s] core early_init rc=%d\n", name, rc);
        return;
    }

    /* ---- compare ---- */
    check_eq("groupCount", name, g_ctx.disp.group_cnt, rt.plan().groupCount);
    check_eq("maxEnd", name, g_ctx.disp.max_end, rt.plan().maxEnd);
    check_eq("registeredMask", name, g_ctx.disp.registered_mask, rt.registeredMask());
    check_eq("unregMask", name, g_ctx.disp.unreg_mask, rt.unregMask());
    check_eq("addrMismatch", name, g_ctx.diag.addr_mismatch, rt.addrMismatch());

    const std::vector<int32_t> &sm = rt.slotMap();
    check_eq("slotMap.size", name, g_ctx.disp.max_end, (long)sm.size());
    const size_t n = sm.size() < (size_t)g_ctx.disp.max_end ? sm.size() : g_ctx.disp.max_end;
    int map_diff = 0;
    for (size_t i = 0; i < n; ++i) {
        if ((int32_t)g_ctx.disp.slot_map[i] != sm[i]) {
            if (map_diff == 0) {
                printf("DIFF [%s] slotMap[%u]: core=%d sim=%d\n", name,
                       (unsigned)i, (int)g_ctx.disp.slot_map[i], (int)sm[i]);
            }
            ++map_diff;
        }
    }
    ++g_total;
    if (map_diff != 0) {
        ++g_fail;
    }
}

/* ------------------------------------------------------------------ */
static Spec spec_baseline()
{
    Spec sp;
    for (uint8_t i = 0; i < 5; ++i) {
        Spec::P p;
        p.pp = i; p.addr = 0x1000u + (uint32_t)i * 0x10u;
        p.en = 1; p.prio = (uint8_t)(5 - i); p.trig = 0; p.duty = 0x07;
        sp.points.push_back(p);
    }
    {
        Spec::S s;
        s.var = 1; s.addr = 0x00401000u; s.type = SIT_TYPE_U32; s.width = 4;
        s.cpu = 0; s.pp = 1; s.slot = 0;
        sp.samples.push_back(s);

        s.var = 2; s.addr = 0x00401008u; s.type = SIT_TYPE_F64; s.width = 8;
        s.cpu = 0; s.pp = 3; s.slot = 2;
        sp.samples.push_back(s);

        s.var = 3; s.addr = 0x00401010u; s.type = SIT_TYPE_U16; s.width = 2;
        s.cpu = 0; s.pp = 1; s.slot = 4;
        sp.samples.push_back(s);

        s.var = 4; s.addr = 0x00401014u; s.type = SIT_TYPE_U32; s.width = 4;
        s.cpu = 1; s.pp = 1; s.slot = 5;          /* other CPU -> filtered */
        sp.samples.push_back(s);

        s.var = 5; s.addr = 0x00401018u; s.type = SIT_TYPE_U32; s.width = 4;
        s.cpu = 0; s.pp = 4; s.slot = 6;
        sp.samples.push_back(s);
    }
    {
        Spec::W w;
        w.addr = 0x00401020u; w.type = SIT_TYPE_U32; w.width = 4;
        w.target = 0x12345678u; w.start = 1; w.end = 10; w.pp = 2; w.slot = 0;
        sp.writes.push_back(w);
    }
    {
        Spec::V v;
        v.wave = 1; v.type = SIT_TYPE_U32; v.width = 4; v.amp = 65536;
        v.freq = 1; v.freq_end = 1; v.start = 1; v.end = 10;
        v.addr = 0x00401024u; v.inject = 0; v.pp = 0; v.slot = 0;
        sp.waves.push_back(v);
    }
    return sp;
}

static Spec spec_partial_points()
{
    Spec sp = spec_baseline();
    sp.points[1].en = 0;              /* pp1 disabled */
    sp.points[3].en = 0;              /* pp3 disabled */
    /* Q-20 (TS19f-3): CPU0 samples may not reference disabled points */
    for (size_t i = 0; i < sp.samples.size(); ++i) {
        if (sp.samples[i].cpu == 0 && (sp.samples[i].pp == 1 || sp.samples[i].pp == 3)) {
            sp.samples[i].pp = 4;
        }
    }
    return sp;
}

static Spec spec_no_samples()
{
    Spec sp = spec_baseline();
    sp.samples.clear();
    return sp;
}

static Spec spec_foreign_only()
{
    Spec sp = spec_baseline();
    for (size_t i = 0; i < sp.samples.size(); ++i) {
        sp.samples[i].cpu = 1;
    }
    return sp;
}

static Spec spec_many_groups()
{
    Spec sp = spec_baseline();
    sp.samples.clear();
    for (uint16_t i = 0; i < 20; ++i) {
        Spec::S s;
        s.var = 100 + i;
        s.addr = 0x00402000u + (uint32_t)i * 4u;
        s.type = SIT_TYPE_U32;
        s.width = 4;
        s.cpu = 0;
        s.pp = (uint8_t)(i % 5u);
        s.slot = (uint16_t)(i * 3u);   /* holes between samples */
        sp.samples.push_back(s);
    }
    return sp;
}

/* ==================================================================
 * 19a-2: action-chain differential over N cycles
 *
 * Both sides get the same law traffic and the same hooks; after every
 * cycle the target memory and the R2 slots are compared. Integer variables
 * must match byte for byte; the three wave-driven variables are allowed
 * 2 LSB (LUT interpolation, header of sitdbg_wave.h).
 * ================================================================== */

static uint32_t f32_bits(float f)
{
    uint32_t b = 0;
    memcpy(&b, &f, 4);
    return b;
}

#define A_CMD     0x00401000u   /* f32, law only            */
#define A_RATE    0x00401004u   /* i16, law only            */
#define A_INT     0x00401008u   /* f64 (2 words), law only  */
#define A_SURF    0x00401010u   /* 4 x i16, law only        */
#define A_OUT     0x00401020u   /* u32, sweep wave          */
#define A_GAIN    0x00401024u   /* u16, write-back target   */
#define A_WAVE    0x00401030u   /* f32, step wave           */
#define A_TRI     0x00401034u   /* i16, triangle wave       */
#define A_STATUS  0x00401038u   /* u32, law only            */

struct DuoMem
{
    ts::Memory *sim;

    void w8(uint32_t a, uint32_t v)
    {
        sim->writeU8(a, (uint8_t)v);
        plat_mem_write(NULL, a, 1u, v);
    }
    void w16(uint32_t a, uint32_t v)
    {
        sim->writeU16(a, (uint16_t)v);
        plat_mem_write(NULL, a, 2u, v);
    }
    void w32(uint32_t a, uint32_t v)
    {
        sim->writeU32(a, v);
        plat_mem_write(NULL, a, 4u, v);
    }
};

static void law_env(DuoMem &m, uint32_t k)
{
    m.w32(A_CMD, f32_bits(0.25f * (float)(k % 7u)));
}

static void law_mid(DuoMem &m, uint32_t k)
{
    m.w16(A_RATE, (k * 3u) & 0xFFFFu);
    m.w32(A_STATUS, k * 11u);
}

static void law_late(DuoMem &m, uint32_t k)
{
    m.w32(A_INT, k * 13u);
    m.w32(A_INT + 4u, 0x3FF00000u + k);
    m.w16(A_SURF + 0u, (k * 5u) & 0xFFFFu);
    m.w16(A_SURF + 2u, (k * 7u) & 0xFFFFu);
    m.w16(A_SURF + 4u, (k * 9u) & 0xFFFFu);
    m.w16(A_SURF + 6u, (k * 11u) & 0xFFFFu);
}

static Spec spec_action_chain()
{
    Spec sp;
    for (uint8_t i = 0; i < 5; ++i) {
        Spec::P p;
        p.pp = i;
        p.addr = 0x1000u + (uint32_t)i * 0x10u;
        p.en = 1;
        p.prio = (uint8_t)(5 - i);
        p.trig = 0;
        p.duty = 0x07;
        sp.points.push_back(p);
    }
    {
        Spec::S s;
        s.var = 1; s.addr = A_WAVE; s.type = SIT_TYPE_F32; s.width = 4;
        s.cpu = 0; s.pp = 1; s.slot = 0;
        sp.samples.push_back(s);
        s.var = 2; s.addr = A_CMD; s.type = SIT_TYPE_F32; s.width = 4;
        s.cpu = 0; s.pp = 1; s.slot = 1;
        sp.samples.push_back(s);
        s.var = 3; s.addr = A_RATE; s.type = SIT_TYPE_I16; s.width = 2;
        s.cpu = 0; s.pp = 1; s.slot = 2;
        sp.samples.push_back(s);

        s.var = 4; s.addr = A_GAIN; s.type = SIT_TYPE_U16; s.width = 2;
        s.cpu = 0; s.pp = 3; s.slot = 3;
        sp.samples.push_back(s);
        s.var = 5; s.addr = A_INT; s.type = SIT_TYPE_F64; s.width = 8;
        s.cpu = 0; s.pp = 3; s.slot = 4;
        sp.samples.push_back(s);
        s.var = 6; s.addr = A_SURF; s.type = SIT_TYPE_I16; s.width = 2;
        s.cpu = 0; s.pp = 3; s.slot = 6;
        sp.samples.push_back(s);

        s.var = 7; s.addr = A_OUT; s.type = SIT_TYPE_U32; s.width = 4;
        s.cpu = 0; s.pp = 4; s.slot = 7;
        sp.samples.push_back(s);
    }
    {
        Spec::W w;
        w.addr = A_GAIN; w.type = SIT_TYPE_U16; w.width = 2;
        w.target = 0x1234u; w.start = 100; w.end = 200; w.pp = 2; w.slot = 0;
        sp.writes.push_back(w);
    }
    {
        Spec::V v;
        v.wave = 1; v.type = SIT_TYPE_F32; v.width = 4; v.amp = 32768u;
        v.freq = 1; v.freq_end = 1; v.start = 1; v.end = 1000;
        v.addr = A_WAVE; v.inject = 0; v.pp = 0; v.slot = 0;
        sp.waves.push_back(v);

        v.wave = 3; v.type = SIT_TYPE_U32; v.width = 4; v.amp = 1000u * 65536u;
        v.freq = 1; v.freq_end = 5; v.start = 1; v.end = 1000;
        v.addr = A_OUT; v.inject = 0; v.pp = 0; v.slot = 1;
        sp.waves.push_back(v);

        v.wave = 2; v.type = SIT_TYPE_I16; v.width = 2; v.amp = 50u * 65536u;
        v.freq = 2; v.freq_end = 2; v.start = 1; v.end = 1000;
        v.addr = A_TRI; v.inject = 0; v.pp = 0; v.slot = 2;
        sp.waves.push_back(v);
    }
    return sp;
}

struct Chk
{
    uint32_t addr;
    uint8_t  width;
    int      tol;
    const char *name;
};

static int cmp_word(ts::Memory &mem, const Chk &c, const char *scen, long *maxd)
{
    uint8_t sb[4] = {0, 0, 0, 0};
    uint32_t sim_v = 0;
    uint32_t core_v = 0;
    uint8_t i;
    long diff;

    mem.readBytes(c.addr, sb, c.width);
    for (i = 0; i < c.width; ++i) {
        sim_v = (sim_v << 8) | (uint32_t)sb[i];
    }
    if (plat_mem_read(NULL, c.addr, c.width, &core_v) != 0) {
        core_v = 0;
    }
    diff = (long)((int64_t)sim_v - (int64_t)core_v);
    if (diff < 0) {
        diff = -diff;
    }
    if (diff > *maxd) {
        *maxd = diff;
    }
    ++g_total;
    if (diff > c.tol) {
        ++g_fail;
        printf("ACTION DIFF [%s] %s @0x%08X core=%u sim=%u (tol %d)\n",
               scen, c.name, c.addr, core_v, sim_v, c.tol);
        return 0;
    }
    return 1;
}

static void run_action_chain(const char *name, uint32_t cycles)
{
    const Spec sp = spec_action_chain();
    const std::string dir = std::string("shared/sitdbg/tests/_nvm_diff/") + name;
    std::vector<uint8_t> blob = build_blob(sp, 777u);
    Fixture fx;
    ts::Nvm nvm;
    std::string err;
    ts::Runtime rt;
    ts::Memory mem;
    ts::Sampler sampler;
    ts::WriteBack wb;
    ts::WaveInjector wave;
    DuoMem dm;
    uint32_t k;
    long maxd_wave = 0;
    long maxd_tri = 0;
    long maxd_out = 0;
    const Chk exact_checks[] = {
        { A_CMD,    4, 0, "cmd" },
        { A_RATE,   2, 0, "rate" },
        { A_INT,    4, 0, "int_lo" },
        { A_INT + 4u, 4, 0, "int_hi" },
        { A_SURF,   2, 0, "surf0" },
        { A_SURF + 2u, 2, 0, "surf1" },
        { A_GAIN,   2, 0, "gain" },
        { A_STATUS, 4, 0, "status" }
    };
    const Chk wave_checks[] = {
        { A_WAVE, 4, 2, "wave_f32" },
        { A_TRI,  2, 2, "tri_i16" },
        { A_OUT,  4, 2, "sweep_u32" }
    };

    if (nvm.open(dir, err) != ts::Ok) {
        printf("ACTION [%s] nvm.open failed: %s\n", name, err.c_str());
        ++g_fail; ++g_total;
        return;
    }
    nvm.clearAll(err);
    if (nvm.commit(&blob[0], blob.size(), 777u,
                   crc16_ccitt(&blob[0], blob.size() - 2), err) != ts::Ok
        || !rt.powerOn(nvm, 0, 5, fx.local, err)) {
        printf("ACTION [%s] sim setup failed: %s\n", name, err.c_str());
        ++g_fail; ++g_total;
        return;
    }

    sampler.configure(rt.config().samples, 0, 4096);
    wb.configure(rt.config().writes, 4096);
    wave.configure(rt.config().waves, 10, 32);

    plat_pc_reset_all();
    plat_pc_clear_nvm();
    plat_pc_set_nvm(0, &blob[0], (uint32_t)blob.size());
    if (sitdbg_early_init(&g_ctx, &fx.ic) != SITDBG_OK) {
        printf("ACTION [%s] core early_init failed\n", name);
        ++g_fail; ++g_total;
        return;
    }

    dm.sim = &mem;

    for (k = 1u; k <= cycles; ++k) {
        /* pre(k) on both sides: simulator does it here, the core did it at
         * the end of the previous cycle (and early_init did pre(1)). */
        wave.prepare(k);
        wb.prepare(k, mem);

        law_env(dm, k);

        wave.apply(0u, k, mem);
        sampler.collect(0u, mem);
        wb.apply(0u, k, mem);
        sitdbg_hook_entry_pc(&g_ctx, 0u);

        wave.apply(1u, k, mem);
        sampler.collect(1u, mem);
        wb.apply(1u, k, mem);
        sitdbg_hook_entry_pc(&g_ctx, 1u);

        wave.apply(2u, k, mem);
        sampler.collect(2u, mem);
        wb.apply(2u, k, mem);
        sitdbg_hook_entry_pc(&g_ctx, 2u);

        law_mid(dm, k);

        wave.apply(3u, k, mem);
        sampler.collect(3u, mem);
        wb.apply(3u, k, mem);
        sitdbg_hook_entry_pc(&g_ctx, 3u);

        law_late(dm, k);

        wave.apply(4u, k, mem);
        sampler.collect(4u, mem);
        wb.apply(4u, k, mem);
        sitdbg_hook_entry_pc(&g_ctx, 4u);

        {
            size_t i;
            for (i = 0; i < sizeof(exact_checks) / sizeof(exact_checks[0]); ++i) {
                long d = 0;
                if (cmp_word(mem, exact_checks[i], name, &d) == 0) {
                    return;                  /* already counted */
                }
            }
            if (cmp_word(mem, wave_checks[0], name, &maxd_wave) == 0
                || cmp_word(mem, wave_checks[1], name, &maxd_tri) == 0
                || cmp_word(mem, wave_checks[2], name, &maxd_out) == 0) {
                return;
            }
            /* R2 slots 0..7 must match the sampler, wave slots with 2 LSB */
            {
                uint16_t s;
                for (s = 0u; s < 8u; ++s) {
                    const uint32_t sv = sampler.slotAt(s);
                    const uint32_t cv = g_ctx.r2[s];
                    const long diff = (long)((int64_t)sv - (int64_t)cv);
                    const long ad = (diff < 0) ? -diff : diff;
                    const int tol = (s == 0u || s == 7u) ? 2 : 0;

                    ++g_total;
                    if (ad > tol) {
                        ++g_fail;
                        printf("ACTION DIFF [%s] slot%u core=%u sim=%u\n",
                               name, (unsigned)s, cv, sv);
                        return;
                    }
                }
            }
        }

        /* post/pre run after the comparison: the simulator does its
         * prepare(k+1) at the start of the next cycle, so comparing after
         * pre(k+1) would see the core one step ahead. */
        post_segment(&g_ctx, k);
        pre_segment(&g_ctx, k + 1u, 1);
    }

    printf("ACTION [%s] cycles=%u max|dev| wave=%ld tri=%ld sweep=%ld\n",
           name, (unsigned)cycles, maxd_wave, maxd_tri, maxd_out);
}

/* ==================================================================
 * 19a-3: frame byte equality against the simulator's own encoders
 * ================================================================== */
static void run_frame_bytes()
{
    uint8_t mine[128];
    uint8_t sim[128];
    uint32_t len;
    uint32_t i;
    const uint8_t flags = (uint8_t)(SIT_TXF_INCOMPLETE | SIT_TXF_CFG_SEQ_LSB);
    const uint32_t slots[3] = { 0x11223344u, 0x89ABCDEFu, 0x00000000u };

    /* TxFrame: same arguments must produce the same bytes */
    len = proto_encode_tx_frame(mine, sizeof(mine), 0x1234u, 3u, flags, slots, 3u);
    {
        const size_t slen = ts::buildTxFrame(sim, sizeof(sim), 0x1234u, 3u,
                                             flags, slots, 3u);
        check_eq("txFrame.len", "frames", (long)len, (long)slen);
        ++g_total;
        if (len != slen || memcmp(mine, sim, len) != 0) {
            ++g_fail;
            printf("FRAME DIFF [txFrame] len cores=%u sim=%u\n",
                   (unsigned)len, (unsigned)slen);
        }
    }

    /* 0x14 status: fill the same DbgStatus values as the core context and
     * compare the 29 byte payload, CRC included */
    {
        uint8_t p[SIT_DBG_STATUS_LEN];
        ts::DbgStatus st;
        const uint32_t n = status_build_payload(&g_ctx, p, sizeof(p));
        const bool loaded = (g_ctx.cfg.loaded != 0u);
        const uint16_t unreg = g_ctx.disp.unreg_mask;
        const bool go = (g_ctx.r1.go_released != 0u);

        st.cpuId = g_ctx.init.cpu_id;
        st.state = ts::statusState(loaded, unreg, go);
        st.flags = ts::statusFlags(loaded, unreg, go, true);
        st.goState = SIT_DBG_GO_AUTO;
        st.bpUsed = (uint8_t)g_ctx.disp.registered_mask;   /* 0x1F -> popcount 5 */
        st.bpUsed = 5u;
        st.bpLimit = g_ctx.init.bp_limit;
        st.unregMask = unreg;
        st.missMask = 0u;
        st.bootSeq = g_ctx.diag.boot_seq;
        st.configSeq = g_ctx.cfg.seq;
        st.cycleCounter = g_ctx.r1.cycle_counter;
        st.txDrop = (uint16_t)g_ctx.diag.tx_drop;

        ++g_total;
        if (n != ts::buildDbgStatus(sim, sizeof(sim), st) || n != SIT_DBG_STATUS_LEN) {
            ++g_fail;
            printf("FRAME DIFF [status] len cores=%u\n", (unsigned)n);
        } else if (memcmp(p, sim, n) != 0) {
            ++g_fail;
            for (i = 0u; i < n; ++i) {
                if (p[i] != sim[i]) {
                    printf("FRAME DIFF [status] byte %u core=%u sim=%u\n",
                           (unsigned)i, p[i], sim[i]);
                    break;
                }
            }
        }
    }
}

int main()
{
    Fixture fx;

    run_one("baseline", spec_baseline(), fx);
    run_one("partial_points", spec_partial_points(), fx);
    run_one("no_samples", spec_no_samples(), fx);
    run_one("foreign_only", spec_foreign_only(), fx);
    run_one("many_groups", spec_many_groups(), fx);

    {
        Fixture bad;
        bad.mismatch(2, 0x1099u);
        run_one("addr_mismatch", spec_baseline(), bad);
    }
    {
        Fixture low;
        low.ic.bp_limit = 5;
        run_one("bp_limit_5", spec_baseline(), low);
    }

    run_action_chain("action_1000", 1000u);
    run_frame_bytes();

    printf("DIFF TESTS: %d/%d\n", g_total - g_fail, g_total);
    return (g_fail == 0) ? 0 : 1;
}
