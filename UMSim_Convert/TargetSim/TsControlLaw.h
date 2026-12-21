#ifndef TS_CONTROL_LAW_H
#define TS_CONTROL_LAW_H

/*
 * TsControlLaw.h —— 控制律桩与程序点时序（TS07，纯 C++，无 Qt）
 *
 * 与 03 号文 §6.5.4 的参考实现同构（极简俯仰角速率阻尼），顺序按 00 号文 §7 TS07：
 *
 *   hit(0) → 读 g_pitch_cmd → hit(1) → hit(2) → 读 g_gain_scale
 *          → 算 g_pitch_rate / g_integral / g_surface[4] → hit(3) → hit(4)
 *
 * 与 00 号文的唯一差异（已登记）：
 *   环境变量（counter/sine）在 hit(0) 之前更新（相当于传感器先刷新），
 *   这样 PP0 的注入能覆盖本拍。
 *
 * TS07-R1（2026-11-11）：原先 g_surface 写在 hit(3) 之后，导致 PP3 采到上一拍值，
 * 与 00 §7「算完 rate/integral/surface 再 hit(3)」不符；已把这段上移到 hit(3) 之前。
 *
 * 实时约束：step() 内**不分配内存**（无 new/无容器增长、无 QString）。
 * 变量表在 init() 时定死；每拍只做定长寻址读写。
 */

#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

#include "TsMemory.h"

namespace ts
{

enum VarBehavior
{
	VarConst = 0,
	VarCounter,
	VarSine,
	VarDerived
};

/* 变量表项（从 TargetSim.xml 来；用纯结构保持本文件无 Qt 依赖） */
struct SimVar
{
	std::string name;
	uint32_t addr;
	uint8_t  type;			/* sit_var_type_t */
	uint8_t  width;
	VarBehavior behavior;
	double   init;
	double   amp;
	double   period;		/* sine 周期（拍） */
	double   offset;		/* U2：正弦直流偏置（无符号型防下溢） */

	SimVar() : addr(0), type(0), width(0), behavior(VarConst), init(0), amp(0), period(100), offset(0) {}
};

/* 程序点回调：TS08/09/10 在此挂采集/写回/注入 */
typedef void (*PointHook)(void *ctx, uint8_t ppId, uint32_t cycle);

/* 周期调度：把「1 ms tick 的实际间隔」换算成「本 tick 跑几拍」。
   · 落后 ≤3 拍：按缺的拍数补齐（最多 3 拍）；
   · 落后 >3 拍：只跑 1 拍，其余计入 missed（**不补跑**，避免越积越多）。
   单独成类是为了能用 g++ 直接测，不依赖 Qt 定时器。 */
class CycleScheduler
{
public:
	CycleScheduler();

	void reset();

	/* gapUs = 本次 tick 的实际间隔；cycleMs = 控制周期。返回本 tick 应跑的拍数。 */
	uint32_t advance(uint64_t gapUs, uint32_t cycleMs);

	uint32_t missedCycles() const { return m_missed; }

private:
	uint64_t m_accumUs;
	uint32_t m_missed;
};

class ControlLaw
{
public:
	ControlLaw();

	/* 写初值、解析桩要绑定的变量、预热内存页（避免运行期首次写页分配）。
	   返回 false 时 missing 列出缺失的变量名（桩仍可降级运行）。 */
	bool init(Memory &mem, const std::vector<SimVar> &vars, std::string &missing);

	/* 复位：只把变量写回初值，不重新分配 */
	void reset(Memory &mem);

	void setPointHook(PointHook fn, void *ctx);

	/* 一拍。fireHooks=false 时照样算，但不回调（GO 未放行时调试链路不工作） */
	void step(uint32_t cycle, Memory &mem, bool fireHooks);

	uint32_t hitCount(uint8_t ppId) const;
	uint32_t stepCount() const { return m_steps; }

	const std::vector<SimVar> &vars() const { return m_vars; }

	/* U2：外部 ELF 变量三循环驱动（自增 / 正弦 / 恒定为 1）。
	   setDynamicVars 在初始化/上电/切换模式时调一次（step 内零分配）；
	   bypassPhysics=true 时跳过固有 8 变量计算，改由 dynVars 接管。 */
	static SimVar makeCyclicVar(uint32_t addr, uint8_t type, uint8_t width, uint32_t orderIdx);
	void setDynamicVars(Memory &mem, const std::vector<SimVar> &dynVars, bool bypassPhysics);
	void clearDynamicVars();
	const std::vector<SimVar> &dynamicVars() const { return m_dynVars; }
	bool bypassPhysics() const { return m_bypassPhysics; }

private:
	void updateEnv(uint32_t cycle, Memory &mem);
	void updateEnvList(uint32_t cycle, Memory &mem, const std::vector<SimVar> &list,
					   const std::vector<int> &idx);
	void resetVarList(Memory &mem, const std::vector<SimVar> &list);
	void hit(uint8_t ppId, uint32_t cycle);
	void writeVar(Memory &mem, const SimVar &v, double value);

	std::vector<SimVar> m_vars;
	std::vector<int> m_envIdx;		/* counter / sine 的下标 */
	std::vector<SimVar> m_dynVars;	/* U2：三循环动态 ELF 变量 */
	std::vector<int> m_dynEnvIdx;	/* U2：其中需每拍刷新的下标（不含 VarConst） */
	bool m_bypassPhysics;

	uint32_t m_addrCmd;
	uint32_t m_addrGain;
	uint32_t m_addrRate;
	uint32_t m_addrIntegral;
	uint32_t m_addrSurface;
	bool m_hasCmd;
	bool m_hasGain;
	bool m_hasRate;
	bool m_hasIntegral;
	bool m_hasSurface;

	PointHook m_hook;
	void *m_hookCtx;
	uint32_t m_hits[5];
	uint32_t m_steps;
};

} /* namespace ts */

#endif /* TS_CONTROL_LAW_H */
