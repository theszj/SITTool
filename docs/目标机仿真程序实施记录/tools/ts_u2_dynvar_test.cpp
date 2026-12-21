/*
 * ts_u2_dynvar_test.cpp -- U2 任意 ELF 变量自动驱动（自增 / 正弦 / 恒定为 1 三循环）离线专项验证
 *
 * 覆盖 U2 三组核心判据（纯 C++11 + C 核心链接，不依赖 Qt）：
 *   A 任意外部 ELF 地址（f32/u16/f32/i16/u8/bool/f64/i8/u32）三循环验证：
 *     - idx % 3 == 0：自增（每拍 +1，bool 逐拍翻转）
 *     - idx % 3 == 1：正弦（带无符号防下溢偏置，u16 in [0,200], u8 in [50,150]）
 *     - idx % 3 == 2：恒定为 1（仅上电/复位写一次 1，每拍不覆写，允许 writes[] 改写后自动恢复）
 *   B TargetSim.xml 固有 8 变量物理模型不变；bypassPhysics=true 时切为纯三循环
 *   C 联合 sitdbg 核心闭环：外部地址 0x20008008（恒定为 1）经 writes[] 写目标值，
 *     同时验证 start_cycle=1（依赖 soft_reset 对齐 shadow=1.0）与 start_cycle=5 两窗口，
 *     窗口期内 TxFrame 回传目标值，窗口结束后下一拍自动恢复 1.0f
 */

#include <cmath>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <vector>

#include "TsControlLaw.h"
#include "TsMemory.h"
#include "proto_def.h"

extern "C" {
#include "sitdbg.h"
#include "platform.h"
#include "crc16.h"
}

using namespace ts;

static int g_total = 0;
static int g_fail = 0;

static void check(const char *name, bool ok)
{
	++g_total;
	if (!ok)
	{
		++g_fail;
		printf("[FAIL] %s\n", name);
	}
}

static uint32_t f32Bits(float f)
{
	uint32_t u = 0u;
	memcpy(&u, &f, 4);
	return u;
}

static float bitsToF32(uint32_t u)
{
	float f = 0.0f;
	memcpy(&f, &u, 4);
	return f;
}

static double bitsToF64(uint64_t u)
{
	double d = 0.0;
	memcpy(&d, &u, 8);
	return d;
}

static std::vector<SimVar> makeBaselineStaticVars()
{
	std::vector<SimVar> vars;
	struct InitDef { const char *n; uint32_t a; uint8_t t; uint8_t w; VarBehavior b; double i; double amp; double per; };
	const InitDef defs[8] = {
		{ "g_pitch_cmd",   0x00401000u, SIT_TYPE_F32,   4u, VarConst,   0.0,   0.0,  100.0 },
		{ "g_pitch_rate",  0x00401010u, SIT_TYPE_I16,   2u, VarDerived, 0.0,   0.0,  100.0 },
		{ "g_gain_scale",  0x00401020u, SIT_TYPE_U16,   2u, VarConst,   100.0, 0.0,  100.0 },
		{ "g_integral",    0x00401030u, SIT_TYPE_F64,   8u, VarDerived, 0.0,   0.0,  100.0 },
		{ "g_status_word", 0x00401040u, SIT_TYPE_U32,   4u, VarConst,   1.0,   0.0,  100.0 },
		{ "g_surface",     0x00401050u, SIT_TYPE_ARRAY, 8u, VarDerived, 0.0,   0.0,  100.0 },
		{ "g_counter",     0x00401060u, SIT_TYPE_U32,   4u, VarCounter, 0.0,   0.0,  100.0 },
		{ "g_sine",        0x00401070u, SIT_TYPE_I16,   2u, VarSine,    0.0, 100.0,  100.0 }
	};
	for (int i = 0; i < 8; ++i)
	{
		SimVar v;
		v.name = defs[i].n;
		v.addr = defs[i].a;
		v.type = defs[i].t;
		v.width = defs[i].w;
		v.behavior = defs[i].b;
		v.init = defs[i].i;
		v.amp = defs[i].amp;
		v.period = defs[i].per;
		vars.push_back(v);
	}
	return vars;
}

static void putU8(std::vector<uint8_t> &b, uint8_t v) { b.push_back(v); }
static void putU16(std::vector<uint8_t> &b, uint16_t v)
{
	b.push_back((uint8_t)(v >> 8));
	b.push_back((uint8_t)(v & 0xFFu));
}
static void putU32(std::vector<uint8_t> &b, uint32_t v)
{
	b.push_back((uint8_t)(v >> 24));
	b.push_back((uint8_t)(v >> 16));
	b.push_back((uint8_t)(v >> 8));
	b.push_back((uint8_t)(v & 0xFFu));
}

