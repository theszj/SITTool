#include "TsControlLaw.h"

#include "../../shared/proto/proto_def.h"

#include <cmath>
#include <string.h>

namespace ts
{

namespace
{

const double kPi = 3.14159265358979323846;

float bitsToF32(uint32_t bits)
{
	float f = 0.0f;
	memcpy(&f, &bits, 4);		/* 位模式转换，不是 memcpy 结构体 */
	return f;
}

uint32_t f32ToBits(float f)
{
	uint32_t b = 0;
	memcpy(&b, &f, 4);
	return b;
}

double bitsToF64(uint64_t bits)
{
	double d = 0.0;
	memcpy(&d, &bits, 8);
	return d;
}

uint64_t f64ToBits(double d)
{
	uint64_t b = 0;
	memcpy(&b, &d, 8);
	return b;
}

int16_t clampI16(double v)
{
	if (v > 32767.0)
	{
		return 32767;
	}
	if (v < -32768.0)
	{
		return -32768;
	}
	return (int16_t)v;
}

} /* namespace */

ControlLaw::ControlLaw()
	: m_addrCmd(0)
	, m_addrGain(0)
	, m_addrRate(0)
	, m_addrIntegral(0)
	, m_addrSurface(0)
	, m_hasCmd(false)
	, m_hasGain(false)
	, m_hasRate(false)
	, m_hasIntegral(false)
	, m_hasSurface(false)
	, m_hook(NULL)
	, m_hookCtx(NULL)
	, m_steps(0)
{
	memset(m_hits, 0, sizeof(m_hits));
}

void ControlLaw::setPointHook(PointHook fn, void *ctx)
{
	m_hook = fn;
	m_hookCtx = ctx;
}

uint32_t ControlLaw::hitCount(uint8_t ppId) const
{
	return (ppId < 5) ? m_hits[ppId] : 0;
}

/* ------------------------------------------------------------------
 * 周期调度
 * ------------------------------------------------------------------ */

CycleScheduler::CycleScheduler()
	: m_accumUs(0)
	, m_missed(0)
{
}

void CycleScheduler::reset()
{
	m_accumUs = 0;
	m_missed = 0;
}

uint32_t CycleScheduler::advance(uint64_t gapUs, uint32_t cycleMs)
{
	const uint64_t cycleUs = (uint64_t)(cycleMs > 0 ? cycleMs : 10) * 1000u;

	m_accumUs += gapUs;
	if (m_accumUs < cycleUs)
	{
		return 0;
	}

	uint32_t n = (uint32_t)(m_accumUs / cycleUs);
	m_accumUs = m_accumUs % cycleUs;

	if (n > 3)
	{
		m_missed += (n - 1);
		n = 1;
	}
	return n;
}

/* ------------------------------------------------------------------
 * 初值 / 复位
 * ------------------------------------------------------------------ */

void ControlLaw::writeVar(Memory &mem, const SimVar &v, double value)
{
	switch (v.type)
	{
	case SIT_TYPE_U8:   mem.writeU8(v.addr, (uint8_t)value); break;
	case SIT_TYPE_I8:   mem.writeU8(v.addr, (uint8_t)(int8_t)value); break;
	case SIT_TYPE_BOOL: mem.writeU8(v.addr, value != 0.0 ? 1 : 0); break;
	case SIT_TYPE_U16:  mem.writeU16(v.addr, (uint16_t)value); break;
	case SIT_TYPE_I16:  mem.writeU16(v.addr, (uint16_t)clampI16(value)); break;
	case SIT_TYPE_U32:  mem.writeU32(v.addr, (uint32_t)value); break;
	case SIT_TYPE_I32:  mem.writeU32(v.addr, (uint32_t)(int32_t)value); break;
	case SIT_TYPE_F32:  mem.writeU32(v.addr, f32ToBits((float)value)); break;
	case SIT_TYPE_F64:  mem.writeU64(v.addr, f64ToBits(value)); break;
	default:            break;		/* array/struct 由 init 用零填充 */
	}
}

bool ControlLaw::init(Memory &mem, const std::vector<SimVar> &vars, std::string &missing)
{
	m_vars = vars;
	m_envIdx.clear();
	m_hasCmd = m_hasGain = m_hasRate = m_hasIntegral = m_hasSurface = false;
	m_addrCmd = m_addrGain = m_addrRate = m_addrIntegral = m_addrSurface = 0;

	uint8_t zeros[64];
	memset(zeros, 0, sizeof(zeros));

	for (size_t i = 0; i < m_vars.size(); ++i)
	{
		const SimVar &v = m_vars[i];
		if (v.behavior == VarCounter || v.behavior == VarSine)
		{
			m_envIdx.push_back((int)i);
		}

		if (v.type == (uint8_t)SIT_TYPE_ARRAY || v.type == (uint8_t)SIT_TYPE_STRUCT)
		{
			const size_t n = (v.width <= sizeof(zeros)) ? v.width : sizeof(zeros);
			mem.writeBytes(v.addr, zeros, n);		/* 只在这里用栈缓冲，不分配 */
		}
		else
		{
			writeVar(mem, v, v.init);
		}
	}

	/* 桩按变量名绑定（表在 TargetSim.xml，代码里不写地址） */
	missing.clear();
	for (size_t i = 0; i < m_vars.size(); ++i)
	{
		const SimVar &v = m_vars[i];
		if (v.name == "g_pitch_cmd" && v.type == (uint8_t)SIT_TYPE_F32)
		{
			m_addrCmd = v.addr;
			m_hasCmd = true;
		}
		else if (v.name == "g_gain_scale" && v.type == (uint8_t)SIT_TYPE_U16)
		{
			m_addrGain = v.addr;
			m_hasGain = true;
		}
		else if (v.name == "g_pitch_rate" && v.type == (uint8_t)SIT_TYPE_I16)
		{
			m_addrRate = v.addr;
			m_hasRate = true;
		}
		else if (v.name == "g_integral" && v.type == (uint8_t)SIT_TYPE_F64)
		{
			m_addrIntegral = v.addr;
			m_hasIntegral = true;
		}
		else if (v.name == "g_surface" && v.type == (uint8_t)SIT_TYPE_ARRAY && v.width >= 8)
		{
			m_addrSurface = v.addr;
			m_hasSurface = true;
		}
	}

	if (!m_hasCmd)      { missing += "g_pitch_cmd(f32) "; }
	if (!m_hasGain)     { missing += "g_gain_scale(u16) "; }
	if (!m_hasRate)     { missing += "g_pitch_rate(i16) "; }
	if (!m_hasIntegral) { missing += "g_integral(f64) "; }
	if (!m_hasSurface)  { missing += "g_surface(array,i16x4) "; }

	m_steps = 0;
	memset(m_hits, 0, sizeof(m_hits));

	return missing.empty();
}

void ControlLaw::reset(Memory &mem)
{
	uint8_t zeros[64];
	memset(zeros, 0, sizeof(zeros));

	for (size_t i = 0; i < m_vars.size(); ++i)
	{
		const SimVar &v = m_vars[i];
		if (v.type == (uint8_t)SIT_TYPE_ARRAY || v.type == (uint8_t)SIT_TYPE_STRUCT)
		{
			const size_t n = (v.width <= sizeof(zeros)) ? v.width : sizeof(zeros);
			mem.writeBytes(v.addr, zeros, n);
		}
		else
		{
			writeVar(mem, v, v.init);
		}
	}

	m_steps = 0;
	memset(m_hits, 0, sizeof(m_hits));
}

/* ------------------------------------------------------------------
 * 每拍
 * ------------------------------------------------------------------ */

void ControlLaw::updateEnv(uint32_t cycle, Memory &mem)
{
	for (size_t k = 0; k < m_envIdx.size(); ++k)
	{
		const SimVar &v = m_vars[(size_t)m_envIdx[k]];
		if (v.behavior == VarCounter)
		{
			/* 每拍 +1，从 init 起算（确定值，不依赖历史） */
			writeVar(mem, v, v.init + (double)cycle + 1.0);
		}
		else if (v.behavior == VarSine)
		{
			const double phase = (v.period > 0.0)
				? (2.0 * kPi * (double)cycle / v.period)
				: 0.0;
			writeVar(mem, v, v.amp * std::sin(phase));
		}
	}
}

void ControlLaw::hit(uint8_t ppId, uint32_t cycle)
{
	if (ppId < 5)
	{
		++m_hits[ppId];
	}
	if (m_hook != NULL)
	{
		m_hook(m_hookCtx, ppId, cycle);
	}
}

void ControlLaw::step(uint32_t cycle, Memory &mem, bool fireHooks)
{
	/* 环境量先刷新（相当于传感器每拍更新） */
	updateEnv(cycle, mem);

	if (fireHooks)
	{
		hit(0, cycle);			/* PP0：注入点（读取之前） */
	}

	const float cmd = m_hasCmd ? bitsToF32(mem.readU32(m_addrCmd)) : 0.0f;

	if (fireHooks)
	{
		hit(1, cycle);			/* PP1：采集点（读取之后） */
		hit(2, cycle);			/* PP2：写回点（读增益之前） */
	}

	const float gain = m_hasGain ? ((float)mem.readU16(m_addrGain) / 1000.0f) : 1.0f;

	/* 内部状态：与内存同名量保持一致（内存仍是唯一真相，本处只是本拍运算值） */
	static const float kRateMax = 32767.0f;
	static const float kRateMin = -32768.0f;

	float rate = m_hasRate ? (float)(int16_t)mem.readU16(m_addrRate) : 0.0f;
	double integral = m_hasIntegral ? bitsToF64(mem.readU64(m_addrIntegral)) : 0.0;

	const float err = cmd - rate;
	rate = rate + gain * err * 0.1f;
	if (rate > kRateMax)
	{
		rate = kRateMax;		/* i16 饱和，避免回绕成反号 */
	}
	if (rate < kRateMin)
	{
		rate = kRateMin;
	}
	integral += (double)err * 0.001;

	if (m_hasRate)
	{
		mem.writeU16(m_addrRate, (uint16_t)clampI16((double)rate));
	}
	if (m_hasIntegral)
	{
		mem.writeU64(m_addrIntegral, f64ToBits(integral));
	}

	/* g_surface 与 rate/integral 一样在 hit(3) **之前**算完：
	   PP3 是"计算之后"的采集点，采到的必须是本拍值（00 §7 TS07）。
	   TS07-R1（2026-11-11）：原实现把这段放在 hit(3) 之后，导致 PP3 采到上一拍。 */
	if (m_hasSurface)
	{
		const int16_t v = clampI16((double)(rate / 4.0f));
		for (int i = 0; i < 4; ++i)
		{
			mem.writeU16(m_addrSurface + (uint32_t)(i * 2), (uint16_t)v);
		}
	}

	if (fireHooks)
	{
		hit(3, cycle);			/* PP3：采集点（计算之后，含 g_surface） */
	}

	if (fireHooks)
	{
		hit(4, cycle);			/* PP4：纯观测点 */
	}

	++m_steps;
}

} /* namespace ts */
