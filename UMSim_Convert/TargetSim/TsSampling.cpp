#include "TsSampling.h"
#include "TsTypes.h"

#include "../../shared/proto/proto_def.h"

#include <algorithm>
#include <string.h>

namespace ts
{

namespace
{

/* 有符号类型：只有 I8/I16/I32 在宽度不足 4 字节时做符号扩展。
   f32/f64 是位模式，不做数值扩展；array/struct/bool/u* 一律补 0。 */
bool isSignedType(uint8_t type)
{
	return (type == (uint8_t)SIT_TYPE_I8)
		|| (type == (uint8_t)SIT_TYPE_I16)
		|| (type == (uint8_t)SIT_TYPE_I32);
}

/* 把 n(1..3) 个字节按大端拼成整数，放到 32 位槽的**低位**；
   有符号且最高位为 1 时向上补 1（符号扩展）。n=4 不会走到这里。 */
uint32_t packPartialWord(const uint8_t *p, uint32_t n, bool signExtend)
{
	uint32_t v = 0;
	for (uint32_t i = 0; i < n; ++i)
	{
		v = (v << 8) | (uint32_t)p[i];
	}
	if (signExtend)
	{
		const uint32_t bits = n * 8u;
		const uint32_t signBit = 1u << (bits - 1u);
		if ((v & signBit) != 0)
		{
			v |= ~((1u << bits) - 1u);
		}
	}
	return v;
}

} /* namespace */

/* ------------------------------------------------------------------
 * 统计
 * ------------------------------------------------------------------ */

SampleStats::SampleStats()
{
	reset();
}

void SampleStats::reset()
{
	entries = 0;
	runs = 0;
	unmapped = 0;
	slotErr = 0;
	badWidth = 0;
	badType = 0;
	badPp = 0;
	wrongCpu = 0;
	crossGroup = 0;
}

/* ------------------------------------------------------------------
 * 装配
 * ------------------------------------------------------------------ */

Sampler::Sampler()
	: m_maxEnd(0)
	, m_cpuId(0)
{
	m_begin.assign((size_t)kSampleMaxPpId + 1u, 0);
}

void Sampler::configure(const std::vector<RtSample> &samples, uint8_t cpuId,
						uint32_t slotCapacity)
{
	m_stats.reset();
	m_items.clear();
	m_items.reserve(samples.size());

	m_cpuId = cpuId;

	const uint32_t capacity = (slotCapacity == 0) ? 4096u : slotCapacity;
	uint32_t maxEnd = 0;

	for (size_t i = 0; i < samples.size(); ++i)
	{
		const RtSample &s = samples[i];

		/* cpuId 过滤：运行态已经过滤过一次，这里再判是因为本类也能被单测直接喂原始表 */
		if (s.cpuId != cpuId)
		{
			++m_stats.wrongCpu;
			continue;
		}
		if (s.ppId >= (uint8_t)kSampleMaxPpId)
		{
			++m_stats.badPp;
			continue;
		}

		/* 数组策略（2026-11-12）：只允许单个数组元素，禁止整块。
		   上位机已在「选变量」与「校验器」两层拦住；这里再挡一次，防旧配置/
		   第三方工具生成的配置块。整块数组在协议里只有 type=ARRAY + width，
		   **没有元素类型**，按字节搬运得到的槽位没人能解释成数。 */
		if (s.type == (uint8_t)SIT_TYPE_ARRAY || s.type == (uint8_t)SIT_TYPE_STRUCT)
		{
			++m_stats.badType;
			continue;
		}
		if (s.width == 0 || s.width > (uint8_t)kSampleMaxItemBytes)
		{
			++m_stats.badWidth;
			continue;
		}

		const uint32_t need = (uint32_t)slotNeed(s.width);

		/* 越界用减法判，避免 slot+need 在极端取值上回绕 */
		if (need == 0 || need > capacity || (uint32_t)s.slot > capacity - need)
		{
			++m_stats.slotErr;
			continue;
		}

		/* 跨组校验：一个变量必须整条落在一个回传组里，否则上位机永远拼不回。
		   配置编译（planSlots）已保证，这里只校验并计数——**不丢弃**，
		   否则一条配置错误会表现为"这条曲线没了"，而不是"配置错了"。 */
		if ((uint32_t)s.slot / (uint32_t)SIT_TX_SLOTS_PER_PKT
			!= ((uint32_t)s.slot + need - 1u) / (uint32_t)SIT_TX_SLOTS_PER_PKT)
		{
			++m_stats.crossGroup;
		}

		m_items.push_back(s);

		const uint32_t end = (uint32_t)s.slot + need;
		if (end > maxEnd)
		{
			maxEnd = end;
		}
	}

	/* 按 ppId 定序：命中时只扫本 pp 的一段，不遍历全表。
	   stable_sort 保证同 ppId 内保持配置块里的原顺序（结果可复现）。 */
	{
		struct PpLess
		{
			bool operator()(const RtSample &a, const RtSample &b) const
			{
				return a.ppId < b.ppId;
			}
		};
		std::stable_sort(m_items.begin(), m_items.end(), PpLess());
	}

	m_begin.assign((size_t)kSampleMaxPpId + 1u, 0);
	for (size_t i = 0; i < m_items.size(); ++i)
	{
		++m_begin[(size_t)m_items[i].ppId + 1u];
	}
	for (size_t p = 1; p < m_begin.size(); ++p)
	{
		m_begin[p] += m_begin[p - 1];
	}

	m_maxEnd = maxEnd;
	m_slot.assign((size_t)maxEnd, 0u);		/* RAM 复位：槽位清零 */
	m_stats.entries = (uint32_t)m_items.size();
}

void Sampler::clearSlots()
{
	for (size_t i = 0; i < m_slot.size(); ++i)
	{
		m_slot[i] = 0;
	}
}

/* ------------------------------------------------------------------
 * 执行
 * ------------------------------------------------------------------ */

void Sampler::collect(uint8_t ppId, Memory &mem)
{
	if (ppId >= (uint8_t)kSampleMaxPpId || m_items.empty())
	{
		return;
	}

	const uint32_t begin = m_begin[(size_t)ppId];
	const uint32_t end = m_begin[(size_t)ppId + 1u];

	uint8_t buf[kSampleMaxItemBytes];

	for (uint32_t i = begin; i < end; ++i)
	{
		const RtSample &s = m_items[(size_t)i];

		/* 首末字节任一落在未映射页 → 计一次并继续（readBytes 会补 0）。
		   跨页读只有部分页存在时也算未映射：目标机不会出现这种变量。 */
		const uint64_t endAddr = (uint64_t)s.addr + (uint64_t)s.width;
		if (endAddr > 0x100000000ull
			|| !mem.isMapped(s.addr)
			|| !mem.isMapped((uint32_t)(endAddr - 1ull)))
		{
			++m_stats.unmapped;
		}

		const size_t got = mem.readBytes(s.addr, buf, (size_t)s.width);
		if (got < (size_t)s.width)
		{
			/* 地址空间末尾被截断：剩余字节按 0 处理，保证槽位内容确定 */
			memset(buf + got, 0, (size_t)s.width - got);
		}

		const bool signExtend = isSignedType(s.type);
		const uint32_t need = (uint32_t)slotNeed(s.width);

		uint32_t off = 0;
		for (uint32_t w = 0; w < need; ++w)
		{
			const uint32_t rem = (uint32_t)s.width - off;
			uint32_t word = 0;

			if (rem >= 4u)
			{
				word = readBE32(buf + off);		/* 地址低 → 槽位低序号，字内仍是原字节序 */
			}
			else
			{
				word = packPartialWord(buf + off, rem, signExtend);
			}

			m_slot[(size_t)s.slot + (size_t)w] = word;
			off += 4u;
		}

		++m_stats.runs;
	}
}

uint32_t Sampler::slotAt(uint16_t slot) const
{
	if ((size_t)slot >= m_slot.size())
	{
		return 0;
	}
	return m_slot[(size_t)slot];
}

const uint32_t *Sampler::slotValues() const
{
	return m_slot.empty() ? NULL : &m_slot[0];
}

uint32_t Sampler::entriesAt(uint8_t ppId) const
{
	if (ppId >= (uint8_t)kSampleMaxPpId)
	{
		return 0;
	}
	return m_begin[(size_t)ppId + 1u] - m_begin[(size_t)ppId];
}

} /* namespace ts */