static std::vector<uint8_t> buildWriteBlob(uint32_t seq, uint32_t writeStart, uint32_t writeEnd,
										   uint32_t writeTargetBits)
{
	std::vector<uint8_t> b;
	putU32(b, SIT_CFG_MAGIC);
	putU16(b, SIT_CFG_VERSION);
	putU16(b, 0u);
	putU32(b, seq);

	/* 5 points: PP0..PP4 */
	putU8(b, 5u);
	for (uint8_t pp = 0u; pp < 5u; ++pp)
	{
		putU8(b, pp);
		putU32(b, 0x00001000u + (uint32_t)pp * 0x10u);
		putU8(b, 1u);
		putU8(b, (uint8_t)(5u - pp));
		putU32(b, 1u);
		putU8(b, 0x07u);
	}

	/* 3 samples on CPU0, PP3: f32@0x20008000, u16@0x20008004, f32@0x20008008 */
	putU16(b, 3u);
	struct SItem { uint32_t varId, addr; uint8_t type, width; uint16_t slot; };
	const SItem smp[3] = {
		{ 101u, 0x20008000u, SIT_TYPE_F32, 4u, 0u },
		{ 102u, 0x20008004u, SIT_TYPE_U16, 2u, 1u },
		{ 103u, 0x20008008u, SIT_TYPE_F32, 4u, 2u }
	};
	for (int i = 0; i < 3; ++i)
	{
		putU32(b, smp[i].varId);
		putU32(b, smp[i].addr);
		putU8(b, smp[i].type);
		putU8(b, smp[i].width);
		putU8(b, 0u);	/* cpuId */
		putU8(b, 3u);	/* ppId = PP3 */
		putU16(b, smp[i].slot);
	}

	/* 1 write on PP2: 0x20008008 (f32) */
	putU16(b, 1u);
	putU32(b, 0x20008008u);
	putU8(b, SIT_TYPE_F32);
	putU8(b, 4u);
	putU32(b, writeTargetBits);
	putU32(b, writeStart);
	putU32(b, writeEnd);
	putU8(b, 2u);		/* ppId = PP2 */
	putU16(b, 0u);		/* R3 slot 0 */

	/* 0 waves */
	putU16(b, 0u);

	/* goMode=auto, autoGoCycle=0 */
	putU8(b, 0u);
	putU32(b, 0u);

	const uint16_t payload = (uint16_t)(b.size() - SIT_CFG_HEAD_LEN);
	b[SIT_CFG_OFF_PAYLOAD_LEN] = (uint8_t)(payload >> 8);
	b[SIT_CFG_OFF_PAYLOAD_LEN + 1] = (uint8_t)(payload & 0xFFu);
	const uint16_t crc = crc16_ccitt(&b[0], b.size());
	putU16(b, crc);
	return b;
}

/* ------------------------------------------------------------------
 * Test A: 9 external ELF addresses across types
 * ------------------------------------------------------------------ */
