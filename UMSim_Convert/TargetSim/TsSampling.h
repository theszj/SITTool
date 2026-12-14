#ifndef TS_SAMPLING_H
#define TS_SAMPLING_H

/*
 * TsSampling.h —— 采集动作执行器（TS08，纯 C++，无 Qt）
 *
 * 职责单一：把 RuntimeConfig.samples 变成 slotValue[]。
 *
 * 三条与上位机必须同源的口径：
 *   1) need = ceil(width/4)（上位机 dcSlotNeed 同式），**不是** width/4；
 *      多槽只剩 f64 一条路径（2 槽）——数组/结构体按规则一律丢弃（见下）。
 *   2) 每个 4 字节字按**地址从低到高**依次写 slotValue[slot+i]；
 *      大端机上低地址字是数值的高 32 位，f64 的两槽不能颠倒。
 *   3) 不足 4 字节的尾字放在 32 位槽的**低位**：无符号补 0、有符号按位宽符号扩展
 *      （与上位机 DebugConfigCodec::slotValueToDouble 的取值口径一致：
 *       它取 bits & 0xFFFF 再按 i16 解释，因此槽里必须是符号扩展后的值）。
 *
 * 数组规则（2026-11-12）：**只允许单个数组元素**。type 为 ARRAY/STRUCT 的条目
 * 在 configure() 里直接丢弃并计 badType —— 配置块里聚合类型没有元素类型，
 * 按字节搬运得到的槽位没人能解释成数。要看全部元素由用户在采集表里逐个添加。
 *
 * 不做什么：
 *   · 不分配/不重排槽位（slot 随配置块下发，上位机已算好）；
 *   · 不做 seqlock（仿真里采样与组帧同线程，后置段在控制律之后，
 *     不存在"前半新后半旧"；真机才需要 R1.seq_lock）；
 *   · 不碰 socket、不碰 Qt，可用 g++ 直接跑单测。
 *
 * 约束：本文件**不含 proto_def.h**（它会被 TsInstance.h 包含，而后者带 Q_OBJECT，
 * moc 命令行没有 ..\shared\proto 路径）。类型枚举只在 .cpp 里引用。
 */

#include <stdint.h>
#include <stddef.h>
#include <vector>

#include "TsMemory.h"
#include "TsRuntimeConfig.h"

namespace ts
{

/* 单条采集上限：56 B = 14 槽 = 上位机 dcMaxVarBytes（SIT_TX_PAYLOAD_MAX）。
   超过它的条目在上位机侧就编不进配置块，这里只做防御。 */
enum { kSampleMaxItemBytes = 56 };

/* 程序点编号上限：unregMask 是 u16，上位机也只登记 ppId<16 的点；
   超出 16 的采集条目没有可命中的程序点，直接计数丢弃。 */
enum { kSampleMaxPpId = 16 };

struct SampleStats
{
	uint32_t entries;		/* 参与采集的条目（cpuId 匹配且字段合法） */
	uint32_t runs;			/* 实际采集成功的条目次数（每命中一次计一条） */
	uint32_t unmapped;		/* 首/末字节落在未映射页的条目次数（读 0） */
	uint32_t slotErr;		/* slot+need 超出槽位容量（配置期即丢弃） */
	uint32_t badWidth;		/* width=0 或超过 kSampleMaxItemBytes */
	uint32_t badType;		/* ARRAY/STRUCT：只允许单个元素，整块条目一律丢弃（2026-11-12 规则） */
	uint32_t badPp;			/* ppId >= kSampleMaxPpId（无可命中的程序点） */
	uint32_t wrongCpu;		/* cpuId 非本机（配置期丢弃） */
	uint32_t crossGroup;	/* slot..slot+need-1 跨两个回传组（配置编译应保证不出现） */

	SampleStats();
	void reset();
};

class Sampler
{
public:
	Sampler();

	/* 装配：只保留 cpuId==本机的条目，按 ppId 建索引；槽位表清零（等价 RAM 复位）。
	   slotCapacity 由调用方给（Runtime::kSlotCapacity），<=0 时按 4096 处理。
	   本函数会分配内存，**只在上电/重建时调用**，不在周期路径上。 */
	void configure(const std::vector<RtSample> &samples, uint8_t cpuId,
				   uint32_t slotCapacity);

	/* 清槽位与统计（保留装配结果）。上电已由 configure 清零，本函数供复位用。 */
	void clearSlots();

	/* 命中一个程序点：只处理 ppId 匹配的条目，写 slotValue[slot..slot+need)。
	   周期路径调用：**不分配内存**、不写日志。 */
	void collect(uint8_t ppId, Memory &mem);

	const SampleStats &stats() const { return m_stats; }
	uint32_t slotAt(uint16_t slot) const;
	const uint32_t *slotValues() const;
	uint32_t slotCount() const { return (uint32_t)m_slot.size(); }
	uint32_t maxEnd() const { return m_maxEnd; }
	uint32_t entries() const { return (uint32_t)m_items.size(); }
	uint32_t entriesAt(uint8_t ppId) const;
	const std::vector<RtSample> &items() const { return m_items; }

private:
	std::vector<RtSample> m_items;		/* 按 ppId 升序排列（configure 时定序） */
	std::vector<uint32_t> m_begin;		/* m_begin[pp] .. m_begin[pp+1] 是本 pp 的区间 */
	std::vector<uint32_t> m_slot;		/* slotValue[]，长度 = maxEnd */
	uint32_t m_maxEnd;
	SampleStats m_stats;
	uint8_t m_cpuId;
};

} /* namespace ts */

#endif /* TS_SAMPLING_H */
