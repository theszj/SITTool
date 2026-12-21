#pragma once

/*
	TxFrame 周期回传帧解析与槽位回填（U11）

	对应 03 §3.4.2 伪代码 + 四条硬规则。
	纯逻辑层：无 Qt、无 Q_OBJECT，可 g++ 独立测试。

	四条硬规则：
	1. 按 slot 回填，不按到达顺序
	2. group_id 必须查组表（CompiledConfig.plan.groups）得槽位区间
	3. 缺口只记录不推测——缺失槽位保持上次值 + slotValid=false，不插值
	4. 必须校验配置序号：flags.bit7 对 sentConfigSeq 最低位；不一致置
	   configMismatch，停止回填（防止旧配置数据混入新变量表）

	TxFrame 布局（64 B 固定 / 实际长度可变，大端）：
	  frame_head(2) pkt_seq(2) group_id(1) flags(1) payload(≤56) checksum(2)

	注意：
	  · frame_head 取值为哨兵 SIT_TX_HEAD_UNRESOLVED（0xFFFF），待飞控方冻结。
	    冻结后只改 proto_def.h 一行宏，本文件不改。
	  · checksum 口径 SIT_TX_CHECKSUM_MODE=0（负载异或），待冻结。
	  · 解析用手工大端读，禁止 memcpy 结构体（U09 教训）。
*/

#include <stdint.h>
#include <stddef.h>
#include <mutex>
#include <vector>

/* 组区间（与 DebugConfigCompiler.h 的 GroupRange 同布局，此处独立定义避免
   引入 DebugConfig.h 的 Qt 依赖；调用方负责填入一致的值） */
struct TxGroupRange
{
	uint16_t groupId = 0;
	uint16_t firstSlot = 0;
	uint16_t count = 0;
	bool valid = false;		// false = 该 groupId 未登记
};

/* 统计 */
struct TxRecvStats
{
	uint32_t totalFrames = 0;
	uint32_t badFrame = 0;			// 帧头/长度/校验错
	uint32_t configMismatch = 0;	// flags.bit7 与 sentConfigSeq 不一致
	uint32_t badGroup = 0;			// group_id 查表失败
	uint32_t incomplete = 0;		// TXF_INCOMPLETE 置位
	uint32_t gapEvents = 0;			// pktSeq 跳变次数
	uint32_t gapPackets = 0;		// 跳变丢失的包数累计
	uint32_t filledSlots = 0;		// 回填槽位总数
	uint32_t degraded = 0;			// H-P1-3：TXF_DEGRADED (0x02) 置位帧数
	uint32_t seqlockDrop = 0;		// H-P1-3：TXF_SEQLOCK_DROP (0x04) 置位帧数
};

/* 解析结果 */
struct TxFrameView
{
	uint16_t frameHead = 0;
	uint16_t pktSeq = 0;
	uint8_t  groupId = 0;
	uint8_t  flags = 0;
	const uint8_t *payload = nullptr;
	uint16_t payloadLen = 0;
	uint16_t checksum = 0;
};

class TxFrameReceiver
{
public:
	static const int kMaxCpu  = 8;
	static const int kMaxSlot = 1024;	// SIT_CFG_SAMPLES_MAX

	TxFrameReceiver();

	/* 配置组表（每个 CPU 一份，来自 CompiledConfig.plan.groups） */
	void setGroupTable(uint8_t cpuId, const std::vector<TxGroupRange> &groups);
	void clearGroupTable(uint8_t cpuId);

	/* 本次下发的配置序号（用于 flags.bit7 校验） */
	void setSentConfigSeq(uint32_t seq);

	/* 核心入口：解析 + 回填一帧。
	   返回 true  = 帧被接受（含 configMismatch / badGroup 的帧——只统计不回填）
	   返回 false = 帧本身损坏（badFrame++）
	   acceptedForBus/acceptedView：仅当通过 bit7 校验且组号有效时置 true，供 DebugDataBus 同源消费。 */
	bool onTxFrame(const uint8_t *data, size_t len, uint8_t cpuId, uint64_t nowMs,
	               bool *acceptedForBus = nullptr, TxFrameView *acceptedView = nullptr);

	/* 读槽位 */
	uint32_t readSlot(uint8_t cpuId, uint16_t slot) const;
	bool isSlotValid(uint8_t cpuId, uint16_t slot) const;

	/* S07：最后收到的包序号（0 = 还没收到过）。异常日志的"包号"栏要用它。 */
	uint16_t lastPktSeq(uint8_t cpuId) const;

	/* 记录门控修复：最近一帧合法回传的配置序号(Lsb)是否与本次下发一致（非粘滞）。
	   累计的 configMismatch 只增不减，不能用来判断"当前是否生效"；
	   本标志每收到一帧合法回传就刷新，供未收到 0x14 状态帧时兜底判定。 */
	bool lastFrameConfigMatched(uint8_t cpuId) const;

	/* 将某 CPU 全部槽位置为无效（新周期开始时调用，配合"缺口不插值"） */
	void invalidateAllSlots(uint8_t cpuId);

	/* 统计 */
	TxRecvStats stats(uint8_t cpuId) const;
	bool configMismatchNotified() const;
	void resetConfigMismatchNotified();

	/* 全部复位 */
	void reset();

	/* ---- 纯函数工具（public 供测试） ---- */
	static uint16_t readBE16(const uint8_t *p);
	static uint32_t readBE32(const uint8_t *p);
	static bool parseTxFrame(const uint8_t *data, size_t len, TxFrameView &out);
	static uint16_t computeChecksum(const uint8_t *payload, uint16_t len);

private:
	struct CpuState
	{
		uint32_t slotValue[kMaxSlot];
		bool     slotValid[kMaxSlot];
		std::vector<TxGroupRange> groups;
		bool     expectSeqValid;
		uint16_t expectSeq;
		bool     lastFrameConfigMatched;	// 最近一帧合法回传的配置序号是否匹配（非粘滞）
		uint64_t lastRxMs;
		TxRecvStats stat;
	};

	mutable std::mutex m_mutex;
	CpuState m_cpu[kMaxCpu];
	uint32_t m_sentConfigSeq;
	bool     m_configMismatchNotified;
};