static void testCyclicMultiType()
{
	Memory mem(4096);
	ControlLaw law;
	std::string missing;
	const std::vector<SimVar> base = makeBaselineStaticVars();
	check("A0: baseline static init ok", law.init(mem, base, missing));

	struct DynDef { uint32_t addr; uint8_t type; uint8_t width; };
	const DynDef defs[9] = {
		{ 0x20008000u, SIT_TYPE_F32,  4u }, /* 0: counter */
		{ 0x20008004u, SIT_TYPE_U16,  2u }, /* 1: sine [0..200] */
		{ 0x20008008u, SIT_TYPE_F32,  4u }, /* 2: const 1.0 */
		{ 0x2000800Cu, SIT_TYPE_I16,  2u }, /* 3: counter */
		{ 0x20008010u, SIT_TYPE_U8,   1u }, /* 4: sine [50..150] */
		{ 0x20008014u, SIT_TYPE_BOOL, 1u }, /* 5: const 1 */
		{ 0x20008018u, SIT_TYPE_BOOL, 1u }, /* 6: counter (toggle) */
		{ 0x20008020u, SIT_TYPE_I8,   1u }, /* 7: sine [-50..50] */
		{ 0x20008024u, SIT_TYPE_U32,  4u }  /* 8: const 1 */
	};
	std::vector<SimVar> dyn;
	for (uint32_t i = 0; i < 9u; ++i)
	{
		dyn.push_back(ControlLaw::makeCyclicVar(defs[i].addr, defs[i].type, defs[i].width, i));
	}
	law.setDynamicVars(mem, dyn, false);

	/* Const variables initialized to 1 immediately */
	check("A1: const f32 init == 1.0", std::fabs(bitsToF32(mem.readU32(0x20008008u)) - 1.0f) < 1e-5f);
	check("A2: const bool init == 1", mem.readU8(0x20008014u) == 1u);
	check("A3: const u32 init == 1", mem.readU32(0x20008024u) == 1u);

	/* Externally mutate const 0x20008008 to 99.0f: updateEnv must NOT clobber it */
	mem.writeU32(0x20008008u, f32Bits(99.0f));

	uint16_t u16Min = 65535u, u16Max = 0u;
	uint8_t u8Min = 255u, u8Max = 0u;
	int8_t i8Min = 127, i8Max = -128;
	bool counterOk = true;
	bool boolToggleOk = true;
	bool constPreserved = true;

	for (uint32_t c = 0u; c < 120u; ++c)
	{
		law.step(c, mem, false);
		if (std::fabs(bitsToF32(mem.readU32(0x20008000u)) - (float)(c + 1u)) > 1e-5f)
		{
			counterOk = false;
		}
		if ((int16_t)mem.readU16(0x2000800Cu) != (int16_t)(c + 1u))
		{
			counterOk = false;
		}
		if (mem.readU8(0x20008018u) != (((c + 1u) & 1u) ? 1u : 0u))
		{
			boolToggleOk = false;
		}
		const uint16_t s16 = mem.readU16(0x20008004u);
		if (s16 < u16Min) { u16Min = s16; }
		if (s16 > u16Max) { u16Max = s16; }
		const uint8_t s8 = mem.readU8(0x20008010u);
		if (s8 < u8Min) { u8Min = s8; }
		if (s8 > u8Max) { u8Max = s8; }
		const int8_t si8 = (int8_t)mem.readU8(0x20008020u);
		if (si8 < i8Min) { i8Min = si8; }
		if (si8 > i8Max) { i8Max = si8; }
		if (std::fabs(bitsToF32(mem.readU32(0x20008008u)) - 99.0f) > 1e-5f)
		{
			constPreserved = false;
		}
	}

	check("A4: counter f32 & i16 monotonic +1", counterOk);
	check("A5: counter bool alternates every cycle", boolToggleOk);
	check("A6: sine u16 strictly in [0,200] (no underflow)", u16Min == 0u && u16Max == 200u);
	check("A7: sine u8 strictly in [50,150] (no underflow)", u8Min == 50u && u8Max == 150u);
	check("A8: sine i8 strictly in [-50,50]", i8Min == -50 && i8Max == 50);
	check("A9: const var NOT clobbered across 120 steps", constPreserved);

	law.reset(mem);
	check("A10: reset restores const f32 to 1.0", std::fabs(bitsToF32(mem.readU32(0x20008008u)) - 1.0f) < 1e-5f);
}

/* ------------------------------------------------------------------
 * Test B: Built-in physics preserved by default; bypassed when requested
 * ------------------------------------------------------------------ */
static void testPhysicsPreservedAndBypass()
{
	const std::vector<SimVar> base = makeBaselineStaticVars();
	std::string missing;

	Memory memA(4096), memB(4096);
	ControlLaw lawA, lawB;
	check("B0: init A/B", lawA.init(memA, base, missing) && lawB.init(memB, base, missing));

	/* lawB has external dynVars with bypassPhysics=false */
	std::vector<SimVar> ext;
	ext.push_back(ControlLaw::makeCyclicVar(0x20009000u, SIT_TYPE_F32, 4u, 0u));
	lawB.setDynamicVars(memB, ext, false);

	memA.writeU32(0x00401000u, f32Bits(1000.0f));
	memB.writeU32(0x00401000u, f32Bits(1000.0f));
	bool samePhysics = true;
	for (uint32_t c = 0u; c < 20u; ++c)
	{
		lawA.step(c, memA, false);
		lawB.step(c, memB, false);
		if (memA.readU16(0x00401010u) != memB.readU16(0x00401010u)
			|| std::fabs(bitsToF64(memA.readU64(0x00401030u)) - bitsToF64(memB.readU64(0x00401030u))) > 1e-12
			|| memA.readU16(0x00401050u) != memB.readU16(0x00401050u)
			|| memA.readU32(0x00401060u) != memB.readU32(0x00401060u))
		{
			samePhysics = false;
		}
	}
	check("B1: built-in 8 vars identical when bypassPhysics=false", samePhysics);

	/* Now bypassPhysics=true on g_pitch_rate (0x00401010) as VarConst(1) */
	std::vector<SimVar> allDyn;
	allDyn.push_back(ControlLaw::makeCyclicVar(0x00401010u, SIT_TYPE_I16, 2u, 2u)); /* const 1 */
	lawB.setDynamicVars(memB, allDyn, true);
	for (uint32_t c = 0u; c < 10u; ++c)
	{
		lawB.step(c, memB, false);
	}
	check("B2: bypassPhysics stops physics overwrite on g_pitch_rate", memB.readU16(0x00401010u) == 1u);
}

