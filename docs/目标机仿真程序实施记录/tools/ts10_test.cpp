/*
 * ts10_test.cpp —— TS10 波形注入离线验证（g++ 真编译真跑，不依赖 Qt）
 *
 * 覆盖 00 号文 §7 TS10 的全部判据：
 *   A 阶跃在 start 拍出现；区间外不写、区间后保持末值
 *   B 阶跃写整型时按工程量四舍五入
 *   C 三角峰值 = ±amp、谷值 = -amp（先钳位再反向）
 *   D 扫频过零间隔逐段变短，终点步进 ≈ fEnd
 *   E 叠加：f32 按数值相加（不是位模式相加）、整型饱和不回绕
 *   F 非本 ppId 不写
 *   G 非法配置：频率/区间/类型/注入方式/slot
 *   H 复位：相位与三角状态归零
 *   I 周期路径零堆分配
 *   J 串联：配置块 → 控制律 → 注入(PP0) → 采集(PP1) 同拍回读
 *
 * 编译（在仓库根目录执行）：
 *   D:/MinGW/mingw64/bin/g++.exe -std=c++11 -Wall -Wextra -o ts10_test.exe \
 *     "docs/目标机仿真程序实施记录/tools/ts10_test.cpp" \
 *     UMSim_Convert/TargetSim/TsWave.cpp \
 *     UMSim_Convert/TargetSim/TsSampling.cpp \
 *     UMSim_Convert/TargetSim/TsWriteback.cpp \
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

#include "TsWave.h"
#include "TsSampling.h"
#include "TsWriteback.h"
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

static std::string num(double v)
{
	char b[64];
	snprintf(b, sizeof(b), "%.6f", v);
	return std::string(b);
}

/* Q16.16 幅值：工程量 → 编码值 */
static uint32_t q16(double eng)
{
	return (uint32_t)(int32_t)(eng * 65536.0);
}

