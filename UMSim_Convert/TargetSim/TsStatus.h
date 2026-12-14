#ifndef TS_STATUS_H
#define TS_STATUS_H

/*
 * TsStatus.h —— 状态帧 0x14 的状态推导与漏命中判定（TS12，纯 C++，无 Qt）
 *
 * 拆出来的原因：`state` / `flags` 的取值规则和"持续漏命中 → 降级"是本步全部判据，
 * 但它们原本埋在 TsInstance（带 Q_OBJECT）里，离线跑不了。这里做成纯函数/纯类：
 *
 *   statusFlags()  —— 由 4 个布尔/掩码推导 flags（不产生矛盾组合）
 *   statusState()  —— 由 3 个条件推导 state（优先级固定）
 *   MissWatch      —— 每点漏命中计数，连续 N 拍缺同一位则降级（单向，本次上电内不恢复）
 *
 * 位值以 proto_def.h 为准，本文件只给同值枚举；.cpp 里 static_assert 咬住。
 * 本文件不 include proto_def.h（会被 TsInstance.h 包含，而后者带 Q_OBJECT）。
 */

#include <stdint.h>

namespace ts
{

/* 与 sit_dbg_state_t / sit_dbg_flag_t 同值 */
enum
{
	kStateBoot = 0,
	kStateReady = 1,
	kStateRun = 2,
	kStateDegraded = 3,
	kStateSafeMode = 4,
	kStateFault = 5
};

enum
{
	kFlagConfigValid = 0x01,
	kFlagDegraded = 0x02,
	kFlagSafeMode = 0x04,
	kFlagNvmErr = 0x08,
	kFlagPreErr = 0x10,
	kFlagHookErr = 0x20,
	kFlagGoActive = 0x40
};

/* flags：CONFIG_VALID 只在加载到有效配置时置位；SAFE_MODE 与 DEGRADED 互斥
   （没加载配置就谈不上"降级运行"）；GO_ACTIVE 只在已放行时置位。 */
uint8_t statusFlags(bool rtLoaded, uint16_t unregMask, bool goActive, bool nvmOk);

/* state 优先级：SAFE_MODE > DEGRADED > RUN > READY。
   FAULT 由网络建立失败等"外部原因"直接设置，不从这里推导。 */
uint8_t statusState(bool rtLoaded, uint16_t unregMask, bool goActive);

/* ------------------------------------------------------------------
 * 持续漏命中
 * ------------------------------------------------------------------ */

class MissWatch
{
public:
	/* 阈值（仿真约定）：03 §4.7.3 建议 8 拍、可配；本程序先固定 8。
	   飞控方给出实测值前，不要把它写成"已确认"。 */
	enum { kDefaultThreshold = 8 };

	MissWatch();

	/* expectedMask = 已登记（已上断点）的程序点；未登记的点本来就不该命中，
	   算进去会每拍报"漏"，把降级判据变成噪声。 */
	void configure(uint16_t expectedMask, uint8_t threshold = kDefaultThreshold);

	/* 每拍清零命中位图；不影响 expected 与计数器。 */
	void resetCounters();

	/* 回调里调用：命中即清该点计数。 */
	void onPointHit(uint8_t ppId);

	/* 一拍结束时调用：
	     输出 missMask        —— 本拍缺的点（已在 expected 内）
	     输出 newlyDegraded   —— 本拍因连续缺失而降到"未登记"的点（只报一次）
	   被降级的点会从 expected 移除，之后不再计入 missMask。 */
	void endCycle(uint16_t &missMask, uint16_t &newlyDegraded);

	uint16_t expectedMask() const { return m_expected; }
	uint8_t missCount(uint8_t ppId) const;
	uint8_t threshold() const { return m_threshold; }

private:
	uint16_t m_expected;
	uint16_t m_hitMask;
	uint16_t m_missCnt[16];
	uint8_t m_threshold;
};

} /* namespace ts */

#endif /* TS_STATUS_H */