/* ------------------------------------------------------------------
 * Test C: Core sitdbg + writes[] on external const=1 var + TxFrame verification
 * ------------------------------------------------------------------ */
struct CoreHarness
{
	Memory mem;
	ControlLaw law;
	sitdbg_ctx_t ctx;
	std::vector<uint8_t> nvmBlob;
	uint32_t bootSeq;
	std::vector< std::vector<uint8_t> > txFrames;

	CoreHarness() : mem(4096), bootSeq(0u)
	{
		memset(&ctx, 0, sizeof(ctx));
	}

	static int hMemRead(void *u, uint32_t addr, uint8_t width, uint32_t *out)
	{
		CoreHarness *self = (CoreHarness *)u;
		uint8_t buf[4] = { 0, 0, 0, 0 };
		if (!self->mem.readMapped(addr, buf, width)) { return -1; }
		uint32_t v = 0u;
		for (uint8_t i = 0; i < width; ++i) { v = (v << 8) | buf[i]; }
		*out = v;
		return 0;
	}
	static int hMemWrite(void *u, uint32_t addr, uint8_t width, uint32_t val)
	{
		CoreHarness *self = (CoreHarness *)u;
		uint8_t buf[4] = { 0, 0, 0, 0 };
		for (uint8_t i = 0; i < width; ++i)
		{
			buf[width - 1u - i] = (uint8_t)(val & 0xFFu);
			val >>= 8;
		}
		return self->mem.writeMapped(addr, buf, width) ? 0 : -1;
	}
	static int hMemPremap(void *u, uint32_t addr, uint32_t width)
	{
		((CoreHarness *)u)->mem.premapRange(addr, width);
		return 0;
	}
	static int hNvmRead(void *u, uint8_t slot, uint8_t *buf, uint32_t cap, uint32_t *outLen)
	{
		CoreHarness *self = (CoreHarness *)u;
		if (slot != 0u || self->nvmBlob.empty() || self->nvmBlob.size() > cap) { return -1; }
		memcpy(buf, &self->nvmBlob[0], self->nvmBlob.size());
		*outLen = (uint32_t)self->nvmBlob.size();
		return 0;
	}
	static int hNvmBootSeq(void *u, uint32_t *out)
	{
		*out = ++(((CoreHarness *)u)->bootSeq);
		return 0;
	}
	static int hUdpSend(void *u, const uint8_t *buf, uint32_t len)
	{
		CoreHarness *self = (CoreHarness *)u;
		if (len >= 2u && ((uint16_t)buf[0] << 8 | buf[1]) == SIT_HEAD_TX_FRAME)
		{
			self->txFrames.push_back(std::vector<uint8_t>(buf, buf + len));
		}
		return 0;
	}
	static void onPointHook(void *u, uint8_t ppId, uint32_t)
	{
		CoreHarness *self = (CoreHarness *)u;
		const uint32_t addr = 0x00001000u + (uint32_t)ppId * 0x10u;
		if (plat_pc_is_addr_enabled(self, addr) != 0)
		{
			sitdbg_hook_entry_pc(&self->ctx, ppId);
		}
	}
};