static RtWave mkWave(uint8_t type, uint8_t tType, uint8_t tWidth, double amp,
					 uint32_t freq, uint32_t freqEnd, uint32_t start, uint32_t end,
					 uint32_t addr, uint8_t mode, uint8_t ppId, uint16_t slot)
{
	RtWave w;
	w.waveType = type;
	w.targetType = tType;
	w.targetWidth = tWidth;
	w.amp = q16(amp);
	w.freq = freq;
	w.freqEnd = freqEnd;
	w.startCycle = start;
	w.endCycle = end;
	w.targetAddr = addr;
	w.injectMode = mode;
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

/* f32 位模式 */
static uint32_t f32bits(double v)
{
	const float f = (float)v;
	uint32_t b = 0;
	memcpy(&b, &f, 4);
	return b;
}

int main()
{
	const uint32_t kCmdAddr = 0x00401000u;		/* g_pitch_cmd f32 */
	const uint32_t kGainAddr = 0x00401006u;		/* g_gain_scale u16 */

	/* ==============================================================
	 * A 阶跃：start 拍出现、区间外不写、区间后保持末值
	 * ============================================================== */
	{
		Memory mem;
		std::vector<RtWave> v;
		v.push_back(mkWave(WaveStep, (uint8_t)SIT_TYPE_F32, 4, 1.0,
						   1, 0, 5, 9, kCmdAddr, 0, 0, 0));

		WaveInjector wj;
		wj.configure(v, 10, 0);

		wj.prepare(4);
		wj.apply(0, 4, mem);
		check("A1 start 之前不写", mem.readU32(kCmdAddr) == 0u);

		wj.prepare(5);
		wj.apply(0, 5, mem);
		check("A2 start 拍即为满幅", mem.readU32(kCmdAddr) == 0x3F800000u,
			  hex32(mem.readU32(kCmdAddr)));

		for (uint32_t k = 6; k <= 9; ++k)
		{
			wj.prepare(k);
			wj.apply(0, k, mem);
		}
		check("A3 区间末拍仍为满幅", mem.readU32(kCmdAddr) == 0x3F800000u);

		wj.prepare(10);
		wj.apply(0, 10, mem);
		check("A4 区间后不写、保持末值", mem.readU32(kCmdAddr) == 0x3F800000u);
		check("A5 写 5 次（5..9）", wj.stats().applied == 5,
			  "applied=" + std::to_string(wj.stats().applied));
	}

	/* ==============================================================
	 * B 阶跃写整型：按工程量四舍五入
	 * ============================================================== */
	{
		Memory mem;
		mem.writeU16(kGainAddr, 1000);

		std::vector<RtWave> v;
		v.push_back(mkWave(WaveStep, (uint8_t)SIT_TYPE_U16, 2, 100.5,
						   1, 0, 1, 2, kGainAddr, 0, 2, 0));

		WaveInjector wj;
		wj.configure(v, 10, 0);
		wj.prepare(1);
		wj.apply(2, 1, mem);
		check("B1 100.5 四舍五入到 101", mem.readU16(kGainAddr) == 101u,
			  std::to_string(mem.readU16(kGainAddr)));

		/* 负值：-3.5 → -4（远离零） */
		std::vector<RtWave> v2;
		v2.push_back(mkWave(WaveStep, (uint8_t)SIT_TYPE_I16, 2, -3.5,
							1, 0, 1, 2, 0x00401004u, 0, 2, 0));
		WaveInjector wj2;
		wj2.configure(v2, 10, 0);
		wj2.prepare(1);
		wj2.apply(2, 1, mem);
		check("B2 -3.5 四舍五入到 -4", mem.readU16(0x00401004u) == (uint16_t)(int16_t)-4,
			  std::to_string((int)(int16_t)mem.readU16(0x00401004u)));
	}

	/* ==============================================================
	 * C 三角：峰值 ±amp、谷值 -amp，先钳位再反向
	 * ============================================================== */
	{
		Memory mem;
		std::vector<RtWave> v;
		/* 1 Hz、10 ms 周期 → 100 拍一个周期，half = 50 拍 */
		v.push_back(mkWave(WaveTri, (uint8_t)SIT_TYPE_F32, 4, 1.0,
						   1, 0, 0, 200, kCmdAddr, 0, 0, 0));

		WaveInjector wj;
		wj.configure(v, 10, 0);

		wj.prepare(0);
		wj.apply(0, 0, mem);
		check("C1 起点为谷值 -amp", wj.valueAt(0) == -1.0,
			  num(wj.valueAt(0)));

		double lo = 1e9;
		double hi = -1e9;
		double atPeak = 0.0;
		for (uint32_t k = 1; k <= 110; ++k)
		{
			wj.prepare(k);
			wj.apply(0, k, mem);
			const double x = wj.valueAt(0);
			if (x < lo) lo = x;
			if (x > hi) hi = x;
			if (k == 50) atPeak = x;	/* half = 50 拍：第 50 次推进到峰值 */
		}

		check("C2 峰值恰为 +amp（钳位生效）", hi == 1.0, num(hi));
		check("C3 谷值恰为 -amp（钳位生效）", lo == -1.0, num(lo));
		check("C4 半周期（50 拍）到达峰值", atPeak == 1.0, num(atPeak));
	}

	/* ==============================================================
	 * D 扫频：过零间隔逐段变短；终点步进 ≈ fEnd
	 * ============================================================== */
	{
		Memory mem;
		std::vector<RtWave> v;
		/* 2 Hz → 20 Hz，300 拍（3 s） */
		v.push_back(mkWave(WaveSweep, (uint8_t)SIT_TYPE_F32, 4, 1.0,
						   2, 20, 0, 300, kCmdAddr, 0, 0, 0));

		WaveInjector wj;
		wj.configure(v, 10, 0);

		std::vector<uint32_t> crossings;
		double prev = 0.0;
		for (uint32_t k = 0; k <= 300; ++k)
		{
			wj.prepare(k);
			wj.apply(0, k, mem);
			const double cur = wj.valueAt(0);
			if (k > 0 && prev <= 0.0 && cur > 0.0)
			{
				crossings.push_back(k);
			}
			prev = cur;
		}

		bool shrink = (crossings.size() >= 3);
		if (shrink)
		{
			const uint32_t firstGap = crossings[1] - crossings[0];
			const uint32_t lastGap = crossings[crossings.size() - 1]
				- crossings[crossings.size() - 2];
			shrink = (lastGap * 2 < firstGap);
			check("D1 过零间隔逐段变短", shrink,
				  "first=" + std::to_string(firstGap)
				  + " last=" + std::to_string(lastGap)
				  + " n=" + std::to_string(crossings.size()));
		}
		else
		{
			check("D1 过零间隔逐段变短", false,
				  "crossings=" + std::to_string(crossings.size()));
		}

		/* 终点步进：20 Hz × 2^32 × 0.01 × 65536 */
		const double expect = 20.0 * 4294967296.0 * 0.01 * 65536.0;
		const double got = (double)wj.stepQ16At(0);
		const double err = (expect > 0.0) ? ((got - expect) / expect) : 0.0;
		check("D2 终点步进 ≈ fEnd（误差 <2%）",
			  err > -0.02 && err < 0.02, "err=" + num(err * 100.0) + "%");

		/* 幅值不超过 amp */
		check("D3 扫频幅值不超过 amp", wj.valueAt(0) >= -1.0 && wj.valueAt(0) <= 1.0);
	}

	/* ==============================================================
	 * E 叠加：f32 按数值相加、整型饱和
	 * ============================================================== */
	{
		Memory mem;
		mem.writeU32(kCmdAddr, f32bits(2.0));

		std::vector<RtWave> v;
		v.push_back(mkWave(WaveStep, (uint8_t)SIT_TYPE_F32, 4, 1.0,
						   1, 0, 0, 5, kCmdAddr, 1, 0, 0));

		WaveInjector wj;
		wj.configure(v, 10, 0);
		wj.prepare(0);
		wj.apply(0, 0, mem);

		check("E1 f32 叠加 = 3.0", mem.readU32(kCmdAddr) == f32bits(3.0),
			  hex32(mem.readU32(kCmdAddr)));
		check("E2 不是位模式相加", mem.readU32(kCmdAddr) != (0x40000000u + 0x3F800000u),
			  hex32((uint32_t)(0x40000000u + 0x3F800000u)));

		/* 负幅值叠加：重新置 2.0，2.0 + (-0.5) = 1.5 */
		mem.writeU32(kCmdAddr, f32bits(2.0));
		std::vector<RtWave> v2;
		v2.push_back(mkWave(WaveStep, (uint8_t)SIT_TYPE_F32, 4, -0.5,
							1, 0, 0, 5, kCmdAddr, 1, 0, 0));
		WaveInjector wj2;
		wj2.configure(v2, 10, 0);
		wj2.prepare(0);
		wj2.apply(0, 0, mem);
		check("E3 负幅值叠加 = 1.5", mem.readU32(kCmdAddr) == f32bits(1.5),
			  hex32(mem.readU32(kCmdAddr)));

		/* u16 饱和：65000 + 1000 → 65535 */
		Memory mem2;
		mem2.writeU16(kGainAddr, 65000);
		std::vector<RtWave> v3;
		v3.push_back(mkWave(WaveStep, (uint8_t)SIT_TYPE_U16, 2, 1000.0,
							1, 0, 0, 5, kGainAddr, 1, 2, 0));
		WaveInjector wj3;
		wj3.configure(v3, 10, 0);
		wj3.prepare(0);
		wj3.apply(2, 0, mem2);
		check("E4 u16 叠加饱和到 65535（不回绕）", mem2.readU16(kGainAddr) == 65535u,
			  std::to_string(mem2.readU16(kGainAddr)));

		/* i8 饱和：100 + 100 → 127 */
		Memory mem3;
		mem3.writeU8(0x00401030u, (uint8_t)100);
		std::vector<RtWave> v4;
		v4.push_back(mkWave(WaveStep, (uint8_t)SIT_TYPE_I8, 1, 100.0,
							1, 0, 0, 5, 0x00401030u, 1, 2, 0));
		WaveInjector wj4;
		wj4.configure(v4, 10, 0);
		wj4.prepare(0);
		wj4.apply(2, 0, mem3);
		check("E5 i8 叠加饱和到 127", mem3.readU8(0x00401030u) == 127u,
			  std::to_string((int)(int8_t)mem3.readU8(0x00401030u)));
	}

	/* ==============================================================
	 * F 非本 ppId 不写
	 * ============================================================== */
	{
		Memory mem;
		std::vector<RtWave> v;
		v.push_back(mkWave(WaveStep, (uint8_t)SIT_TYPE_F32, 4, 1.0,
						   1, 0, 0, 5, kCmdAddr, 0, 0, 0));

		WaveInjector wj;
		wj.configure(v, 10, 0);
		wj.prepare(1);
		wj.apply(1, 1, mem);
		check("F1 非本 ppId 不写", mem.readU32(kCmdAddr) == 0u && wj.stats().applied == 0);

		wj.apply(0, 1, mem);
		check("F2 本 ppId 才写", mem.readU32(kCmdAddr) == 0x3F800000u);
	}

	/* ==============================================================
	 * G 非法配置
	 * ============================================================== */
	{
		std::vector<RtWave> v;
		v.push_back(mkWave(WaveStep, (uint8_t)SIT_TYPE_F32, 4, 1.0,
						   1, 0, 0, 5, kCmdAddr, 0, 0, 0));		/* 合法 */
		v.push_back(mkWave(WaveStep, (uint8_t)SIT_TYPE_F32, 4, 1.0,
						   0, 0, 0, 5, kCmdAddr, 0, 0, 1));		/* freq=0 */
		v.push_back(mkWave(WaveSweep, (uint8_t)SIT_TYPE_F32, 4, 1.0,
						   5, 5, 0, 5, kCmdAddr, 0, 0, 2));		/* freqEnd==freq */
		v.push_back(mkWave(WaveStep, (uint8_t)SIT_TYPE_F32, 4, 1.0,
						   1, 0, 9, 5, kCmdAddr, 0, 0, 3));		/* start>end */
		v.push_back(mkWave(WaveStep, (uint8_t)SIT_TYPE_F64, 8, 1.0,
						   1, 0, 0, 5, kCmdAddr, 0, 0, 4));		/* 宽度 8 */
		v.push_back(mkWave(WaveStep, (uint8_t)SIT_TYPE_F32, 4, 1.0,
						   1, 0, 0, 5, kCmdAddr, 2, 0, 5));		/* injectMode=2 */
		v.push_back(mkWave(WaveStep, (uint8_t)SIT_TYPE_F32, 4, 1.0,
						   1, 0, 0, 5, kCmdAddr, 0, 0, 9));		/* slot 越界 */
		v.push_back(mkWave(WaveStep, (uint8_t)SIT_TYPE_F32, 4, 1.0,
						   1, 0, 0, 5, kCmdAddr, 0, 0, 0));		/* slot 重复 */

		WaveInjector wj;
		wj.configure(v, 10, 4);			/* 容量 4：slot 9 越界 */

		check("G1 只保留 1 条合法", wj.count() == 1, "count=" + std::to_string(wj.count()));
		check("G2 频率非法 2 条", wj.stats().badFreq == 2,
			  std::to_string(wj.stats().badFreq));
		check("G3 区间非法 1 条", wj.stats().badRange == 1);
		check("G4 类型/宽度非法 1 条", wj.stats().badType == 1);
		check("G5 注入方式非法 1 条", wj.stats().badMode == 1);
		check("G6 slot 越界 1 条", wj.stats().wrapErr == 1);
		check("G7 slot 重复 1 条", wj.stats().slotDup == 1);
	}

	/* ==============================================================
	 * H 复位：相位/三角状态归零
	 * ============================================================== */
	{
		Memory mem;
		std::vector<RtWave> v;
		v.push_back(mkWave(WaveSweep, (uint8_t)SIT_TYPE_F32, 4, 1.0,
						   2, 20, 0, 300, kCmdAddr, 0, 0, 0));

		WaveInjector wj;
		wj.configure(v, 10, 0);
		for (uint32_t k = 0; k < 30; ++k)
		{
			wj.prepare(k);
			wj.apply(0, k, mem);
		}
		const uint32_t phaseBefore = wj.phaseAt(0);
		wj.reset();
		check("H1 复位后相位归零", wj.phaseAt(0) == 0u && phaseBefore != 0u);
		check("H2 复位后 lastValue 归零", wj.valueAt(0) == 0.0);

		wj.prepare(30);			/* 重新进入区间：从相位 0 重新开始 */
		wj.apply(0, 30, mem);
		check("H3 重新初始化后相位从 0 起", wj.phaseAt(0) == 0u);
	}

	/* ==============================================================
	 * I 周期路径零堆分配
	 * ============================================================== */
	{
		Memory mem;
		std::vector<RtWave> v;
		v.push_back(mkWave(WaveSweep, (uint8_t)SIT_TYPE_F32, 4, 1.0,
						   1, 10, 0, 100000, kCmdAddr, 0, 0, 0));
		v.push_back(mkWave(WaveTri, (uint8_t)SIT_TYPE_I16, 2, 100.0,
						   1, 0, 0, 100000, 0x00401004u, 0, 3, 1));

		WaveInjector wj;
		wj.configure(v, 10, 0);

		for (uint32_t k = 0; k < 20; ++k)		/* 预热 */
		{
			wj.prepare(k);
			wj.apply(0, k, mem);
			wj.apply(3, k, mem);
		}

		const unsigned long before = g_allocs;
		for (uint32_t k = 20; k < 1020; ++k)
		{
			wj.prepare(k);
			wj.apply(0, k, mem);
			wj.apply(3, k, mem);
		}
		const unsigned long after = g_allocs;
		check("I1 2000 次 prepare+apply 零堆分配", after == before,
			  "allocs=" + std::to_string(after - before));
	}

	/* ==============================================================
	 * J 串联：配置块 → 控制律 → 注入(PP0) → 采集(PP1)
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

		/* 配置块：5 点 + 1 条采集（PP1 读 cmd）+ 0 写回 + 1 条阶跃注入 */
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
		putU16(payload, 1);
		putU32(payload, 1);								/* varId */
		putU32(payload, kCmdAddr);
		payload.push_back((uint8_t)SIT_TYPE_F32);
		payload.push_back(4);
		payload.push_back(0);
		payload.push_back(1);							/* ppId=1 */
		putU16(payload, 0);								/* slot 0 */
		putU16(payload, 0);								/* write_cnt */
		putU16(payload, 1);								/* wave_cnt */
		payload.push_back((uint8_t)WaveStep);
		payload.push_back((uint8_t)SIT_TYPE_F32);
		payload.push_back(4);
		putU32(payload, q16(100.0));					/* amp = 100.0 */
		putU32(payload, 1);								/* freq */
		putU32(payload, 0);								/* freqEnd */
		putU32(payload, 5);								/* start */
		putU32(payload, 15);							/* end */
		putU32(payload, kCmdAddr);
		payload.push_back(0);							/* replace */
		payload.push_back(0);							/* ppId=0 */
		putU16(payload, 0);
		payload.push_back(0);
		putU32(payload, 0);

		std::vector<uint8_t> blob;
		putU32(blob, 0x574B4331u);
		putU16(blob, 2);
		putU16(blob, (uint16_t)payload.size());
		putU32(blob, 13);
		blob.insert(blob.end(), payload.begin(), payload.end());
		putU16(blob, crc16_ccitt(&blob[0], blob.size()));

		RuntimeConfig cfg;
		BlockCheck ck = BlockOk;
		const RtParse pr = parseBlock(&blob[0], blob.size(), cfg, &ck);
		check("J1 配置块解析通过（1 注入 / 1 采集）",
			  pr == RtParseOk && cfg.waves.size() == 1 && cfg.samples.size() == 1,
			  "waves=" + std::to_string(cfg.waves.size()));

		Memory mem;
		ControlLaw law;
		std::string missing;
		check("J2 控制律桩绑定完整", law.init(mem, vars, missing), missing);

		Sampler sp;
		sp.configure(cfg.samples, 0, 0);

		WaveInjector wj;
		wj.configure(cfg.waves, 10, 0);

		struct HookCtx
		{
			WaveInjector *wj;
			Sampler *sp;
			Memory *mem;
			uint32_t slotAt4;
			uint32_t slotAt6;
			uint32_t slotAt17;
			int16_t rateAt6;
		};
		HookCtx ctx;
		ctx.wj = &wj;
		ctx.sp = &sp;
		ctx.mem = &mem;
		ctx.slotAt4 = 0;
		ctx.slotAt6 = 0;
		ctx.slotAt17 = 0;
		ctx.rateAt6 = 0;

		struct Thunk
		{
			static void call(void *p, uint8_t ppId, uint32_t cycle)
			{
				HookCtx *c = static_cast<HookCtx *>(p);
				c->wj->apply(ppId, cycle, *c->mem);
				c->sp->collect(ppId, *c->mem);
			}
		};
		law.setPointHook(&Thunk::call, &ctx);

		for (uint32_t k = 0; k < 20; ++k)
		{
			wj.prepare(k);
			law.step(k, mem, true);

			if (k == 4)
			{
				ctx.slotAt4 = sp.slotAt(0);
			}
			if (k == 6)
			{
				ctx.slotAt6 = sp.slotAt(0);
				ctx.rateAt6 = (int16_t)mem.readU16(0x00401004u);
			}
			if (k == 17)
			{
				ctx.slotAt17 = sp.slotAt(0);
			}
		}

		check("J3 第 4 拍未注入：槽 0 = 0", ctx.slotAt4 == 0u, hex32(ctx.slotAt4));
		check("J4 第 6 拍 PP1 读到注入值 100.0f（同拍）",
			  ctx.slotAt6 == f32bits(100.0), hex32(ctx.slotAt6));
		check("J5 注入驱动控制律（rate > 0）", ctx.rateAt6 > 0,
			  std::to_string((int)ctx.rateAt6));
		check("J6 区间后保持末值（第 17 拍仍 100.0f）",
			  ctx.slotAt17 == f32bits(100.0), hex32(ctx.slotAt17));
		check("J7 注入写 11 次（5..15）", wj.stats().applied == 11,
			  "applied=" + std::to_string(wj.stats().applied));
		check("J8 采集 20 拍 × 1 条 = 20 次", sp.stats().runs == 20,
			  "runs=" + std::to_string(sp.stats().runs));
		check("J9 全程无未映射", wj.stats().unmapped == 0 && sp.stats().unmapped == 0);
	}

	printf("\nTS10 offline test: %d/%d passed, %d failed\n",
		   g_total - g_fail, g_total, g_fail);
	return (g_fail == 0) ? 0 : 1;
}
