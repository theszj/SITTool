#include "DebugDataBus.h"
#include "../../../shared/proto/proto_def.h"
#include <string.h>

/* ---- 大端读 ---- */
static uint32_t readBE32(const uint8_t *p)
{
	return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
	       (uint32_t(p[2]) << 8)  |  uint32_t(p[3]);
}

DebugDataBus::DebugDataBus()
	: m_ringHead(0), m_pushFn(nullptr), m_pushCtx(nullptr)
{
	reset();
}

void DebugDataBus::reset()
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_ring.clear();
	m_ring.reserve(kRingCap);
	m_ringHead = 0;
	for (int c = 0; c < kMaxCpu; c++)
	{
		memset(m_cpu[c].slotValue, 0, sizeof(m_cpu[c].slotValue));
		memset(m_cpu[c].slotValid, 0, sizeof(m_cpu[c].slotValid));
		memset(m_cpu[c].slotGap,   0, sizeof(m_cpu[c].slotGap));
		memset(m_cpu[c].dirty,     0, sizeof(m_cpu[c].dirty));
		m_cpu[c].hasNewFrame = false;
		m_cpu[c].groups.clear();
		m_cpu[c].lastRxMs = 0;
		m_cpu[c].stat = Stats();
	}
}

void DebugDataBus::setGroupTable(uint8_t cpuId, const std::vector<DbusGroupRange> &groups)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu) return;
	m_cpu[cpuId].groups = groups;
	if (groups.empty())
	{
		m_cpu[cpuId].hasNewFrame = false;
		memset(m_cpu[cpuId].dirty, 0, sizeof(m_cpu[cpuId].dirty));
	}
}

void DebugDataBus::setPushCallback(PushFn fn, void *ctx)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_pushFn = fn;
	m_pushCtx = ctx;
}

/* ---- 喂数据 ---- */
void DebugDataBus::onFrameReceived(uint8_t cpuId, uint8_t groupId, uint8_t flags,
                                    uint16_t pktSeq,
                                    const uint8_t *payload, uint16_t payloadLen,
                                    uint64_t nowMs)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu || payload == nullptr)
		return;

	CpuState &cs = m_cpu[cpuId];
	cs.stat.framesReceived++;

	/* 查组表 */
	const DbusGroupRange *g = nullptr;
	for (size_t i = 0; i < cs.groups.size(); i++)
	{
		if (cs.groups[i].valid && cs.groups[i].groupId == groupId)
		{
			g = &cs.groups[i];
			break;
		}
	}
	if (g == nullptr)
		return;	// 组号无效，跳过（统计在 TxFrameReceiver）

	/* 按 slot 回填 */
	const uint16_t avail = uint16_t(payloadLen / SIT_TX_SLOT_BYTES);
	const uint16_t n = (g->count < avail) ? g->count : avail;

	for (uint16_t i = 0; i < n; i++)
	{
		const uint16_t slot = uint16_t(g->firstSlot + i);
		if (slot >= kMaxSlot) break;

		const uint32_t val = readBE32(payload + i * SIT_TX_SLOT_BYTES);
		cs.slotValue[slot] = val;
		cs.slotValid[slot] = true;
		cs.slotGap[slot]   = false;
		cs.dirty[slot]     = true;
		cs.stat.slotsFilled++;

		/* 环形缓冲 */
		if (m_ring.size() < kRingCap)
		{
			RawEntry e = { cpuId, slot, val, pktSeq, nowMs };
			m_ring.push_back(e);
		}
		else
		{
			m_ring[m_ringHead] = RawEntry{ cpuId, slot, val, pktSeq, nowMs };
			m_ringHead = (m_ringHead + 1) % kRingCap;
		}
	}

	/* TXF_INCOMPLETE / DEGRADED / SEQLOCK_DROP 统计与缺口标记（H-P1-3） */
	if (flags & SIT_TXF_INCOMPLETE)
	{
		cs.stat.incompleteFrames++;
		for (uint16_t i = n; i < g->count; i++)
		{
			const uint16_t slot = uint16_t(g->firstSlot + i);
			if (slot < kMaxSlot)
			{
				cs.slotGap[slot] = true;
				cs.stat.gapSlots++;
			}
		}
	}
	if (flags & SIT_TXF_DEGRADED)
		cs.stat.degradedFrames++;
	if (flags & SIT_TXF_SEQLOCK_DROP)
		cs.stat.seqlockDrops++;

	cs.hasNewFrame = true;
	cs.lastRxMs = nowMs;
}

