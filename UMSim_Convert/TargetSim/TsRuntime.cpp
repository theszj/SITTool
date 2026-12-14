#include "TsRuntime.h"
#include "TsFaults.h"

#include "../../shared/proto/proto_def.h"

#include <stdio.h>
#include <algorithm>

namespace ts
{

namespace
{

int popcount16(uint16_t v)
{
	int n = 0;
	while (v != 0)
	{
		v = (uint16_t)(v & (uint16_t)(v - 1u));
		++n;
	}
	return n;
}

std::string slotDiagText(bool readOk, BlockCheck chk, RtParse pr, uint32_t seq)
{
	if (!readOk)
	{
		return "missing";
	}
	if (pr == RtParseBadHeader)
	{
		return blockCheckText(chk);
	}
	if (pr == RtParseBadCount)
	{
		return "bad_count";
	}
	if (pr == RtParseTruncated)
	{
		return "truncated";
	}
	char buf[32];
	snprintf(buf, sizeof(buf), "ok seq=%u", (unsigned)seq);
	return std::string(buf);
}

/* 按 prio 降序、同 prio 按 ppId 升序（保证同一份配置每次结果一致） */
struct Cand
{
	int idx;			/* m_points 的下标 */
	uint8_t prio;
	uint8_t ppId;
};

bool candLess(const Cand &a, const Cand &b)
{
	if (a.prio != b.prio)
	{
		return a.prio > b.prio;
	}
	return a.ppId < b.ppId;
}

} /* namespace */

Runtime::Runtime()
	: m_nvm(NULL)
	, m_loaded(false)
	, m_bootSeq(0)
	, m_slot(0)
	, m_cpuId(0)
	, m_bpLimit(0)
	, m_registered(0)
	, m_unreg(0)
	, m_addrMismatch(0)
	, m_sampleRejected(0)
{
}

void Runtime::clear()
{
	resetState();
}

/* TS16：运行中改断点上限。只重跑登记，不碰 NVM / bootSeq / activeSeq。
   未加载配置时只记值（下次上电生效），返回 false。 */
bool Runtime::setBpLimit(int limit, const std::vector<LocalPoint> &localPoints)
{
	m_bpLimit = (uint8_t)FaultSwitches::clampBpLimit(limit);
	if (!m_loaded)
	{
		return false;
	}
	registerPoints(localPoints);
	return true;
}

void Runtime::resetState()
{
	m_loaded = false;
	m_slot = 0;
	m_cfg.clear();
	m_plan = SlotPlan();
	m_points.clear();
	m_slotMap.clear();
	m_registered = 0;
	m_unreg = 0;
	m_addrMismatch = 0;
	m_sampleRejected = 0;
	m_diagA.clear();
	m_diagB.clear();
}

uint8_t Runtime::bpUsed() const
{
	return (uint8_t)popcount16(m_registered);
}

int Runtime::sampleAtSlot(uint16_t slot) const
{
	if (slot >= m_slotMap.size())
	{
		return -1;
	}
	return m_slotMap[slot];
}

std::string Runtime::slotDiag() const
{
	return "A:" + m_diagA + " B:" + m_diagB;
}

/* ------------------------------------------------------------------
 * 上电
 * ------------------------------------------------------------------ */

bool Runtime::powerOn(Nvm &nvm, uint8_t cpuId, int bpLimit,
					  const std::vector<LocalPoint> &localPoints, std::string &err)
{
	resetState();

	m_nvm = &nvm;
	m_cpuId = cpuId;
	m_bpLimit = (uint8_t)(bpLimit <= 0 ? 0 : (bpLimit > 16 ? 16 : bpLimit));

	/* 1) 上电即 +1：即使没有配置也要能看出"重启过" */
	{
		std::string bootErr;
		uint32_t boot = 0;
		if (nvm.bumpBootSeq(boot, bootErr) != Ok)
		{
			err = "boot.seq 写失败：" + bootErr;
			return false;		/* NVM 目录都不对，配置不可信 */
		}
		m_bootSeq = boot;
	}

	/* 2) 两槽都读，取 seq 大的有效块（seq 相同取 A，保证确定性） */
	bool readA = false;
	bool readB = false;
	BlockCheck chkA = BlockTooSmall;
	BlockCheck chkB = BlockTooSmall;
	RtParse prA = RtParseBadHeader;
	RtParse prB = RtParseBadHeader;
	RuntimeConfig cfgA;
	RuntimeConfig cfgB;
	std::vector<uint8_t> dataA;
	std::vector<uint8_t> dataB;

	readA = (nvm.readSlot('a', dataA, err) == Ok) && !dataA.empty();
	if (readA)
	{
		prA = parseBlock(&dataA[0], dataA.size(), cfgA, &chkA);
	}
	m_diagA = slotDiagText(readA, chkA, prA, cfgA.seq);

	readB = (nvm.readSlot('b', dataB, err) == Ok) && !dataB.empty();
	if (readB)
	{
		prB = parseBlock(&dataB[0], dataB.size(), cfgB, &chkB);
	}
	m_diagB = slotDiagText(readB, chkB, prB, cfgB.seq);

	const bool okA = (prA == RtParseOk);
	const bool okB = (prB == RtParseOk);

	if (okA && okB)
	{
		if (cfgB.seq > cfgA.seq)
		{
			m_cfg = cfgB;
			m_slot = 'b';
		}
		else
		{
			m_cfg = cfgA;
			m_slot = 'a';
		}
	}
	else if (okA)
	{
		m_cfg = cfgA;
		m_slot = 'a';
	}
	else if (okB)
	{
		m_cfg = cfgB;
		m_slot = 'b';
	}
	else
	{
		err = "A/B 均无有效配置（" + slotDiag() + "）";
		return false;
	}

	m_loaded = true;

	/* 3) 采集条目过滤 → 4) 槽位映射与组表 → 5) 程序点登记 */
	filterSamples(cpuId);
	buildSlotMap();
	registerPoints(localPoints);

	return true;
}

/* ------------------------------------------------------------------
 * 采集条目：cpuId / 类型宽度 / 容量 / 槽位冲突
 * ------------------------------------------------------------------ */

void Runtime::filterSamples(uint8_t cpuId)
{
	std::vector<uint8_t> occupied((size_t)kSlotCapacity, 0);
	std::vector<RtSample> kept;
	kept.reserve(m_cfg.samples.size());

	for (size_t i = 0; i < m_cfg.samples.size(); ++i)
	{
		const RtSample &s = m_cfg.samples[i];

		if (s.cpuId != cpuId)
		{
			++m_sampleRejected;
			continue;
		}
		if (s.type > (uint8_t)SIT_TYPE_STRUCT || s.width == 0)
		{
			++m_sampleRejected;
			continue;
		}

		const uint32_t need = (uint32_t)slotNeed(s.width);
		const uint32_t end = (uint32_t)s.slot + need;
		if (need == 0 || end > (uint32_t)kSlotCapacity)
		{
			++m_sampleRejected;
			continue;
		}

		bool clash = false;
		for (uint32_t k = (uint32_t)s.slot; k < end; ++k)
		{
			if (occupied[(size_t)k] != 0)
			{
				clash = true;
				break;
			}
		}
		if (clash)
		{
			++m_sampleRejected;
			continue;
		}

		for (uint32_t k = (uint32_t)s.slot; k < end; ++k)
		{
			occupied[(size_t)k] = 1;
		}
		kept.push_back(s);
	}

	m_cfg.samples.swap(kept);
	m_plan = buildSlotPlan(m_cfg.samples, 0);
}

void Runtime::buildSlotMap()
{
	if (m_plan.maxEnd == 0)
	{
		m_slotMap.clear();
		return;
	}

	m_slotMap.assign((size_t)m_plan.maxEnd, -1);
	for (size_t i = 0; i < m_cfg.samples.size(); ++i)
	{
		const uint32_t begin = (uint32_t)m_cfg.samples[i].slot;
		const uint32_t end = begin + (uint32_t)slotNeed(m_cfg.samples[i].width);
		for (uint32_t k = begin; k < end && k < (uint32_t)m_plan.maxEnd; ++k)
		{
			m_slotMap[(size_t)k] = (int32_t)i;
		}
	}
}

/* ------------------------------------------------------------------
 * 程序点登记
 * ------------------------------------------------------------------ */

void Runtime::registerPoints(const std::vector<LocalPoint> &localPoints)
{
	m_points.clear();
	m_registered = 0;
	m_unreg = 0;
	m_addrMismatch = 0;

	std::vector<Cand> cands;

	for (size_t i = 0; i < m_cfg.points.size(); ++i)
	{
		const RtPoint &p = m_cfg.points[i];

		PointState st;
		st.ppId = p.ppId;
		st.cfgAddr = p.addr;
		st.prio = p.prio;
		st.dutyMask = p.dutyMask;
		st.enabled = (p.enable != 0);
		st.registered = false;
		st.fail = 0;

		if (st.enabled)
		{
			const LocalPoint *lp = NULL;
			for (size_t k = 0; k < localPoints.size(); ++k)
			{
				if (localPoints[k].id == p.ppId)
				{
					lp = &localPoints[k];
					break;
				}
			}

			if (lp == NULL)
			{
				st.fail = 2;		/* 本地点表里没有这个点 */
			}
			else if (lp->addr != p.addr)
			{
				st.fail = 1;		/* 地址不符：拒绝登记（D4） */
				++m_addrMismatch;
			}
			else if (p.ppId >= 16)
			{
				st.fail = 2;		/* unregMask 是 u16，超出无法表达 */
			}
			else
			{
				Cand c;
				c.idx = (int)i;		/* m_points 与 cfg.points 一一对应（顺序 push） */
				c.prio = p.prio;
				c.ppId = p.ppId;
				cands.push_back(c);
			}
		}

		m_points.push_back(st);
	}

	std::sort(cands.begin(), cands.end(), candLess);

	int used = 0;
	for (size_t k = 0; k < cands.size(); ++k)
	{
		PointState &st = m_points[(size_t)cands[k].idx];
		if (used < (int)m_bpLimit)
		{
			st.registered = true;
			m_registered = (uint16_t)(m_registered | (uint16_t)(1u << cands[k].ppId));
			++used;
		}
		else
		{
			st.fail = 3;			/* 优先级被 bpLimit 截断 */
			m_unreg = (uint16_t)(m_unreg | (uint16_t)(1u << cands[k].ppId));
		}
	}

	/* 地址不符 / 本地点缺失的，也计入 unregMask（供 0x14 unregMask 与降级判定） */
	for (size_t m = 0; m < m_points.size(); ++m)
	{
		const PointState &st = m_points[m];
		if (st.enabled && !st.registered && st.ppId < 16)
		{
			m_unreg = (uint16_t)(m_unreg | (uint16_t)(1u << st.ppId));
		}
	}
}

} /* namespace ts */
