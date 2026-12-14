#include "TsWave.h"

#include "../../shared/proto/proto_def.h"

#include <math.h>
#include <string.h>

namespace ts
{

SIT_STATIC_ASSERT(kWaveSlotCapacity == SIT_CFG_WAVES_MAX,
				  "kWaveSlotCapacity must equal SIT_CFG_WAVES_MAX");

namespace
{

const double kQ16 = 65536.0;			/* Q16.16 定点小数位数 */
const double kPhaseFull = 4294967296.0;	/* 2^32：相位一周 */

float bitsToF32(uint32_t bits)
{
	float f = 0.0f;
	memcpy(&f, &bits, 4);				/* 位模式转换，不是 memcpy 结构体 */
	return f;
}

uint32_t f32ToBits(float f)
{
	uint32_t b = 0;
	memcpy(&b, &f, 4);
	return b;
}

/* 四舍五入（远离零），不用 llround：MSVC2015 有，但这里保持与其余代码同风格 */
double roundHalfAway(double v)
{
	return (v >= 0.0) ? floor(v + 0.5) : ceil(v - 0.5);
}

/* 按类型取当前值（叠加模式用） */
double readCurrent(Memory &mem, uint32_t addr, uint8_t type)
{
	switch (type)
	{
	case (uint8_t)SIT_TYPE_U8:   return (double)mem.readU8(addr);
	case (uint8_t)SIT_TYPE_I8:   return (double)(int8_t)mem.readU8(addr);
	case (uint8_t)SIT_TYPE_U16:  return (double)mem.readU16(addr);
	case (uint8_t)SIT_TYPE_I16:  return (double)(int16_t)mem.readU16(addr);
	case (uint8_t)SIT_TYPE_U32:  return (double)mem.readU32(addr);
	case (uint8_t)SIT_TYPE_I32:  return (double)(int32_t)mem.readU32(addr);
	case (uint8_t)SIT_TYPE_BOOL: return (mem.readU8(addr) != 0) ? 1.0 : 0.0;
	case (uint8_t)SIT_TYPE_F32:  return (double)bitsToF32(mem.readU32(addr));
	default:                     return 0.0;
	}
}

/* 整型限幅（按位宽与符号） */
double clampInt(double v, uint8_t width, bool signedType)
{
	if (signedType)
	{
		double lo = 0.0;
		double hi = 0.0;
		if (width == 1)      { lo = -128.0;   hi = 127.0; }
		else if (width == 2) { lo = -32768.0; hi = 32767.0; }
		else                 { lo = -2147483648.0; hi = 2147483647.0; }
		if (v < lo) return lo;
		if (v > hi) return hi;
		return v;
	}

	double hi = 0.0;
	if (width == 1)      { hi = 255.0; }
	else if (width == 2) { hi = 65535.0; }
	else                 { hi = 4294967295.0; }
	if (v < 0.0) return 0.0;
	if (v > hi) return hi;
	return v;
}

bool isSignedIntType(uint8_t type)
{
	return type == (uint8_t)SIT_TYPE_I8
		|| type == (uint8_t)SIT_TYPE_I16
		|| type == (uint8_t)SIT_TYPE_I32;
}

} /* namespace */

/* ------------------------------------------------------------------
 * 统计
 * ------------------------------------------------------------------ */

WaveStats::WaveStats()
{
	reset();
}

void WaveStats::reset()
{
	entries = 0;
	applied = 0;
	badType = 0;
	badFreq = 0;
	badRange = 0;
	badMode = 0;
	wrapErr = 0;
	slotDup = 0;
	unmapped = 0;
}

/* ------------------------------------------------------------------
 * 装配
 * ------------------------------------------------------------------ */

WaveInjector::WaveInjector()
	: m_cycleMs(10)
	, m_ampQ16Scale(kQ16)
{
}

void WaveInjector::configure(const std::vector<RtWave> &waves, int cycleMs,
							 uint32_t slotCapacity)
{
	m_stats.reset();
	m_items.clear();
	m_items.reserve(waves.size());

	m_cycleMs = (cycleMs > 0) ? cycleMs : 10;

	const uint32_t capacity = (slotCapacity == 0) ? (uint32_t)kWaveSlotCapacity : slotCapacity;
	m_rt.assign((size_t)capacity, WaveRuntime());
	std::vector<uint8_t> used((size_t)capacity, 0);

	for (size_t i = 0; i < waves.size(); ++i)
	{
		const RtWave &w = waves[i];

		/* 目标类型必须是标量且宽度自洽（f64/数组/结构体装不下，02 §5.5 也只允许 1/2/4） */
		const uint8_t tw = (w.targetType <= (uint8_t)SIT_TYPE_BOOL)
			? sit_type_width(w.targetType)
			: 0;
		if (tw == 0 || tw != w.targetWidth || (tw != 1 && tw != 2 && tw != 4))
		{
			++m_stats.badType;
			continue;
		}
		if (w.waveType != (uint8_t)WaveStep
			&& w.waveType != (uint8_t)WaveTri
			&& w.waveType != (uint8_t)WaveSweep)
		{
			++m_stats.badType;
			continue;
		}
		if (w.freq == 0
			|| (w.waveType == (uint8_t)WaveSweep && (w.freqEnd == 0 || w.freqEnd == w.freq)))
		{
			++m_stats.badFreq;
			continue;
		}
		if (w.startCycle > w.endCycle)
		{
			++m_stats.badRange;
			continue;
		}
		if (w.injectMode > 1)
		{
			++m_stats.badMode;
			continue;
		}
		if ((uint32_t)w.slot >= capacity)
		{
			++m_stats.wrapErr;
			continue;
		}
		if (used[(size_t)w.slot] != 0)
		{
			++m_stats.slotDup;
			continue;
		}

		used[(size_t)w.slot] = 1;
		m_items.push_back(w);
	}

	m_stats.entries = (uint32_t)m_items.size();
}

/* ------------------------------------------------------------------
 * 前置段
 * ------------------------------------------------------------------ */

void WaveInjector::prepare(uint32_t cycle)
{
	const double cycleSec = (double)m_cycleMs / 1000.0;

	for (size_t i = 0; i < m_items.size(); ++i)
	{
		const RtWave &w = m_items[i];
		WaveRuntime &rt = m_rt[(size_t)w.slot];

		if (cycle < w.startCycle || cycle > w.endCycle)
		{
			continue;		/* 区间外不动：相位/三角保持，区间后再进入也不会跳变 */
		}

		const double amp = (double)(int32_t)w.amp / m_ampQ16Scale;

		if (rt.inited == 0)
		{
			/* 首拍只初始化，不前进：阶跃在 start 拍就应该是满幅 */
			rt.inited = 1;
			rt.phase = 0;
			rt.stepQ16 = 0;
			rt.stepEndQ16 = 0;
			rt.accelQ16 = 0;
			rt.dir = 1.0;
			rt.lastValue = 0.0;

			if (w.waveType == (uint8_t)WaveTri)
			{
				const double periodCycles = (1.0 / (double)w.freq) / cycleSec;
				const double peak = (amp >= 0.0) ? amp : -amp;
				rt.triStep = (periodCycles > 0.0)
					? (4.0 * peak / periodCycles)		/* 半周期走 2×peak */
					: 0.0;
				rt.triValue = -peak;					/* 从谷值起，先向上 */
			}
			else if (w.waveType == (uint8_t)WaveSweep)
			{
				const double startStep = (double)w.freq * kPhaseFull * cycleSec * kQ16;
				const double endStep = (double)w.freqEnd * kPhaseFull * cycleSec * kQ16;
				const uint32_t total = w.endCycle - w.startCycle;

				rt.stepQ16 = (int64_t)startStep;
				rt.stepEndQ16 = (int64_t)endStep;
				rt.accelQ16 = (total > 0)
					? (int64_t)((endStep - startStep) / (double)total)
					: 0;
			}
			continue;
		}

		if (w.waveType == (uint8_t)WaveTri)
		{
			const double peak = (amp >= 0.0) ? amp : -amp;
			rt.triValue += rt.dir * rt.triStep;
			/* 先钳位再反向：不钳位会长期越界累积，峰值慢慢偏离设定幅值 */
			if (rt.triValue > peak)
			{
				rt.triValue = peak;
				rt.dir = -1.0;
			}
			else if (rt.triValue < -peak)
			{
				rt.triValue = -peak;
				rt.dir = 1.0;
			}
		}
		else if (w.waveType == (uint8_t)WaveSweep)
		{
			rt.phase += (uint32_t)(rt.stepQ16 >> 16);
			rt.stepQ16 += rt.accelQ16;
			if (rt.accelQ16 > 0 && rt.stepQ16 > rt.stepEndQ16)
			{
				rt.stepQ16 = rt.stepEndQ16;
			}
			else if (rt.accelQ16 < 0 && rt.stepQ16 < rt.stepEndQ16)
			{
				rt.stepQ16 = rt.stepEndQ16;
			}
		}
		/* 阶跃：无状态可推进 */
	}
}

/* ------------------------------------------------------------------
 * 回调
 * ------------------------------------------------------------------ */

void WaveInjector::apply(uint8_t ppId, uint32_t cycle, Memory &mem)
{
	for (size_t i = 0; i < m_items.size(); ++i)
	{
		const RtWave &w = m_items[i];
		if (w.ppId != ppId)
		{
			continue;
		}
		if (cycle < w.startCycle || cycle > w.endCycle)
		{
			continue;			/* 区间外不写：内存保持末值 */
		}

		WaveRuntime &rt = m_rt[(size_t)w.slot];
		if (rt.inited == 0)
		{
			continue;			/* prepare 没跑（防御）；不拿未初始化的状态去写 */
		}

		const double amp = (double)(int32_t)w.amp / m_ampQ16Scale;
		double v = 0.0;

		switch (w.waveType)
		{
		case (uint8_t)WaveStep:
			v = amp;
			break;
		case (uint8_t)WaveTri:
			v = rt.triValue;
			break;
		case (uint8_t)WaveSweep:
			v = amp * sin(2.0 * 3.14159265358979323846
						  * (double)rt.phase / kPhaseFull);
			break;
		default:
			continue;
		}

		rt.lastValue = v;
		writeValue(mem, w, v, w.injectMode == 1, m_stats);
	}
}

void WaveInjector::writeValue(Memory &mem, const RtWave &w, double value, bool add,
							  WaveStats &stats)
{
	if (!mem.isMapped(w.targetAddr))
	{
		++stats.unmapped;
	}

	if (w.targetType == (uint8_t)SIT_TYPE_F32)
	{
		double sum = value;
		if (add)
		{
			sum += (double)bitsToF32(mem.readU32(w.targetAddr));
		}
		/* 整字写位模式：绝不把位模式当整数相加 */
		mem.writeU32(w.targetAddr, f32ToBits((float)sum));
		++stats.applied;
		return;
	}

	double sum = value;
	if (add)
	{
		sum += readCurrent(mem, w.targetAddr, w.targetType);
	}
	sum = roundHalfAway(sum);

	if (w.targetType == (uint8_t)SIT_TYPE_BOOL)
	{
		mem.writeU8(w.targetAddr, (sum != 0.0) ? 1 : 0);
		++stats.applied;
		return;
	}

	sum = clampInt(sum, w.targetWidth, isSignedIntType(w.targetType));

	switch (w.targetWidth)
	{
	case 1:
		mem.writeU8(w.targetAddr, (uint8_t)(int64_t)sum);
		break;
	case 2:
		mem.writeU16(w.targetAddr, (uint16_t)(int64_t)sum);
		break;
	default:
		mem.writeU32(w.targetAddr, (uint32_t)(int64_t)sum);
		break;
	}
	++stats.applied;
}

/* ------------------------------------------------------------------
 * 复位 / 查询
 * ------------------------------------------------------------------ */

void WaveInjector::reset()
{
	for (size_t i = 0; i < m_rt.size(); ++i)
	{
		m_rt[i] = WaveRuntime();
	}
}

double WaveInjector::valueAt(uint16_t slot) const
{
	if ((size_t)slot >= m_rt.size())
	{
		return 0.0;
	}
	return m_rt[(size_t)slot].lastValue;
}

int64_t WaveInjector::stepQ16At(uint16_t slot) const
{
	if ((size_t)slot >= m_rt.size())
	{
		return 0;
	}
	return m_rt[(size_t)slot].stepQ16;
}

uint32_t WaveInjector::phaseAt(uint16_t slot) const
{
	if ((size_t)slot >= m_rt.size())
	{
		return 0;
	}
	return m_rt[(size_t)slot].phase;
}

} /* namespace ts */