static uint32_t be32At(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
		 | ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

static void runWriteRestoreScenario(const char *tag, uint32_t seq, uint32_t startCyc,
									uint32_t endCyc, float targetVal)
{
	CoreHarness h;
	plat_pc_host_t ops;
	memset(&ops, 0, sizeof(ops));
	ops.mem_read = &CoreHarness::hMemRead;
	ops.mem_write = &CoreHarness::hMemWrite;
	ops.mem_premap = &CoreHarness::hMemPremap;
	ops.nvm_read = &CoreHarness::hNvmRead;
	ops.nvm_boot_seq = &CoreHarness::hNvmBootSeq;
	ops.udp_send = &CoreHarness::hUdpSend;

	std::string missing;
	h.law.init(h.mem, makeBaselineStaticVars(), missing);
	h.law.setPointHook(&CoreHarness::onPointHook, &h);
	h.nvmBlob = buildWriteBlob(seq, startCyc, endCyc, f32Bits(targetVal));

	if (plat_pc_bind(&h, &ops) != 0)
	{
		check(tag, false);
		return;
	}

	sitdbg_init_cfg_t ic;
	memset(&ic, 0, sizeof(ic));
	ic.plat_user = &h;
	ic.cpu_id = 0u;
	ic.bp_limit = 5u;
	ic.cycle_us = 10000u;
	ic.spin_ms = 1u;
	ic.wait_budget_ms = 20u;
	ic.local_point_cnt = 5u;
	for (uint8_t pp = 0u; pp < 5u; ++pp)
	{
		ic.local_points[pp].pp_id = pp;
		ic.local_points[pp].addr = 0x00001000u + (uint32_t)pp * 0x10u;
	}

	const int rc = sitdbg_early_init(&h.ctx, &ic);
	char nameBuf[96];
	snprintf(nameBuf, sizeof(nameBuf), "%s: early_init OK", tag);
	check(nameBuf, rc == SITDBG_OK);

	/* Simulate TsInstance::syncDynamicVarsFromCore(true) */
	std::vector<SimVar> dynVars;
	dynVars.push_back(ControlLaw::makeCyclicVar(0x20008000u, SIT_TYPE_F32, 4u, 0u));
	dynVars.push_back(ControlLaw::makeCyclicVar(0x20008004u, SIT_TYPE_U16, 2u, 1u));
	dynVars.push_back(ControlLaw::makeCyclicVar(0x20008008u, SIT_TYPE_F32, 4u, 2u));
	h.law.setDynamicVars(h.mem, dynVars, false);
	(void)sitdbg_cmd_soft_reset(&h.ctx);
	sitdbg_task_init(&h.ctx);

	for (uint32_t cyc = 0u; cyc < 20u; ++cyc)
	{
		h.law.step(cyc, h.mem, true);
		(void)sitdbg_task_poll(&h.ctx);
	}

	snprintf(nameBuf, sizeof(nameBuf), "%s: captured 20 TxFrames", tag);
	check(nameBuf, h.txFrames.size() == 20u);

	bool slotsOk = (h.txFrames.size() == 20u);
	for (size_t i = 0; i < h.txFrames.size(); ++i)
	{
		const std::vector<uint8_t> &fr = h.txFrames[i];
		/* header 6B + 3 slots * 4B + crc 2B = 20B */
		if (fr.size() < 20u) { slotsOk = false; break; }
		const uint32_t k = (uint32_t)i + 1u;
		const float s0 = bitsToF32(be32At(&fr[6]));
		const uint32_t s1 = be32At(&fr[10]);
		const float s2 = bitsToF32(be32At(&fr[14]));
		const float wantS2 = (k >= startCyc && k <= endCyc) ? targetVal : 1.0f;
		if (std::fabs(s0 - (float)k) > 1e-4f || s1 > 200u || std::fabs(s2 - wantS2) > 1e-4f)
		{
			printf("  [%s] k=%u got s0=%g s1=%u s2=%g (want s2=%g)\n",
				   tag, k, (double)s0, s1, (double)s2, (double)wantS2);
			slotsOk = false;
		}
	}
	snprintf(nameBuf, sizeof(nameBuf), "%s: TxFrame slots match write+restore", tag);
	check(nameBuf, slotsOk);

	(void)plat_pc_unbind(&h);
}

int main()
{
	testCyclicMultiType();
	testPhysicsPreservedAndBypass();
	runWriteRestoreScenario("C1(start=1..10,target=99)", 5001u, 1u, 10u, 99.0f);
	runWriteRestoreScenario("C2(start=5..12,target=42)", 5002u, 5u, 12u, 42.0f);

	printf("U2_DYNVAR_TESTS: %d/%d\n", g_total - g_fail, g_total);
	return (g_fail == 0) ? 0 : 1;
}
