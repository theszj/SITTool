/*
 * ts09_test.cpp —— TS09 写回动作离线验证（g++ 真编译真跑，不依赖 Qt）
 *
 * 覆盖 00 号文 §7 TS09 的全部判据：
 *   A 区间内 = 目标值；区间外不写
 *   B end+1 拍恢复原值，之后不再动（WR_DONE 单向）
 *   C shadow 只在首次激活取一次（区间内被控制律改写也不影响恢复值）
 *   D f32 位模式精确、i16 负数补码精确、u8/u32 边界
 *   E 非本 ppId 不写
 *   F 区间完全错过（配置过期）不写、不取 shadow
 *   G slot 越界 / width 非法 / 区间反了 / slot 重复 → 丢弃并计数
 *   H 未映射地址：按协议照写，计数
 *   I 周期路径零堆分配
 *   J 串联：配置块 → 控制律 → 写回 → 恢复（g_gain_scale 10~20 拍写 2000）
 *
 * 编译（在仓库根目录执行）：
 *   D:/MinGW/mingw64/bin/g++.exe -std=c++11 -Wall -Wextra -o ts09_test.exe \
 *     "docs/目标机仿真程序实施记录/tools/ts09_test.cpp" \
 *     UMSim_Convert/TargetSim/TsWriteback.cpp \
 *     UMSim_Convert/TargetSim/TsSampling.cpp \
 *     UMSim_Convert/TargetSim/TsControlLaw.cpp \
 *     UMSim_Convert/TargetSim/TsMemory.cpp \
 *     UMSim_Convert/TargetSim/TsRuntimeConfig.cpp \
 *     shared/proto/crc16.c \
 *     -IUMSim_Convert/TargetSim -Ishared/proto
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <new>
#include <string>
#include <vector>

#include "TsWriteback.h"
#include "TsSampling.h"
#include "TsControlLaw.h"
#include "TsMemory.h"
#include "TsTypes.h"

#include "../../../shared/proto/proto_def.h"
#include "../../../shared/proto/crc16.h"

using namespace ts;

static int g_fail = 0;
static int g_total = 0;

static unsigned long g_allocs = 0;

void *operator new(size_t n)
{
	++g_allocs;
	void *p = malloc(n ? n : 1);
	if (p == NULL)
	{
		throw std::bad_alloc();
	}
	return p;
}

void *operator new[](size_t n)
{
	++g_allocs;
	void *p = malloc(n ? n : 1);
	if (p == NULL)
	{
		throw std::bad_alloc();
	}
	return p;
}

void operator delete(void *p) noexcept { free(p); }
void operator delete[](void *p) noexcept { free(p); }
void operator delete(void *p, size_t) noexcept { free(p); }
void operator delete[](void *p, size_t) noexcept { free(p); }

static void check(const char *name, bool ok, const std::string &detail = "")
{
	++g_total;
	if (!ok)
	{
		++g_fail;
	}
	printf("[%s] %s%s\n", ok ? "PASS" : "FAIL", name,
		   detail.empty() ? "" : ("  " + detail).c_str());
}

static std::string hex32(uint32_t v)
{
	char b[32];
	snprintf(b, sizeof(b), "0x%08X", v);
	return std::string(b);
}

static RtWrite mkWrite(uint32_t addr, uint8_t type, uint8_t width, uint32_t target,
					   uint32_t start, uint32_t end, uint8_t ppId, uint16_t slot)
{
	RtWrite w;
	w.addr = addr;
	w.type = type;
	w.width = width;
	w.targetValue = target;
	w.startCycle = start;
	w.endCycle = end;
	w.ppId = ppId;
	w.slot = slot;
	return w;
}

static void putU16(std::vector<uint8_t> &v, uint16_t x)
{
	uint8_t b[2];
	writeBE16(b, x);
	v.insert(v.end(), b, b + 2);
}

static void putU32(std::vector<uint8_t> &v, uint32_t x)
{
	uint8_t b[4];
	writeBE32(b, x);
	v.insert(v.end(), b, b + 4);
}

int main()
{
	const uint32_t kGainAddr = 0x00401006u;		/* g_gain_scale u16 */

	/* ==============================================================
	 * A 区间内=目标值、区间外不写
	 * ============================================================== */
	{
		Memory mem;
		mem.writeU16(kGainAddr, 1000);

		std::vector<RtWrite> v;
		v.push_back(mkWrite(kGainAddr, (uint8_t)SIT_TYPE_U16, 2, 2000, 5, 9, 2, 0));

		WriteBack wb;
		wb.configure(v, 0);

		wb.prepare(4, mem);				/* start 之前 */
		wb.apply(2, 4, mem);
		check("A1 start 之前不写", mem.readU16(kGainAddr) == 1000u);
		check("A2 start 之前状态仍 IDLE", wb.stateAt(0) == (uint8_t)WrIdle);

		wb.prepare(5, mem);				/* 首次进入区间 */
		check("A3 进区间取到原值 shadow", wb.shadowValidAt(0) && wb.shadowAt(0) == 1000u,
			  hex32(wb.shadowAt(0)));

		wb.apply(2, 5, mem);
		check("A4 区间内写目标值", mem.readU16(kGainAddr) == 2000u,
			  std::to_string(mem.readU16(kGainAddr)));
		check("A5 状态转 ACTIVE", wb.stateAt(0) == (uint8_t)WrActive);

		/* 区间内每拍都写：6..9 再走四拍 */
		for (uint32_t k = 6; k <= 9; ++k)
		{
			wb.prepare(k, mem);
			wb.apply(2, k, mem);
		}
		check("A6 区间末拍仍为目标值", mem.readU16(kGainAddr) == 2000u);
		check("A6b 区间内每拍都写（5 次）", wb.stats().writes == 5,
			  "writes=" + std::to_string(wb.stats().writes));

		wb.prepare(10, mem);			/* end+1：恢复 */
		check("A7 end+1 拍恢复原值", mem.readU16(kGainAddr) == 1000u);
		check("A8 状态转 DONE", wb.stateAt(0) == (uint8_t)WrDone);

		wb.prepare(11, mem);
		wb.apply(2, 11, mem);
		check("A9 恢复后不再写", mem.readU16(kGainAddr) == 1000u);
		check("A10 统计：1 次激活 / 5 次写 / 1 次恢复",
			  wb.stats().activations == 1 && wb.stats().writes == 5
			  && wb.stats().restores == 1,
			  "a=" + std::to_string(wb.stats().activations)
			  + " w=" + std::to_string(wb.stats().writes)
			  + " r=" + std::to_string(wb.stats().restores));
	}

	/* ==============================================================
	 * B/C shadow 只取一次：区间内被外部改写也不影响恢复值
	 * ============================================================== */
	{
		Memory mem;
		mem.writeU16(kGainAddr, 1111);

		std::vector<RtWrite> v;
		v.push_back(mkWrite(kGainAddr, (uint8_t)SIT_TYPE_U16, 2, 2222, 3, 6, 2, 0));

		WriteBack wb;
		wb.configure(v, 0);

		wb.prepare(3, mem);
		wb.apply(2, 3, mem);
		check("B1 首次写目标", mem.readU16(kGainAddr) == 2222u);

		/* 模拟控制律在区间内又把这个变量改了（真机上完全可能） */
		mem.writeU16(kGainAddr, 3333);
		wb.prepare(4, mem);
		wb.apply(2, 4, mem);
		check("B2 区间内仍写目标值", mem.readU16(kGainAddr) == 2222u);
		check("B3 shadow 未被刷新", wb.shadowAt(0) == 1111u, hex32(wb.shadowAt(0)));

		wb.prepare(7, mem);
		check("B4 恢复的是首次原值（不是 3333）", mem.readU16(kGainAddr) == 1111u,
			  std::to_string(mem.readU16(kGainAddr)));
	}

	/* ==============================================================
	 * D 位模式精确：f32 / i16 负数 / u8 / u32
	 * ============================================================== */
	{
		Memory mem;
		const uint32_t aF32 = 0x00401000u;		/* g_pitch_cmd f32 */
		const uint32_t aI16 = 0x00401004u;		/* g_pitch_rate i16 */
		const uint32_t aU8  = 0x00401030u;
		const uint32_t aU32 = 0x00401010u;		/* g_status_word u32 */

		mem.writeU32(aF32, 0);
		mem.writeU16(aI16, 0);
		mem.writeU8(aU8, 0);
		mem.writeU32(aU32, 0);

		std::vector<RtWrite> v;
		v.push_back(mkWrite(aF32, (uint8_t)SIT_TYPE_F32, 4, 0x3F800000u, 1, 3, 2, 0));
		v.push_back(mkWrite(aI16, (uint8_t)SIT_TYPE_I16, 2, 0x0000FFFEu, 1, 3, 2, 1));
		v.push_back(mkWrite(aU8, (uint8_t)SIT_TYPE_U8, 1, 0xABu, 1, 3, 2, 2));
		v.push_back(mkWrite(aU32, (uint8_t)SIT_TYPE_U32, 4, 0xDEADBEEFu, 1, 3, 2, 3));

		WriteBack wb;
		wb.configure(v, 0);
		wb.prepare(1, mem);
		wb.apply(2, 1, mem);

		check("D1 f32 位模式精确（1.0f）", mem.readU32(aF32) == 0x3F800000u,
			  hex32(mem.readU32(aF32)));
		check("D2 i16 负数补码精确（-2）", mem.readU16(aI16) == 0xFFFEu,
			  hex32(mem.readU16(aI16)));
		check("D3 u8 只写低字节", mem.readU8(aU8) == 0xABu);
		check("D4 u32 四字节精确", mem.readU32(aU32) == 0xDEADBEEFu);

		/* 相邻字节不被踩：写完 aU8 后，aU8+1 仍是 0 */
		mem.writeU8(aU8 + 1, 0);
		wb.prepare(2, mem);
		wb.apply(2, 2, mem);
		check("D5 1 字节写不越界", mem.readU8(aU8 + 1) == 0);
	}

	/* ==============================================================
	 * E 非本 ppId 不写
	 * ============================================================== */
	{
		Memory mem;
		mem.writeU16(kGainAddr, 1000);

		std::vector<RtWrite> v;
		v.push_back(mkWrite(kGainAddr, (uint8_t)SIT_TYPE_U16, 2, 2000, 1, 5, 2, 0));

		WriteBack wb;
		wb.configure(v, 0);
		wb.prepare(2, mem);

		wb.apply(1, 2, mem);
		check("E1 非本 ppId 不写", mem.readU16(kGainAddr) == 1000u);
		check("E2 非本 ppId 不计 writes", wb.stats().writes == 0);

		wb.apply(2, 2, mem);
		check("E3 本 ppId 才写", mem.readU16(kGainAddr) == 2000u && wb.stats().writes == 1);
	}

	/* ==============================================================
	 * F 区间完全错过：不激活、不取 shadow、不写
	 * ============================================================== */
	{
		Memory mem;
		mem.writeU16(kGainAddr, 1000);

		std::vector<RtWrite> v;
		v.push_back(mkWrite(kGainAddr, (uint8_t)SIT_TYPE_U16, 2, 2000, 5, 9, 2, 0));

		WriteBack wb;
		wb.configure(v, 0);
		wb.prepare(20, mem);
		wb.apply(2, 20, mem);

		check("F1 错过区间不写", mem.readU16(kGainAddr) == 1000u);
		check("F2 状态仍 IDLE", wb.stateAt(0) == (uint8_t)WrIdle);
		check("F3 不取 shadow", !wb.shadowValidAt(0));
	}

	/* ==============================================================
	 * G 配置非法：slot 越界 / width / 区间 / slot 重复
	 * ============================================================== */
	{
		Memory mem;
		std::vector<RtWrite> v;
		v.push_back(mkWrite(kGainAddr, (uint8_t)SIT_TYPE_U16, 2, 1, 1, 2, 2, 0));	/* 合法 */
		v.push_back(mkWrite(kGainAddr, (uint8_t)SIT_TYPE_U16, 2, 1, 1, 2, 2, 9));	/* slot 越界 */
		v.push_back(mkWrite(kGainAddr, (uint8_t)SIT_TYPE_F64, 8, 1, 1, 2, 2, 1));	/* width 8 */
		v.push_back(mkWrite(kGainAddr, (uint8_t)SIT_TYPE_U32, 3, 1, 1, 2, 2, 2));	/* width 3 */
		v.push_back(mkWrite(kGainAddr, (uint8_t)SIT_TYPE_U16, 2, 1, 9, 5, 2, 3));	/* start>end */
		v.push_back(mkWrite(kGainAddr, (uint8_t)SIT_TYPE_U16, 2, 1, 1, 2, 2, 0));	/* slot 重复 */

		WriteBack wb;
		wb.configure(v, 4);				/* 容量 4：slot 9 越界 */

		check("G1 只保留 1 条合法", wb.count() == 1, "count=" + std::to_string(wb.count()));
		check("G2 slot 越界计数", wb.stats().wrapErr == 1);
		check("G3 width 非法计数（8 与 3）", wb.stats().badWidth == 2,
			  "badWidth=" + std::to_string(wb.stats().badWidth));
		check("G4 区间反了计数", wb.stats().badRange == 1);
		check("G5 slot 重复计数", wb.stats().slotDup == 1);
		check("G6 entries 与 count 一致", wb.stats().entries == wb.count());
		(void)mem;
	}

	/* ==============================================================
	 * H 未映射地址：照写并计数
	 * ============================================================== */
	{
		Memory mem;
		std::vector<RtWrite> v;
		v.push_back(mkWrite(0x00600000u, (uint8_t)SIT_TYPE_U32, 4, 0x5A5A5A5Au, 1, 3, 2, 0));

		WriteBack wb;
		wb.configure(v, 0);
		wb.prepare(1, mem);
		wb.apply(2, 1, mem);

		check("H1 未映射地址仍写入（仿真约定）", mem.readU32(0x00600000u) == 0x5A5A5A5Au);
		check("H2 读 shadow 计一次 unmapped", wb.stats().unmapped == 2,
			  "unmapped=" + std::to_string(wb.stats().unmapped));
		/* 1 次读 shadow + 1 次写目标 = 2 */
	}

	/* ==============================================================
	 * K 复位（0x03/0x04）：区间中途复位不得留下 ACTIVE 的陈旧状态
	 * ============================================================== */
	{
		Memory mem;
		mem.writeU16(kGainAddr, 1000);

		std::vector<RtWrite> v;
		v.push_back(mkWrite(kGainAddr, (uint8_t)SIT_TYPE_U16, 2, 2000, 5, 9, 2, 0));

		WriteBack wb;
		wb.configure(v, 0);
		wb.prepare(5, mem);
		wb.apply(2, 5, mem);
		check("K1 复位前已 ACTIVE", wb.stateAt(0) == (uint8_t)WrActive
			  && mem.readU16(kGainAddr) == 2000u);

		wb.reset();
		check("K2 复位后回 IDLE、shadow 失效",
			  wb.stateAt(0) == (uint8_t)WrIdle && !wb.shadowValidAt(0));

		/* 复位后拍号重新从 0 开始，若状态仍是 ACTIVE，一越过 end 就会把陈旧 shadow 写回。
		   这里直接跳到区间之后，验证"什么都不做" */
		wb.prepare(20, mem);
		check("K3 复位后区间外不回写", mem.readU16(kGainAddr) == 2000u);
		check("K4 复位后统计不新增恢复", wb.stats().restores == 0);
	}

	/* ==============================================================
	 * I 周期路径零堆分配
	 * ============================================================== */
	{
		Memory mem;
		mem.writeU16(kGainAddr, 1000);

		std::vector<RtWrite> v;
		v.push_back(mkWrite(kGainAddr, (uint8_t)SIT_TYPE_U16, 2, 2000, 10, 5000, 2, 0));

		WriteBack wb;
		wb.configure(v, 0);

		for (uint32_t k = 0; k < 20; ++k)		/* 预热 */
		{
			wb.prepare(k, mem);
			wb.apply(2, k, mem);
		}

		const unsigned long before = g_allocs;
		for (uint32_t k = 20; k < 1020; ++k)
		{
			wb.prepare(k, mem);
			wb.apply(2, k, mem);
		}
		const unsigned long after = g_allocs;
		check("I1 2000 次 prepare+apply 零堆分配", after == before,
			  "allocs=" + std::to_string(after - before));
	}

	/* ==============================================================
	 * J 串联：配置块 → 控制律 + 采集 + 写回
	 * ============================================================== */
	{
		std::vector<SimVar> vars;
		{
			struct V { const char *n; uint32_t a; uint8_t t; uint8_t w; VarBehavior b; double init; double amp; double period; };
			const V vv[] = {
				{ "g_pitch_cmd",   0x00401000u, (uint8_t)SIT_TYPE_F32,   4, VarConst,   0.0,    0.0,   100.0 },
				{ "g_pitch_rate",  0x00401004u, (uint8_t)SIT_TYPE_I16,   2, VarDerived, 0.0,    0.0,   100.0 },
				{ "g_gain_scale",  0x00401006u, (uint8_t)SIT_TYPE_U16,   2, VarConst,   1000.0, 0.0,   100.0 },
				{ "g_integral",    0x00401008u, (uint8_t)SIT_TYPE_F64,   8, VarDerived, 0.0,    0.0,   100.0 },
				{ "g_status_word", 0x00401010u, (uint8_t)SIT_TYPE_U32,   4, VarConst,   0.0,    0.0,   100.0 },
				{ "g_surface",     0x00401014u, (uint8_t)SIT_TYPE_ARRAY, 8, VarDerived, 0.0,    0.0,   100.0 },
				{ "g_counter",     0x0040101Cu, (uint8_t)SIT_TYPE_U32,   4, VarCounter, 0.0,    0.0,   100.0 },
				{ "g_sine",        0x00401020u, (uint8_t)SIT_TYPE_F32,   4, VarSine,    0.0,    10000.0, 200.0 }
			};
			for (size_t i = 0; i < sizeof(vv) / sizeof(vv[0]); ++i)
			{
				SimVar s;
				s.name = vv[i].n;
				s.addr = vv[i].a;
				s.type = vv[i].t;
				s.width = vv[i].w;
				s.behavior = vv[i].b;
				s.init = vv[i].init;
				s.amp = vv[i].amp;
				s.period = vv[i].period;
				vars.push_back(s);
			}
		}

		/* 配置块：5 点 + 6 条采集 + 1 条写回（10~20 拍写 2000） */
		std::vector<uint8_t> payload;
		payload.push_back(5);
		for (int i = 0; i < 5; ++i)
		{
			payload.push_back((uint8_t)i);
			putU32(payload, 0x00001000u + (uint32_t)i * 0x10u);
			payload.push_back(1);
			payload.push_back(4);
			putU32(payload, 0);
			payload.push_back(0);
		}
		putU16(payload, 7);
		struct S { uint32_t addr; uint8_t type; uint8_t width; uint8_t ppId; uint16_t slot; };
		const S ss[] = {
			{ 0x00401000u, (uint8_t)SIT_TYPE_F32,   4, 1, 0 },
			{ 0x0040101Cu, (uint8_t)SIT_TYPE_U32,   4, 1, 1 },
			{ 0x00401020u, (uint8_t)SIT_TYPE_F32,   4, 3, 2 },
			{ 0x00401008u, (uint8_t)SIT_TYPE_F64,   8, 3, 3 },
			{ 0x00401014u, (uint8_t)SIT_TYPE_I16,   2, 3, 5 },
			{ 0x00401016u, (uint8_t)SIT_TYPE_I16,   2, 3, 6 },
			{ 0x00401004u, (uint8_t)SIT_TYPE_I16,   2, 3, 7 }
		};
		for (size_t i = 0; i < sizeof(ss) / sizeof(ss[0]); ++i)
		{
			putU32(payload, (uint32_t)(i + 1));
			putU32(payload, ss[i].addr);
			payload.push_back(ss[i].type);
			payload.push_back(ss[i].width);
			payload.push_back(0);
			payload.push_back(ss[i].ppId);
			putU16(payload, ss[i].slot);
		}
		putU16(payload, 1);						/* write_cnt = 1 */
		putU32(payload, kGainAddr);
		payload.push_back((uint8_t)SIT_TYPE_U16);
		payload.push_back(2);
		putU32(payload, 2000);
		putU32(payload, 10);
		putU32(payload, 20);
		payload.push_back(2);					/* ppId = 2 */
		putU16(payload, 0);
		putU16(payload, 0);						/* wave_cnt */
		payload.push_back(0);
		putU32(payload, 0);

		std::vector<uint8_t> blob;
		putU32(blob, 0x574B4331u);
		putU16(blob, 2);
		putU16(blob, (uint16_t)payload.size());
		putU32(blob, 11);
		blob.insert(blob.end(), payload.begin(), payload.end());
		putU16(blob, crc16_ccitt(&blob[0], blob.size()));

		RuntimeConfig cfg;
		BlockCheck ck = BlockOk;
		const RtParse pr = parseBlock(&blob[0], blob.size(), cfg, &ck);
		check("J1 配置块解析通过（1 条写回）",
			  pr == RtParseOk && cfg.writes.size() == 1 && cfg.samples.size() == 7,
			  "writes=" + std::to_string(cfg.writes.size()));

		Memory mem;
		ControlLaw law;
		std::string missing;
		check("J2 控制律桩绑定完整", law.init(mem, vars, missing), missing);

		Sampler sp;
		sp.configure(cfg.samples, 0, 0);

		WriteBack wb;
		wb.configure(cfg.writes, 0);

		/* cmd 预置 100.0f，让控制律有非零响应 */
		{
			const float cmd = 100.0f;
			uint32_t bits = 0;
			memcpy(&bits, &cmd, 4);
			mem.writeU32(0x00401000u, bits);
		}

		struct HookCtx
		{
			Sampler *sp;
			WriteBack *wb;
			Memory *mem;
			uint16_t gainAt15;
			uint16_t gainAt21;
		};
		HookCtx ctx;
		ctx.sp = &sp;
		ctx.wb = &wb;
		ctx.mem = &mem;
		ctx.gainAt15 = 0;
		ctx.gainAt21 = 0;

		struct Thunk
		{
			static void call(void *p, uint8_t ppId, uint32_t cycle)
			{
				HookCtx *c = static_cast<HookCtx *>(p);
				c->sp->collect(ppId, *c->mem);
				c->wb->apply(ppId, cycle, *c->mem);
			}
		};
		law.setPointHook(&Thunk::call, &ctx);

		for (uint32_t k = 0; k < 26; ++k)
		{
			wb.prepare(k, mem);
			law.step(k, mem, true);

			if (k == 15)
			{
				ctx.gainAt15 = mem.readU16(kGainAddr);
			}
			if (k == 21)
			{
				ctx.gainAt21 = mem.readU16(kGainAddr);
			}
		}

		check("J3 第 15 拍增益 = 2000（区间内）", ctx.gainAt15 == 2000u,
			  std::to_string(ctx.gainAt15));
		check("J4 第 21 拍增益 = 1000（已恢复）", ctx.gainAt21 == 1000u,
			  std::to_string(ctx.gainAt21));
		check("J5 写 11 次（10..20 含两端）", wb.stats().writes == 11,
			  "writes=" + std::to_string(wb.stats().writes));
		check("J6 恢复 1 次", wb.stats().restores == 1);
		check("J7 采集未受影响（26 拍 × 7 条 = 182）", sp.stats().runs == 182,
			  "runs=" + std::to_string(sp.stats().runs));
		check("J8 全程无未映射", wb.stats().unmapped == 0 && sp.stats().unmapped == 0);
	}

	printf("\nTS09 offline test: %d/%d passed, %d failed\n",
		   g_total - g_fail, g_total, g_fail);
	return (g_fail == 0) ? 0 : 1;
}
