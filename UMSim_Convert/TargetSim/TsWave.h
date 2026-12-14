#ifndef TS_WAVE_H
#define TS_WAVE_H

/*
 * TsWave.h —— 波形注入执行器（TS10，纯 C++，无 Qt）
 *
 * 职责单一：把 RuntimeConfig.waves 变成"目标地址上的一个波形值"。
 *
 * 波形编号以**上位机编码器**为准（DebugConfig.h 的 DC_WAVE_*）：
 *   1 = 阶跃  2 = 三角  3 = 扫频
 * 注意：02 §5.5 / 03 §5.5 的表写的是 0=常值/1=扫频/2=阶跃/3=三角，与上位机代码不一致；
 * 配置块是上位机编出来的，所以目标机必须跟上位机。该冲突已在 TS10 记录里登记。
 *
 * 数值口径（Q16.16）：
 *   amp 是**有符号 Q16.16**，工程量 = (int32_t)amp / 65536；
 *   freq / freqEnd 单位 Hz（03 §5.5.0：1 Hz、10 ms 周期时相位步进约 4.3e7，即 2^32 × 周期秒数）。
 *
 * 三段时序：
 *   prepare(k)  前置段：推进相位/三角状态；进区间首拍只初始化，不前进
 *   apply(pp)   k∈[start,end] 且 ppId 匹配才写；区间外**不写**（内存保持末值）
 *   reset()     0x03/0x04：状态归零、phase 回 0
 *
 * 与真机的差异（仿真约定）：
 *   1) 真机要求回调全定点（软浮点/查表），本程序用 double + std::sin 算再转位模式，
 *      因此**不验证软浮点精度**（能力边界里已声明）；
 *   2) 真机用 256 点 LUT + 线性插值，误差待飞控方给；这里用精确 sin。
 */

#include <stdint.h>
#include <stddef.h>
#include <vector>

#include "TsMemory.h"
#include "TsRuntimeConfig.h"

namespace ts
{

enum { kWaveSlotCapacity = 32 };		/* = 上位机 SIT_CFG_WAVES_MAX */

/* 波形编号（与上位机 DebugConfig.h 一致） */
enum
{
	WaveStep = 1,
	WaveTri = 2,
	WaveSweep = 3
};

struct WaveStats
{
	uint32_t entries;		/* 参与注入的条目 */
	uint32_t applied;		/* 实际写入次数 */
	uint32_t badType;		/* targetType/targetWidth 不支持（含 f64/宽度 8） */
	uint32_t badFreq;		/* freq=0，或扫频 freqEnd=0/等于 freq */
	uint32_t badRange;		/* start > end */
	uint32_t badMode;		/* injectMode 不是 0/1 */
	uint32_t wrapErr;		/* slot 越界（条目丢弃） */
	uint32_t slotDup;		/* slot 重复（后者丢弃） */
	uint32_t unmapped;		/* 目标地址所在页未映射 */

	WaveStats();
	void reset();
};

class WaveInjector
{
public:
	WaveInjector();

	/* 装配：过滤非法条目、按 slot 建状态表；cycleMs 用于 Hz → 相位步进。
	   会分配内存，只在上电时调用。 */
	void configure(const std::vector<RtWave> &waves, int cycleMs, uint32_t slotCapacity);

	/* 前置段：每个控制周期**控制律之前**调用一次。不分配内存。 */
	void prepare(uint32_t cycle);

	/* 回调：命中程序点时调用，只写 ppId 匹配且在区间内的条目。 */
	void apply(uint8_t ppId, uint32_t cycle, Memory &mem);

	/* 复位（0x03/0x04）：相位/三角/扫频状态归零，装配结果保留。 */
	void reset();

	const WaveStats &stats() const { return m_stats; }
	uint32_t count() const { return (uint32_t)m_items.size(); }
	const std::vector<RtWave> &items() const { return m_items; }

	/* 单测/诊断：某槽当前瞬时值（工程量）与扫频相位步进（Q16） */
	double valueAt(uint16_t slot) const;
	int64_t stepQ16At(uint16_t slot) const;
	uint32_t phaseAt(uint16_t slot) const;

private:
	struct WaveRuntime
	{
		uint8_t  inited;
		uint32_t phase;			/* Q32：0..2^32 表示 0..2π */
		int64_t  stepQ16;		/* 相位步进（Q32 的 Q16 表示） */
		int64_t  stepEndQ16;	/* 扫频终止步进（钳位用） */
		int64_t  accelQ16;		/* 每周期步进增量（扫频） */
		double   triValue;		/* 三角当前值（工程量） */
		double   triStep;		/* 三角每拍步长（工程量，正数） */
		double   dir;			/* +1 / -1 */
		double   lastValue;		/* 最近一次算出的工程量（诊断） */

		WaveRuntime()
			: inited(0), phase(0), stepQ16(0), stepEndQ16(0), accelQ16(0)
			, triValue(0.0), triStep(0.0), dir(1.0), lastValue(0.0) {}
	};

	static void writeValue(Memory &mem, const RtWave &w, double value, bool add,
						   WaveStats &stats);

	std::vector<RtWave> m_items;
	std::vector<WaveRuntime> m_rt;		/* 按 slot 索引 */
	WaveStats m_stats;
	int m_cycleMs;
	double m_ampQ16Scale;				/* 65536.0，留成成员便于一处改 */
};

} /* namespace ts */

#endif /* TS_WAVE_H */
