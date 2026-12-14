#include "TsTxStream.h"

#include "TsProtocol.h"

#include "../../shared/proto/proto_def.h"

#include <string.h>

namespace ts
{

TxStreamStats::TxStreamStats()
{
	reset();
}

void TxStreamStats::reset()
{
	frames = 0;
	incomplete = 0;
	emptyGroup = 0;
	buildErr = 0;
}

TxStream::TxStream()
	: m_activeSeq(0)
	, m_pktSeq(0)
{
}

void TxStream::configure(const SlotPlan &plan, uint32_t activeSeq)
{
	m_groups = plan.groups;			/* 拷贝：上电后组表不再变 */
	m_activeSeq = activeSeq;
	m_pktSeq = 0;
	m_stats.reset();
}

void TxStream::reset()
{
	m_pktSeq = 0;
}

size_t TxStream::nextFrame(uint8_t *out, size_t cap,
						   const uint32_t *slotValues, uint32_t slotCount,
						   bool degraded)
{
	if (out == NULL || cap == 0)
	{
		++m_stats.buildErr;
		return 0;
	}
	if (m_groups.empty())
	{
		++m_stats.emptyGroup;
		return 0;
	}

	const uint16_t gi = (uint16_t)(m_pktSeq % (uint16_t)m_groups.size());
	const GroupRange &g = m_groups[(size_t)gi];

	uint32_t slots[SIT_TX_SLOTS_PER_PKT];
	memset(slots, 0, sizeof(slots));

	uint32_t n = (uint32_t)g.count;
	if (n > (uint32_t)SIT_TX_SLOTS_PER_PKT)
	{
		n = (uint32_t)SIT_TX_SLOTS_PER_PKT;
	}

	uint8_t flags = 0;

	/* 本组有槽位没有采样值（例如采集表被裁剪/本拍未回填）→ 置 INCOMPLETE，
	   让上位机知道这一帧是子集，而不是把它当完整数据画上去 */
	if ((uint32_t)g.firstSlot + n > slotCount)
	{
		flags = (uint8_t)(flags | (uint8_t)SIT_TXF_INCOMPLETE);
	}
	if (degraded)
	{
		flags = (uint8_t)(flags | (uint8_t)SIT_TXF_DEGRADED);
	}
	if ((m_activeSeq & 1u) != 0)
	{
		flags = (uint8_t)(flags | (uint8_t)SIT_TXF_CFG_SEQ_LSB);
	}

	for (uint32_t i = 0; i < n; ++i)
	{
		const uint32_t abs = (uint32_t)g.firstSlot + i;
		slots[i] = (abs < slotCount && slotValues != NULL) ? slotValues[abs] : 0u;
	}

	const size_t len = buildTxFrame(out, cap, m_pktSeq, (uint8_t)g.groupId,
									flags, slots, (uint8_t)n);
	if (len == 0)
	{
		++m_stats.buildErr;
		return 0;
	}

	++m_pktSeq;						/* 只有组帧成功才推进包号，丢帧不会打乱组轮转 */
	++m_stats.frames;
	if ((flags & (uint8_t)SIT_TXF_INCOMPLETE) != 0)
	{
		++m_stats.incomplete;
	}
	return len;
}

} /* namespace ts */
