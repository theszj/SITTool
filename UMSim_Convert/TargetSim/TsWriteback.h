#ifndef TS_WRITEBACK_H
#define TS_WRITEBACK_H

/*
 * TsWriteback.h —— 写回动作执行器（TS09，纯 C++，无 Qt）
 *
 * 职责单一：把 RuntimeConfig.writes 变成"目标地址上的一个受区间约束的赋值"。
 *
 * 三段时序（00 §7 TS09 / 03 §5.4）：
 *   前置段 prepare(k)      k∈[start,end] 且 IDLE → 首次读原值存 shadow，转 ACTIVE
 *                          k > end 且 ACTIVE  → 把 shadow 写回**变量地址**，转 DONE
 *   回调   apply(pp)       ACTIVE 且 ppId 匹配 → 写 targetValue（按 type/width）
 *   终态   DONE            不再激活、不再写（单向，防 end 之后每拍重写）
 *
 * 三条实现口径：
 *   1) targetValue 是**原始位模式**（f32 即 IEEE754 位模式），不做数值换算；
 *      写 width=1/2/4 时取低 width 字节、按大端落盘。
 *   2) shadow 存的是"首次激活时该地址上的原值位模式"，恢复时按同宽度原样写回，
 *      **不重新采样**（否则控制律每拍改这个变量，恢复值会漂）。
 *   3) 恢复写的是变量地址，不是某个影子槽（R3 只是真机上的暂存，仿真不需要）。
 *
 * 与真机的差异（仿真约定）：真机的 R3 槽状态在异常上下文里共享；本程序按
 * 配置的 slot 索引状态，配置编译保证 slot 唯一（= 条目序号），因此等价。
 * 本文件不含 proto_def.h（会被 TsInstance.h 包含，而后者带 Q_OBJECT）。
 */

#include <stdint.h>
#include <stddef.h>
#include <vector>

#include "TsMemory.h"
#include "TsRuntimeConfig.h"

namespace ts
{

/* 写回槽位容量：与上位机 SIT_CFG_WRITES_MAX 同值（256 条）。
   这里不引 proto_def.h，故写死数值并在 .cpp 里做一致性断言。 */
enum { kWriteSlotCapacity = 256 };

enum WriteState
{
	WrIdle = 0,
	WrActive = 1,		/* 区间内，target 已生效 */
	WrDone = 2			/* 已恢复，本轮不再动 */
};

struct WriteStats
{
	uint32_t entries;			/* 参与写回的条目 */
	uint32_t activations;		/* 进入区间的次数 */
	uint32_t writes;			/* 实际写目标值的次数 */
	uint32_t restores;			/* 恢复 shadow 的次数 */
	uint32_t wrapErr;			/* slot 越界（条目被丢弃） */
	uint32_t slotDup;			/* slot 重复（后者被丢弃） */
	uint32_t badWidth;			/* width 不是 1/2/4（含 f64，写回不支持） */
	uint32_t badRange;			/* start > end */
	uint32_t unmapped;			/* 目标地址所在页未映射（读 shadow 或写目标时各计一次） */

	WriteStats();
	void reset();
};

class WriteBack
{
public:
	WriteBack();

	/* 装配：过滤非法条目、按 slot 建状态表。会分配内存，只在上电时调用。 */
	void configure(const std::vector<RtWrite> &writes, uint32_t slotCapacity);

	/* 前置段：在每个控制周期**控制律之前**调用一次。周期路径不分配。 */
	void prepare(uint32_t cycle, Memory &mem);

	/* 复位（0x03/0x04）：所有条目回 IDLE、shadow 失效，装配结果保留。
	   必须做——否则区间中途复位会留下 ACTIVE 的条目，等拍号再次越过 end
	   时把陈旧的 shadow 写回变量，表现为"复位后过一会儿某个量自己跳回去"。 */
	void reset();

	/* 回调：命中程序点时调用，只写 ppId 匹配且 ACTIVE 的条目。 */
	void apply(uint8_t ppId, uint32_t cycle, Memory &mem);

	const WriteStats &stats() const { return m_stats; }
	const std::vector<RtWrite> &items() const { return m_items; }
	uint32_t count() const { return (uint32_t)m_items.size(); }

	uint8_t stateAt(uint16_t slot) const;
	uint32_t shadowAt(uint16_t slot) const;
	bool shadowValidAt(uint16_t slot) const;

private:
	/* 按宽度读写原始位模式（大端）；width 只允许 1/2/4 */
	static uint32_t readRaw(Memory &mem, uint32_t addr, uint8_t width);
	static void writeRaw(Memory &mem, uint32_t addr, uint8_t width, uint32_t value);

	std::vector<RtWrite> m_items;
	std::vector<uint8_t> m_state;		/* 按 slot 索引 */
	std::vector<uint8_t> m_shadowValid;
	std::vector<uint32_t> m_shadow;
	WriteStats m_stats;
};

} /* namespace ts */

#endif /* TS_WRITEBACK_H */