/* ---- 20 ms tick：合并推送 ---- */
void DebugDataBus::tick()
{
	struct PendingPush
	{
		bool fire;
		uint32_t dirtyCount;
	} pending[kMaxCpu];

	PushFn fn = nullptr;
	void *ctx = nullptr;
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		fn = m_pushFn;
		ctx = m_pushCtx;
		for (int c = 0; c < kMaxCpu; c++)
		{
			pending[c].fire = false;
			pending[c].dirtyCount = 0;

			CpuState &cs = m_cpu[c];
			const bool hadNewFrame = cs.hasNewFrame;
			cs.hasNewFrame = false;
			uint32_t dirtyCount = 0;
			for (int s = 0; s < kMaxSlot; s++)
			{
				if (cs.dirty[s])
				{
					dirtyCount++;
					cs.dirty[s] = false;
				}
			}
			if (dirtyCount > 0 || hadNewFrame)
			{
				cs.stat.pushCount++;
				if (dirtyCount > cs.stat.dirtyPeak)
					cs.stat.dirtyPeak = dirtyCount;

				if (fn != nullptr)
				{
					pending[c].fire = true;
					pending[c].dirtyCount = dirtyCount;
				}
			}
		}
	}

	/* H-P0-5：锁外回调，防止 pushCallback 内重入 readSlot/stats 产生死锁 */
	if (fn != nullptr)
	{
		for (int c = 0; c < kMaxCpu; c++)
		{
			if (pending[c].fire)
				fn(ctx, (uint8_t)c, pending[c].dirtyCount);
		}
	}
}

/* ---- 快照读取 ---- */
uint32_t DebugDataBus::readSlot(uint8_t cpuId, uint16_t slot) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu || slot >= kMaxSlot) return 0;
	return m_cpu[cpuId].slotValue[slot];
}

bool DebugDataBus::isSlotValid(uint8_t cpuId, uint16_t slot) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu || slot >= kMaxSlot) return false;
	return m_cpu[cpuId].slotValid[slot];
}

bool DebugDataBus::isSlotGap(uint8_t cpuId, uint16_t slot) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu || slot >= kMaxSlot) return false;
	return m_cpu[cpuId].slotGap[slot];
}

bool DebugDataBus::hasData(uint8_t cpuId) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu) return false;
	return m_cpu[cpuId].stat.slotsFilled > 0;
}

uint64_t DebugDataBus::lastRxMs(uint8_t cpuId) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu) return 0;
	return m_cpu[cpuId].lastRxMs;
}

/* ---- 周期边界 ---- */
void DebugDataBus::beginNewCycle(uint8_t cpuId)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu) return;
	CpuState &cs = m_cpu[cpuId];
	for (int s = 0; s < kMaxSlot; s++)
	{
		if (cs.slotValid[s] && !cs.slotGap[s])
			cs.slotGap[s] = true;	// 上次有效 → 本周期暂未收到 → 先标 gap
		cs.slotValid[s] = false;	// 等待本周期填充
	}
}

/* ---- 统计 ---- */
DebugDataBus::Stats DebugDataBus::stats(uint8_t cpuId) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (cpuId >= kMaxCpu) return Stats();
	return m_cpu[cpuId].stat;
}

/* ---- 环形缓冲 ---- */
size_t DebugDataBus::rawRingSize() const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return m_ring.size();
}

const DebugDataBus::RawEntry *DebugDataBus::rawRingAt(size_t idx) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (idx >= m_ring.size()) return nullptr;
	/* 环形索引 → 线性下标 */
	if (m_ring.size() < kRingCap)
		return &m_ring[idx];
	size_t phys = (m_ringHead + idx) % kRingCap;
	return &m_ring[phys];
}

bool DebugDataBus::copyRawRingAt(size_t idx, RawEntry &out) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (idx >= m_ring.size()) return false;
	if (m_ring.size() < kRingCap)
	{
		out = m_ring[idx];
		return true;
	}
	const size_t phys = (m_ringHead + idx) % kRingCap;
	out = m_ring[phys];
	return true;
}
