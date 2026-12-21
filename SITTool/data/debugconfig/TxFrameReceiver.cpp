#include "TxFrameReceiver.h"
#include "../../../shared/proto/proto_def.h"
#include "../../../shared/proto/crc16.h"
#include <string.h>

/* ---- 大端工具 ---- */

uint16_t TxFrameReceiver::readBE16(const uint8_t *p)
{
	return (uint16_t(p[0]) << 8) | uint16_t(p[1]);
}

uint32_t TxFrameReceiver::readBE32(const uint8_t *p)
{
	return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
	       (uint32_t(p[2]) << 8)  |  uint32_t(p[3]);
}

/* ---- 校验（mode 0 = 负载异或）---- */

uint16_t TxFrameReceiver::computeChecksum(const uint8_t *payload, uint16_t len)
{
	uint16_t cs = 0;
	for (uint16_t i = 0; i < len; i++)
		cs = uint16_t(cs ^ payload[i]);
	return cs;
}

/* ---- TxFrame 解析 ----
 *  布局：frame_head(2) pkt_seq(2) group_id(1) flags(1) payload(N) checksum(2)
 *  最小长度 = 2+2+1+1+0+2 = 8
 */
bool TxFrameReceiver::parseTxFrame(const uint8_t *data, size_t len, TxFrameView &out)
{
	/* 最小帧长 */
	if (data == nullptr || len < 8)
		return false;

	const uint16_t head = readBE16(data);
	if (head != SIT_HEAD_TX_FRAME)
		return false;

	out.frameHead = head;
	out.pktSeq   = readBE16(data + 2);
	out.groupId  = data[4];
	out.flags    = data[5];

	/* checksum 在尾部 2 字节；payload = 中间部分 */
	const uint16_t checksum = readBE16(data + len - 2);
	out.checksum = checksum;

	const uint16_t payloadLen = uint16_t(len - 8);	// 6B 头 + 2B checksum
	out.payload    = data + 6;
	out.payloadLen = payloadLen;

	/* 校验（mode 0：负载异或；mode 1：CRC16-CCITT） */
#if SIT_TX_CHECKSUM_MODE == 0
	const uint16_t calc = computeChecksum(out.payload, out.payloadLen);
	if (calc != checksum)
		return false;
#elif SIT_TX_CHECKSUM_MODE == 1
	const uint16_t calc = crc16_ccitt(out.payload, size_t(out.payloadLen));
	if (calc != checksum)
		return false;
#endif

	return true;
}

/* ---- 构造 ---- */

TxFrameReceiver::TxFrameReceiver()
	: m_sentConfigSeq(0), m_configMismatchNotified(false)
{
	reset();
}

void TxFrameReceiver::reset()
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_configMismatchNotified = false;
	for (int c = 0; c < kMaxCpu; c++)
	{
		memset(m_cpu[c].slotValue, 0, sizeof(m_cpu[c].slotValue));
		memset(m_cpu[c].slotValid, 0, sizeof(m_cpu[c].slotValid));
		m_cpu[c].groups.clear();
		m_cpu[c].expectSeqValid = false;
		m_cpu[c].expectSeq = 0;
		m_cpu[c].lastFrameConfigMatched = false;
		m_cpu[c].lastRxMs = 0;
		m_cpu[c].stat = TxRecvStats();
	}
}

void TxFrameReceiver::setGroupTable(uint8_t cpuId, const std::vector<TxGroupRange> &groups)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu) return;
	m_cpu[cpuId].groups = groups;
}

void TxFrameReceiver::clearGroupTable(uint8_t cpuId)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu) return;
	m_cpu[cpuId].groups.clear();
}

void TxFrameReceiver::setSentConfigSeq(uint32_t seq)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_sentConfigSeq = seq;
}

void TxFrameReceiver::invalidateAllSlots(uint8_t cpuId)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu) return;
	memset(m_cpu[cpuId].slotValid, 0, sizeof(m_cpu[cpuId].slotValid));
}

/* ---- 核心入口 ---- */

