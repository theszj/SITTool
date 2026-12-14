#include "TsWriteback.h"

#include "../../shared/proto/proto_def.h"

namespace ts
{

/* 槽位容量必须与上位机上限一致：改一处必须同改两端（这里用编译期断言咬住） */
SIT_STATIC_ASSERT(kWriteSlotCapacity == SIT_CFG_WRITES_MAX,
				  "kWriteSlotCapacity must equal SIT_CFG_WRITES_MAX");

/* ------------------------------------------------------------------
 * 统计
 * ------------------------------------------------------------------ */

WriteStats::WriteStats()
{
	reset();
}

void WriteStats::reset()
{
	entries = 0;
	activations = 0;
	writes = 0;
	restores = 0;
	wrapErr = 0;
	slotDup = 0;
	badWidth = 0;
	badRange = 0;
	unmapped = 0;
}

/* ------------------------------------------------------------------
 * 原始位模式读写（大端）
 * ------------------------------------------------------------------ */

uint32_t WriteBack::readRaw(Memory &mem, uint32_t addr, uint8_t width)
{
	switch (width)
	{
	case 1:  return (uint32_t)mem.readU8(addr);
	case 2:  return (uint32_t)mem.readU16(addr);
	case 4:  return mem.readU32(addr);
	default: return 0;		/* configure 已拦掉，防御性返回 */
	}
}

void WriteBack::writeRaw(Memory &mem, uint32_t addr, uint8_t width, uint32_t value)
{
	switch (width)
	{
	case 1:
		mem.writeU8(addr, (uint8_t)(value & 0xFFu));
		break;
	case 2:
		mem.writeU16(addr, (uint16_t)(value & 0xFFFFu));
		break;
	case 4:
		mem.writeU32(addr, value);
		break;
	default:
		break;
	}
}

/* ------------------------------------------------------------------
 * 装配
 * ------------------------------------------------------------------ */

WriteBack::WriteBack()
{
}

void WriteBack::configure(const std::vector<RtWrite> &writes, uint32_t slotCapacity)
{
	m_stats.reset();
	m_items.clear();
	m_items.reserve(writes.size());

	const uint32_t capacity = (slotCapacity == 0) ? (uint32_t)kWriteSlotCapacity : slotCapacity;
	m_state.assign((size_t)capacity, (uint8_t)WrIdle);
	m_shadowValid.assign((size_t)capacity, 0);
	m_shadow.assign((size_t)capacity, 0u);

	/* 只在装配期分配；重复 slot 检测用一张临时位图 */
	std::vector<uint8_t> used((size_t)capacity, 0);

	for (size_t i = 0; i < writes.size(); ++i)
	{
		const RtWrite &w = writes[i];

		/* width 只支持 1/2/4：targetValue 是 u32，f64（8 B）在协议上就装不下 */
		if (w.width != 1 && w.width != 2 && w.width != 4)
		{
			++m_stats.badWidth;
			continue;
		}
		if (w.startCycle > w.endCycle)
		{
			++m_stats.badRange;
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

void WriteBack::prepare(uint32_t cycle, Memory &mem)
{
	for (size_t i = 0; i < m_items.size(); ++i)
	{
		const RtWrite &w = m_items[i];
		uint8_t &st = m_state[(size_t)w.slot];

		if (st == (uint8_t)WrActive)
		{
			/* 区间结束：把**首次激活时**的原值写回变量地址，转单向终态 */
			if (cycle > w.endCycle)
			{
				writeRaw(mem, w.addr, w.width, m_shadow[(size_t)w.slot]);
				++m_stats.restores;
				st = (uint8_t)WrDone;
			}
			continue;
		}

		if (st == (uint8_t)WrIdle && cycle >= w.startCycle && cycle <= w.endCycle)
		{
			if (m_shadowValid[(size_t)w.slot] == 0)
			{
				m_shadow[(size_t)w.slot] = readRaw(mem, w.addr, w.width);
				m_shadowValid[(size_t)w.slot] = 1;
				if (!mem.isMapped(w.addr))
				{
					/* 控制律从未写过这一页：地址可能是错的，但按协议仍照做 */
					++m_stats.unmapped;
				}
			}
			st = (uint8_t)WrActive;
			++m_stats.activations;
		}
		/* st == WrDone：本轮不再激活（防止 end 之后每拍重写） */
	}
}

/* ------------------------------------------------------------------
 * 复位
 * ------------------------------------------------------------------ */

void WriteBack::reset()
{
	for (size_t i = 0; i < m_state.size(); ++i)
	{
		m_state[i] = (uint8_t)WrIdle;
		m_shadowValid[i] = 0;
		m_shadow[i] = 0;
	}
}

/* ------------------------------------------------------------------
 * 回调
 * ------------------------------------------------------------------ */

void WriteBack::apply(uint8_t ppId, uint32_t cycle, Memory &mem)
{
	for (size_t i = 0; i < m_items.size(); ++i)
	{
		const RtWrite &w = m_items[i];
		if (w.ppId != ppId)
		{
			continue;
		}
		if (m_state[(size_t)w.slot] != (uint8_t)WrActive)
		{
			continue;
		}
		/* 防御：状态是前置段推进的，正常不会越界；越界时宁可少写一次 */
		if (cycle < w.startCycle || cycle > w.endCycle)
		{
			continue;
		}

		if (!mem.isMapped(w.addr))
		{
			++m_stats.unmapped;
		}
		writeRaw(mem, w.addr, w.width, w.targetValue);
		++m_stats.writes;
	}
}

/* ------------------------------------------------------------------
 * 查询（单测/快照用）
 * ------------------------------------------------------------------ */

uint8_t WriteBack::stateAt(uint16_t slot) const
{
	if ((size_t)slot >= m_state.size())
	{
		return (uint8_t)WrIdle;
	}
	return m_state[(size_t)slot];
}

uint32_t WriteBack::shadowAt(uint16_t slot) const
{
	if ((size_t)slot >= m_shadow.size())
	{
		return 0;
	}
	return m_shadow[(size_t)slot];
}

bool WriteBack::shadowValidAt(uint16_t slot) const
{
	if ((size_t)slot >= m_shadowValid.size())
	{
		return false;
	}
	return m_shadowValid[(size_t)slot] != 0;
}

} /* namespace ts */
