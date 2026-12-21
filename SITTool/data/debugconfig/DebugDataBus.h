#pragma once

/*
	DebugDataBus —— 回传数据桥（工作线程 → UI）

	对应 04 号文 U12 / 03 §3.4.1（合并推送）与 §3.4.3（完整性标志）。
	纯逻辑层：无 Qt、无 Q_OBJECT，可 g++ 独立测试。

	职责：
	1. 环形缓冲保留原始条目（cpuId, slot, value, pktSeq, ts）供离线对齐（U19）
	2. 维护"当前槽位值 + 有效/缺口"三元组，供 UI 快照读取
	3. 20 ms 合并推送：tick() 时统计脏槽位数、产出快照计数，调用 pushCallback
	4. 缺口不插值：invalid 槽位保留上次值 + gap 标记，绘图断线

	数据流：
	  TxFrameReceiver.onTxFrame → DebugDataBus.onFrameReceived（写内部状态）
	  MulticastThreadWork QTimer 20ms → DebugDataBus.tick → pushCallback（合并推送）
	  UI 线程 → readSlot / isGap / hasData（读快照）
*/

#include <stdint.h>
#include <stddef.h>
#include <mutex>
#include <vector>

/* 从 TxFrameReceiver 复制的组区间（避免循环 include） */
struct DbusGroupRange
{
	uint16_t groupId = 0;
	uint16_t firstSlot = 0;
	uint16_t count = 0;
	bool valid = false;
};

class DebugDataBus
{
public:
	static const int kMaxCpu  = 8;
	static const int kMaxSlot = 1024;

	DebugDataBus();

	/* ---- 组表注入（U12 接入时从 CompiledConfig.plan 复制） ---- */
	void setGroupTable(uint8_t cpuId, const std::vector<DbusGroupRange> &groups);

	/* ---- 喂数据：TxFrameReceiver 每收到一帧后调用 ---- */
	/* 解析 groupId → 填槽位 + 标记脏位。payload 为帧内 slot 值区（大端 u32 × N） */
	void onFrameReceived(uint8_t cpuId, uint8_t groupId, uint8_t flags,
	                     uint16_t pktSeq,
	                     const uint8_t *payload, uint16_t payloadLen,
	                     uint64_t nowMs);

	/* ---- 20 ms tick：合并推送（统计脏槽位 → 清脏位 → 回调） ---- */
	/* pushCallback: void(ctx, cpuId, dirtyCount)；返回值 = 是否已推（供测试断言） */
	typedef void (*PushFn)(void *ctx, uint8_t cpuId, uint32_t dirtyCount);
	void setPushCallback(PushFn fn, void *ctx);
	void tick();

	/* ---- 快照读取（UI 线程调用；简单锁粒度 = 单次读） ---- */
	uint32_t readSlot(uint8_t cpuId, uint16_t slot) const;
	bool isSlotValid(uint8_t cpuId, uint16_t slot) const;
	bool isSlotGap(uint8_t cpuId, uint16_t slot) const;
	bool hasData(uint8_t cpuId) const;
	uint64_t lastRxMs(uint8_t cpuId) const;

	/* ---- 周期边界：新周期开始时标全部槽位无效（缺口不插值的前提） ---- */
	void beginNewCycle(uint8_t cpuId);

	/* ---- 统计 ---- */
	struct Stats
	{
		uint32_t framesReceived = 0;
		uint32_t slotsFilled = 0;
		uint32_t pushCount = 0;
		uint32_t dirtyPeak = 0;
		uint32_t gapSlots = 0;
		uint32_t incompleteFrames = 0;	// H-P1-3：SIT_TXF_INCOMPLETE 帧数
		uint32_t degradedFrames = 0;	// H-P1-3：SIT_TXF_DEGRADED 帧数
		uint32_t seqlockDrops = 0;		// H-P1-3：SIT_TXF_SEQLOCK_DROP 帧数
	};
	Stats stats(uint8_t cpuId) const;

	/* ---- 环形缓冲（原始条目，供 U19 离线对齐） ---- */
	struct RawEntry
	{
		uint8_t  cpuId;
		uint16_t slot;
		uint32_t value;
		uint16_t pktSeq;
		uint64_t ts;
	};
	size_t rawRingSize() const;
	const RawEntry *rawRingAt(size_t idx) const;
	bool copyRawRingAt(size_t idx, RawEntry &out) const;

	void reset();

private:
	struct CpuState
	{
		uint32_t slotValue[kMaxSlot];
		bool     slotValid[kMaxSlot];	// 本周期内已收到
		bool     slotGap[kMaxSlot];		// 缺口标记（上次有效但本周期缺失）
		bool     dirty[kMaxSlot];		// 自上次 tick 以来被写入
		bool     hasNewFrame;			// 自上次 tick 以来是否收到过通过组表校验的有效新帧
		std::vector<DbusGroupRange> groups;
		uint64_t lastRxMs;
		Stats stat;
	};

	mutable std::mutex m_mutex;
	CpuState m_cpu[kMaxCpu];

	/* 环形缓冲 */
	static const size_t kRingCap = 4096;
	std::vector<RawEntry> m_ring;
	size_t m_ringHead;

	PushFn m_pushFn;
	void *m_pushCtx;
};