bool TxFrameReceiver::onTxFrame(const uint8_t *data, size_t len, uint8_t cpuId, uint64_t nowMs,
                                bool *acceptedForBus, TxFrameView *acceptedView)
{
	if (acceptedForBus != nullptr)
		*acceptedForBus = false;

	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu)
		return false;

	CpuState &cs = m_cpu[cpuId];
	cs.stat.totalFrames++;

	/* 1. 解析（帧头 / 长度 / 校验） */
	TxFrameView f;
	if (!parseTxFrame(data, len, f))
	{
		cs.stat.badFrame++;
		return false;
	}

	/* 2. 配置序号校验（硬规则 4） */
	const uint8_t seqLsb = uint8_t((f.flags >> 7) & 0x01);
	const uint8_t expectedLsb = uint8_t(m_sentConfigSeq & 0x01);
	if (seqLsb != expectedLsb)
	{
		cs.lastFrameConfigMatched = false;
		cs.stat.configMismatch++;
		if (!m_configMismatchNotified)
			m_configMismatchNotified = true;
		/* 不回填、不报错返回 true（帧本身合法，只是配置不匹配） */
		return true;
	}
	cs.lastFrameConfigMatched = true;

	/* 3. pktSeq 缺口检测（硬规则 3：只记录不推测） */
	if (cs.expectSeqValid)
	{
		const uint16_t expected = uint16_t(cs.expectSeq + 1);
		if (f.pktSeq != expected)
		{
			const uint16_t gap = uint16_t(f.pktSeq - expected);
			cs.stat.gapEvents++;
			cs.stat.gapPackets += gap;
		}
	}
	cs.expectSeq = f.pktSeq;
	cs.expectSeqValid = true;

	/* 4. 组表查表（硬规则 2） */
	const TxGroupRange *g = nullptr;
	for (size_t i = 0; i < cs.groups.size(); i++)
	{
		if (cs.groups[i].valid && cs.groups[i].groupId == f.groupId)
		{
			g = &cs.groups[i];
			break;
		}
	}
	if (g == nullptr)
	{
		cs.stat.badGroup++;
		return true;	// 帧合法但组号无效
	}

	/* 5. 按 slot 回填（硬规则 1） */
	const uint16_t availSlots = uint16_t(f.payloadLen / SIT_TX_SLOT_BYTES);
	const uint16_t n = (g->count < availSlots) ? g->count : availSlots;
	for (uint16_t i = 0; i < n; i++)
	{
		const uint16_t slot = uint16_t(g->firstSlot + i);
		if (slot >= kMaxSlot) break;
		cs.slotValue[slot] = readBE32(f.payload + i * SIT_TX_SLOT_BYTES);
		cs.slotValid[slot] = true;
	}
	cs.stat.filledSlots += n;

	/* 6. 完整性 / 降级 / seqlock 丢弃标志（H-P1-3） */
	if (f.flags & SIT_TXF_INCOMPLETE)
		cs.stat.incomplete++;
	if (f.flags & SIT_TXF_DEGRADED)
		cs.stat.degraded++;
	if (f.flags & SIT_TXF_SEQLOCK_DROP)
		cs.stat.seqlockDrop++;

	cs.lastRxMs = nowMs;
	if (acceptedForBus != nullptr)
		*acceptedForBus = true;
	if (acceptedView != nullptr)
		*acceptedView = f;
	return true;
}

/* ---- 槽位读取 ---- */

uint32_t TxFrameReceiver::readSlot(uint8_t cpuId, uint16_t slot) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu || slot >= kMaxSlot) return 0;
	return m_cpu[cpuId].slotValue[slot];
}

bool TxFrameReceiver::isSlotValid(uint8_t cpuId, uint16_t slot) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu || slot >= kMaxSlot) return false;
	return m_cpu[cpuId].slotValid[slot];
}

uint16_t TxFrameReceiver::lastPktSeq(uint8_t cpuId) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	// expectSeq 在 onTxFrame 里每帧都被推进成刚收到的 pktSeq，所以它就是"最后收到的包号"
	if (cpuId >= kMaxCpu || !m_cpu[cpuId].expectSeqValid) return 0;
	return m_cpu[cpuId].expectSeq;
}

bool TxFrameReceiver::lastFrameConfigMatched(uint8_t cpuId) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu) return false;
	return m_cpu[cpuId].lastFrameConfigMatched;
}

/* ---- 统计 ---- */

TxRecvStats TxFrameReceiver::stats(uint8_t cpuId) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu) return TxRecvStats();
	return m_cpu[cpuId].stat;
}

bool TxFrameReceiver::configMismatchNotified() const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return m_configMismatchNotified;
}

void TxFrameReceiver::resetConfigMismatchNotified()
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_configMismatchNotified = false;
}
