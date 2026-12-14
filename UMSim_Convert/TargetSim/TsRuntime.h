#ifndef TS_RUNTIME_H
#define TS_RUNTIME_H

/*
 * TsRuntime.h —— 目标机运行态（TS06，纯 C++，无 Qt）
 *
 * 一次"上电"做的事（00 号文 §7 TS06）：
 *   1) boot.seq + 1；
 *   2) 读 A/B 两槽，各自校验，取 seq 大的有效块；
 *   3) 解析四张表（附录 A）；
 *   4) 采集条目过滤：cpuId 非本机 / 宽度非法 / 槽位越界 / 槽位冲突 → 丢弃并计数；
 *   5) 程序点登记：地址与本地点表比对，不符即拒；按 prio 降序，bpLimit 截断；
 *   6) 生成槽位→采集条目映射与组表（G=14）。
 *
 * 落盘 ≠ 生效：本类只在"上电"时被调用，0x12 下发成功不会动它。
 * 本类不碰 socket、不碰 Qt，可直接用 g++ 跑单测。
 */

#include <stdint.h>
#include <string>
#include <vector>

#include "TsNvm.h"
#include "TsRuntimeConfig.h"

namespace ts
{

/* 本机程序点表（来自 configs/TargetSim.xml；用纯结构以保持本文件无 Qt 依赖） */
struct LocalPoint
{
	uint8_t  id;
	uint32_t addr;

	LocalPoint() : id(0), addr(0) {}
	LocalPoint(uint8_t i, uint32_t a) : id(i), addr(a) {}
};

/* 单个程序点的登记结果 */
struct PointState
{
	uint8_t  ppId;
	uint32_t cfgAddr;
	uint8_t  prio;
	uint8_t  dutyMask;
	bool     enabled;
	bool     registered;
	uint8_t  fail;			/* 0 无 / 1 地址不符 / 2 本地点表没有 / 3 优先级被截断 */

	PointState() : ppId(0), cfgAddr(0), prio(0), dutyMask(0), enabled(false),
		registered(false), fail(0) {}
};

class Runtime
{
public:
	/* 槽位容量（仿真约定）：协议未给目标机槽位上限，这里取 4096 槽（16 KB）。
	   0x11 SPACE_INFO 提案将把它报给上位机；TS16 若需要可改成可配。 */
	enum { kSlotCapacity = 4096 };

	Runtime();

	/* 上电。返回 false = 无有效配置（SAFE_MODE），err 给原因；
	   即使返回 false，bootSeq 也已经 +1（上电就是上电）。 */
	bool powerOn(Nvm &nvm, uint8_t cpuId, int bpLimit,
				 const std::vector<LocalPoint> &localPoints, std::string &err);

	/* TS16：运行中改断点上限并立即重登记（不碰 boot_seq / config_seq / active 槽）。
	   未加载配置时只记值并返回 false；返回 true = 已按新上限重登记。 */
	bool setBpLimit(int limit, const std::vector<LocalPoint> &localPoints);

	void clear();

	bool loaded() const { return m_loaded; }
	uint32_t bootSeq() const { return m_bootSeq; }
	uint32_t activeSeq() const { return m_loaded ? m_cfg.seq : 0; }
	char sourceSlot() const { return m_slot; }
	const RuntimeConfig &config() const { return m_cfg; }
	const SlotPlan &plan() const { return m_plan; }

	uint16_t registeredMask() const { return m_registered; }
	uint16_t unregMask() const { return m_unreg; }
	uint8_t bpUsed() const;
	uint8_t bpLimit() const { return m_bpLimit; }
	bool degraded() const { return m_unreg != 0; }
	uint32_t addrMismatch() const { return m_addrMismatch; }
	uint32_t sampleRejected() const { return m_sampleRejected; }
	uint32_t sampleKept() const { return (uint32_t)m_cfg.samples.size(); }
	const std::vector<PointState> &points() const { return m_points; }

	/* 槽位 → 采集条目下标（-1 = 空槽）。给 TS08 组装周期回传用。 */
	const std::vector<int32_t> &slotMap() const { return m_slotMap; }
	int sampleAtSlot(uint16_t slot) const;

	/* 诊断：两槽各自的状态（"ok seq=12" / "missing" / "bad_crc" / "truncated" ...） */
	std::string slotDiag() const;

private:
	void resetState();
	void filterSamples(uint8_t cpuId);
	void registerPoints(const std::vector<LocalPoint> &localPoints);
	void buildSlotMap();

	Nvm *m_nvm;				/* 仅上电期间传入，不持有（TS07 若需重读再启用） */
	bool m_loaded;
	uint32_t m_bootSeq;
	char m_slot;			/* 'a'/'b'/0 */
	uint8_t m_cpuId;
	uint8_t m_bpLimit;

	RuntimeConfig m_cfg;
	SlotPlan m_plan;
	std::vector<PointState> m_points;
	std::vector<int32_t> m_slotMap;

	uint16_t m_registered;
	uint16_t m_unreg;
	uint32_t m_addrMismatch;
	uint32_t m_sampleRejected;

	std::string m_diagA;
	std::string m_diagB;
};

} /* namespace ts */

#endif /* TS_RUNTIME_H */
