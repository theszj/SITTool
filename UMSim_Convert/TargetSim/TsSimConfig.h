#ifndef TS_SIM_CONFIG_H
#define TS_SIM_CONFIG_H

/*
 * TsSimConfig.h —— 目标机仿真程序的工程配置（TargetSim.xml）
 *
 * 回答"这套设备怎么接"：6 个实例的 CPU 号/端口/NVM 目录、5 个程序点地址、
 * 内存里的变量表与初始值、控制周期。**不是**运行配置（NvmConfigBlock）。
 *
 * 依赖 QtCore（QString/QVector）；XML 解析在 .cpp 里用 QDomDocument（QtXml）。
 * 本头文件不 include proto_def.h：会被带 Q_OBJECT 的头包含（04 D3）。
 */

#include <QString>
#include <QStringList>
#include <QVector>
#include <stdint.h>

namespace ts
{

struct SimInstanceDef
{
	uint8_t cpuId;
	QString name;		/* FCC1CPU1 ... */
	uint16_t port;		/* 20001 ... */
	QString nvmDir;		/* 相对 app 目录，如 nvm/cpu0 */
	QString flashDir;	/* TS14：固化镜像目录，默认 flash/cpuN（与 NVM 分开存） */
	bool enable;
	/* TS13：0x08 构型的可选期望名单。为空 = 全接受（00 §7 TS13）。
	   每行一个 <ExpectedElf> 子元素；比较大小写不敏感。 */
	QStringList expectedElf;

	SimInstanceDef() : cpuId(0), port(0), enable(true) {}
};

struct SimPointDef
{
	uint8_t id;
	uint32_t addr;
	QString role;		/* inject / sample / write / observe */

	SimPointDef() : id(0), addr(0) {}
};

struct SimVarDef
{
	QString name;
	uint32_t addr;
	uint8_t type;		/* sit_var_type_t */
	uint8_t width;
	QString behavior;	/* const / counter / sine / derived */
	double init;
	double amp;
	double period;		/* sine 周期（控制周期数） */

	SimVarDef() : addr(0), type(0), width(0), init(0.0), amp(0.0), period(100.0) {}
};

struct SimTiming
{
	int cycleMs;
	int jitterUs;

	SimTiming() : cycleMs(10), jitterUs(0) {}
};

/* ------------------------------------------------------------------
 * TS19b-3：命令行开关（默认值见 §2.13.3 / §2.13.4-A）
 *
 * 解析在 main()，实例只读；不加锁，因为 set 只发生在创建实例之前。
 * ------------------------------------------------------------------ */
struct RunOptions
{
	bool     legacyEngine;		/* --legacy-engine：走旧 Ts* 链路（19e 后删除） */
	bool     debugTaskThread;	/* --debug-task-thread：调试任务独立线程（19b-3b） */
	uint32_t preDelayUs;		/* --pre-delay-us=N：pre 段后忙等，造 pre 迟到 */

	RunOptions() : legacyEngine(false), debugTaskThread(false), preDelayUs(0) {}
};

const RunOptions &runOptions();
void setRunOptions(const RunOptions &opt);

class TsSimConfig
{
public:
	TsSimConfig();

	bool load(const QString &path, QString &err);

	const QVector<SimInstanceDef> &instances() const { return m_instances; }
	const QVector<SimPointDef> &points() const { return m_points; }
	const QVector<SimVarDef> &vars() const { return m_vars; }
	const SimTiming &timing() const { return m_timing; }
	QString sourcePath() const { return m_sourcePath; }

	/* 加载并检查 6 实例 / 5 点 / 8 变量，生成人类可读报告。
	   不依赖 QApplication（QFile/QDom 在 QtCore 下可用），供 --selftest-config 用。 */
	static bool runSelfTest(const QString &path, QString &report);

private:
	QVector<SimInstanceDef> m_instances;
	QVector<SimPointDef> m_points;
	QVector<SimVarDef> m_vars;
	SimTiming m_timing;
	QString m_sourcePath;
};

} /* namespace ts */

#endif /* TS_SIM_CONFIG_H */
