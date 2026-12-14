#ifndef TS_TX_STREAM_H
#define TS_TX_STREAM_H

/*
 * TsTxStream.h —— 周期回传组帧（TS11，纯 C++，无 Qt）
 *
 * 职责单一：把 slotValue[] + 组表 变成"下一帧 TxFrame 字节"。
 *
 * 口径（00 §7 TS11 / 03 §4.6）：
 *   · 每拍一帧，组号按 pktSeq % groupCount 轮转（0,1,2,...,0,1,...）；
 *   · 帧内只放本组的 [firstSlot, firstSlot+count) 段，最多 14 槽；
 *   · flags = SIT_TXF_INCOMPLETE | SIT_TXF_DEGRADED | (activeSeq&1 ? 0x80 : 0)
 *     —— bit7 是**当前生效配置** seq 的最低位，不是刚下发那个（TS05 判据）；
 *   · 发送失败只计数、不重传、不补发积压包（由调用方保证每拍只调一次）。
 *
 * 本文件不含 proto_def.h（会被 TsInstance.h 包含，而后者带 Q_OBJECT），
 * 协议常量只在 .cpp 里引用。
 */

#include <stdint.h>
#include <stddef.h>
#include <vector>

#include "TsRuntimeConfig.h"

namespace ts
{

struct TxStreamStats
{
	uint32_t frames;		/* 已组出的帧数 */
	uint32_t incomplete;	/* 其中带 INCOMPLETE 位的帧数 */
	uint32_t emptyGroup;	/* 没有组表（无采集条目）时的调用次数 */
	uint32_t buildErr;		/* 组帧失败（缓冲不足等） */

	TxStreamStats();
	void reset();
};

class TxStream
{
public:
	TxStream();

	/* 装配：组表与生效配置序号在**上电**时定死；会分配内存，不在周期路径调用。 */
	void configure(const SlotPlan &plan, uint32_t activeSeq);

	/* 每次上电/复位把包号归零（与真机重启后的 pkt_seq 行为一致）。 */
	void reset();

	/* 组下一帧。返回帧字节数；0 = 没有组表或组帧失败（此时不发）。
	   slotValues 为采样槽位数组（绝对槽号索引），slotCount 为其长度。 */
	size_t nextFrame(uint8_t *out, size_t cap,
					 const uint32_t *slotValues, uint32_t slotCount,
					 bool degraded);

	uint16_t pktSeq() const { return m_pktSeq; }
	uint16_t groupCount() const { return (uint16_t)m_groups.size(); }
	const TxStreamStats &stats() const { return m_stats; }

private:
	std::vector<GroupRange> m_groups;
	uint32_t m_activeSeq;
	uint16_t m_pktSeq;
	TxStreamStats m_stats;
};

} /* namespace ts */

#endif /* TS_TX_STREAM_H */
