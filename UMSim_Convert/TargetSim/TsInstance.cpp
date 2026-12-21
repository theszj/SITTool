#include "TsInstance.h"
#include "TsStructure.h"
#include "TsDiscrete.h"

#include "../../shared/proto/proto_def.h"

/* TS19b-3：核心与平台桥。相对路径 include，工程里不加依赖也能编；
   vcxproj 仍会加 ProjectReference，保证先编核心静态库。 */
#include "../../shared/sitdbg/include/sitdbg.h"
#include "../../shared/sitdbg/platform/platform.h"

#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QThread>
#include <QTimer>
#include <QUdpSocket>
#include <QVariant>

#include <string.h>

namespace ts
{

namespace
{

/* 组播组地址：与上位机网络配置同值（见 TsInstance.h 的说明） */
const char *const kDefaultGroup = "225.0.1.7";

const int kTickIntervalMs = 1;		/* 周期驱动基频；TS07 起用它推进 10 ms 控制周期 */
const int kStatusPeriodMs = 1000;	/* 0x14 mode=1 的周期上报间隔；TS12 再精化 */

/* 硬件断点上限（TS19 §2.13.3）：实机 5 通道（PP0~PP4），默认 8 → 5；
   TS16 的故障面板仍允许 0~16 演练，核心只认实际有效通道数。 */
const int kDefaultBpLimit = 5;

/* 应答缓冲：26 B 固定开销 + 负载；文本应答 11 B、状态帧 29 B。
   TS13 起 0x08 构型应答要回显 ELF 名单（6 台 × 十几字符），64 B 会装不下，
   直接组帧失败（表现为 txDrop+1、上位机等超时），故放宽到 512 B。 */
const size_t kReplyBufLen = 512;

/* 两位大写十六进制（只用于日志，不做协议） */
QString hexByte(uint16_t v)
{
	return QString::fromLatin1("%1").arg((int)v, 2, 16, QLatin1Char('0')).toUpper();
}

/* U2：变量驱动模式展示名称 */
QString cyclicDriverName(VarBehavior b)
{
	switch (b)
	{
	case VarCounter: return QString::fromLocal8Bit("自增");
	case VarSine:    return QString::fromLocal8Bit("正弦");
	case VarConst:   return QString::fromLocal8Bit("恒定为1");
	default:         return QString::fromLocal8Bit("物理模型");
	}
}

/* 名字列表 → "a.elf,b.elf"（只用于日志） */
std::string joinNames(const std::vector<std::string> &names)
{
	std::string s;
	for (size_t i = 0; i < names.size(); ++i)
	{
		if (i != 0)
		{
			s += ",";
		}
		s += names[i];
	}
	return s;
}

/* TS19b-3b：调试任务线程。核心是纯 C，不认识 Qt，这里只负责把
   sitdbg_task_main（init + while(!stop_req) poll）放进一条线程。
   **不带 Q_OBJECT**：没有信号槽需求，因此不必进 vcxproj 的 moc 列表，
   也就不需要动工程文件。 */
class CoreTaskThread : public QThread
{
public:
	explicit CoreTaskThread(::sitdbg_ctx *ctx) : m_ctx(ctx) {}

protected:
	void run() { ::sitdbg_task_main(m_ctx); }

private:
	::sitdbg_ctx *m_ctx;
};

} /* namespace */

/* ------------------------------------------------------------------
 * 快照
 * ------------------------------------------------------------------ */

VarValueSnap::VarValueSnap()
	: valid(false)
	, type(0)
	, width(0)
	, ageMs(0xFFFFFFFFu)
{
	memset(raw, 0, sizeof(raw));
}

VarWatchRow::VarWatchRow()
	: addr(0u)
	, type(0u)
	, width(0u)
	, isDynamic(false)
{
}

InstanceSnapshot::InstanceSnapshot()
{
	memset(this, 0, sizeof(*this));
	lastRxAgeMs = 0xFFFFFFFFu;	/* 从未收包 */
	bpUsed = SIT_DBG_BP_NA;		/* 断点登记在 TS06 */
	bpLimit = SIT_DBG_BP_NA;
}

/* ------------------------------------------------------------------
 * 构造 / 析构
 *
 * 注意：本类**不能有 parent**（Qt 禁止 moveToThread 带 parent 的对象），
 * 因此构造参数里没有 parent；生命周期由持有者显式 delete（见 UMSim_Convert）。
 * ------------------------------------------------------------------ */

TsInstance::TsInstance(const SimInstanceDef &def, const QString &group,
					   const std::vector<LocalPoint> &localPoints,
					   const std::vector<SimVar> &vars, int cycleMs)
	: QObject(0)
	, m_def(def)
	, m_group(group.isEmpty() ? defaultMulticastGroup() : group)
	, m_groupAddr(m_group)
	, m_thread(new QThread())
	, m_socket(NULL)
	, m_tickTimer(NULL)
	, m_statusTimer(NULL)
	, m_lastRxAtMs(-1)
	, m_hasRx(false)
	, m_localPoints(localPoints)
	, m_bpLimit(kDefaultBpLimit)
	, m_vars(vars)
	, m_cycleMs(cycleMs > 0 ? cycleMs : 10)
	, m_autoGoCycle(0)
	, m_lastLogUnmapped(0)
	, m_lastLogSlotErr(0)
	, m_lastLogBadWidth(0)
	, m_lastLogCrossGroup(0)
	, m_sampleLogCount(0)
	, m_lastLogWriteErr(0)
	, m_writeLogCount(0)
	, m_lastLogWaveErr(0)
	, m_waveLogCount(0)
	, m_statusDirty(false)
	, m_lastLogUnregMask(0)
	, m_lastLogState(0)
	, m_parseErrLogCount(0)
	, m_wrongCpuLogCount(0)
	, m_unknownLogCount(0)
	, m_txDropLogCount(0)
	, m_appliedBpLimit(kDefaultBpLimit)
	, m_stopTxSec(0)
	, m_stopTxStartMs(-1)
	, m_stopTxActive(false)
	, m_faultRng(0x9E3779B9u ^ (uint32_t)def.cpuId)
	, m_faultDropLogCount(0)
	, m_faultAckLogCount(0)
	, m_faultMissLogCount(0)
	, m_faultMissCount(0)
	, m_varWatchCount((int)vars.size() < (int)kMaxWatchVars
					  ? (int)vars.size() : (int)kMaxWatchVars)
	, m_forceAllCyclic(false)
	, m_packetLog(true)
	, m_packetDetail(false)
	, m_paused(false)
	, m_allowCfgInRun(false)
	, m_uiShowHeartbeat(false)
	, m_diGse(true)
	, m_loggedFirstHit(false)
	, m_loggedFirstWrite(false)
	, m_loggedFirstWave(false)
{
	memset(m_hitCounts, 0, sizeof(m_hitCounts));
	for (int i = 0; i < (int)kMaxWatchVars; ++i)
	{
		m_varChangedAt[i] = -1;
	}
	for (int i = 0; i < m_varWatchCount; ++i)
	{
		const SimVar &sv = m_vars[(size_t)i];
		WatchMeta wm;
		wm.name = QString::fromStdString(sv.name);
		wm.driver = QString::fromLocal8Bit("物理模型");
		wm.addr = sv.addr;
		wm.type = sv.type;
		wm.width = sv.width;
		wm.isDynamic = false;
		m_watchMeta.push_back(wm);
	}
	m_snap.varSchemaVersion = 1u;
	m_snap.cpuId = m_def.cpuId;
	m_snap.port = m_def.port;
	m_snap.state = SIT_DBG_STATE_BOOT;
	m_snap.goState = SIT_DBG_GO_NONE;
	m_snap.runEnabled = true;	/* 上电即具备运行条件；0x02/0x04 清（TS15 细化） */
	m_snap.cfgReady = false;
	m_snap.rtLoaded = false;
	m_snap.cfgSlot = 0;
	m_snap.bpUsed = 0;
	m_snap.bpLimit = (uint8_t)m_bpLimit;

	/* TS15：DI 初始电平与 DiscreteBank 一致（GSE/WR_EN 高），
	   避免面板还没推第一帧时快照显示"写使能无效" */
	m_snap.diGse = true;
	m_snap.diFlashWrEn = true;
	m_snap.diLastAction = (uint8_t)DiActionNone;

	m_cfgRx.setCpuId(m_def.cpuId);

	/* TS19e：固定走核心引擎（--legacy-engine 已移除）。
	   核心上下文放在堆上（每次上电 memset，见 corePowerOn）。 */
	m_coreMode = true;
	m_core = new ::sitdbg_ctx();
	m_coreNvmOpen = false;
	m_coreLogCount = 0;
	m_coreDiagCount = 0;
	m_coreDiagTimer.start();

	/* TS19e：按 §2.9 / §2.13.4 裁定默认开启独立调试线程；--same-thread 可退回同线程。 */
	m_coreThreaded = runOptions().debugTaskThread;
	m_coreThread = NULL;
	m_coreRxHead.store(0u);
	m_coreRxTail.store(0u);
	m_coreRxDrop.store(0u);
	m_coreTxHead.store(0u);
	m_coreTxTail.store(0u);
	m_coreTxDrop.store(0u);
	m_coreRxLogCount = 0u;
	m_coreCfgSeq = 0u;
	m_coreCfgSamples = 0u;
	m_coreCfgSampleRej = 0u;
	m_coreCfgGroups = 0u;

	m_uptime.start();

	m_thread->setObjectName(QString::fromLatin1("TsInstance%1").arg((int)m_def.cpuId));
	moveToThread(m_thread);		/* 之后本对象的槽都在实例线程执行 */
	connect(m_thread, &QThread::started, this, &TsInstance::onThreadStarted);
}

TsInstance::~TsInstance()
{
	stop();
	/* TS19b-3b：stop() 在实例线程未运行时提前返回，这里兜底 join。
	   顺序不可换：先让调试线程退出，再拆桥、再 delete ctx —— 线程还在
	   poll 时清零或释放 ctx，等于在别人脚下抽地板。 */
	coreTaskStop();
	if (m_coreThread != NULL)
	{
		/* 6 s 仍未退出（只可能卡在宿主回调里）：此刻 unbind / delete 会把
		   线程脚下的平台槽与 ctx 一并抽走。宁可整体泄漏，也不制造 UB。 */
		return;
	}
	if (m_core != NULL)
	{
		plat_pc_unbind(this);
		delete m_core;
		m_core = NULL;
	}
	delete m_thread;		/* 线程已退出；m_thread 不挂在 this 名下（见构造函数注释） */
	m_thread = NULL;
}

QString TsInstance::defaultMulticastGroup()
{
	return QString::fromLatin1(kDefaultGroup);
}

InstanceSnapshot TsInstance::snapshot() const
{
	QMutexLocker lock(&m_mutex);
	InstanceSnapshot s = m_snap;
	if (m_hasRx && m_lastRxAtMs >= 0)
	{
		const qint64 age = m_uptime.elapsed() - m_lastRxAtMs;
		s.lastRxAgeMs = (uint32_t)qBound<qint64>(0, age, 0xFFFFFFFE);
	}
	s.threadRunning = m_thread->isRunning();
	return s;
}

bool TsInstance::isRunning() const
{
	return m_thread->isRunning();
}

/* ------------------------------------------------------------------
 * 启停
 * ------------------------------------------------------------------ */

void TsInstance::start()
{
	if (m_thread->isRunning())
	{
		return;
	}
	logText(QString::fromLocal8Bit("启动：端口 %1，组播组 %2")
			.arg((int)m_def.port).arg(m_group));
	m_thread->start();
}

void TsInstance::stop()
{
	if (!m_thread->isRunning())
	{
		return;
	}

	if (QThread::currentThread() == m_thread)
	{
		/* 在实例线程内部调用：直接收尾，避免 BlockingQueuedConnection 自锁 */
		onThreadStopped();
		m_thread->quit();
		return;
	}

	QMetaObject::invokeMethod(this, "onThreadStopped", Qt::BlockingQueuedConnection);
	m_thread->quit();
	if (!m_thread->wait(3000))
	{
		/* 不 terminate：强杀可能留下已持有的锁。周期路径极短，正常不会走到这里 */
		logText(QString::fromLocal8Bit("停止超时：实例线程 3 s 内未退出（请检查日志）"));
		return;
	}
	logText(QString::fromLocal8Bit("已停止"));
}

/* ------------------------------------------------------------------
 * 清 NVM（界面按钮）：投递到实例线程，避免与 0x12 落盘并发
 * ------------------------------------------------------------------ */

void TsInstance::clearNvm()
{
	if (!m_thread->isRunning())
	{
		logText(QString::fromLocal8Bit("实例未启动，无法清 NVM"));
		return;
	}
	QMetaObject::invokeMethod(this, "doClearNvm", Qt::QueuedConnection);
}

void TsInstance::doClearNvm()
{
	/* TS19g-1（P0-4）：按当前引擎清对应目录，不跨目录清（TS19 §2.13.2）。 */
	if (m_coreMode)
	{
		const QString coreDir = m_def.nvmDir + QStringLiteral("_core");
		const bool restart = m_coreThreaded && (m_coreThread != NULL);
		std::string err;

		if (restart)
		{
			/* 独立线程可能正处理 0x12 落盘：先短停再清文件，防并发文件 I/O */
			coreTaskStop();
			if (m_coreThread != NULL)
			{
				logText(QString::fromLocal8Bit("清核心 NVM 中止：调试任务线程未退出"));
				return;
			}
		}

		if (!m_coreNvmOpen && !coreNvmOpen(err))
		{
			if (restart)
			{
				coreTaskStart();
			}
			logText(QString::fromLocal8Bit("清核心 NVM 失败：%1")
					.arg(QString::fromLocal8Bit(err.c_str())));
			return;
		}

		const Result r = m_coreNvm.clearAll(err);
		/* 清理核心诊断痕迹；保留 core_migrated.flag，防止下次上电又从旧目录把配置拷回来 */
		QFile::remove(QDir(coreDir).filePath(QStringLiteral("core_active.txt")));

		if (restart)
		{
			coreTaskStart();
		}

		if (r != Ok)
		{
			logText(QString::fromLocal8Bit("清核心 NVM 失败：%1")
					.arg(QString::fromLocal8Bit(err.c_str())));
			return;
		}
		logText(QString::fromLocal8Bit("核心 NVM 已清空（%1：nvm_a.bin / nvm_b.bin / core_active.txt）；当前运行态不变")
				.arg(QDir::toNativeSeparators(coreDir)));
		return;
	}

	std::string err;
	if (!m_cfgRx.clearNvm(err))
	{
		logText(QString::fromLocal8Bit("清 NVM 失败：%1")
				.arg(QString::fromLocal8Bit(err.c_str())));
		return;
	}
	refreshCfgSnapshot();
	logText(QString::fromLocal8Bit("NVM 已清空（nvm_a.bin / nvm_b.bin / active.txt）；当前运行态不变"));
}

/* ------------------------------------------------------------------
 * 上电 / 运行态（TS06）
 * ------------------------------------------------------------------ */

void TsInstance::powerOn()
{
	if (!m_thread->isRunning())
	{
		logText(QString::fromLocal8Bit("实例未启动，无法上电"));
		return;
	}
	QMetaObject::invokeMethod(this, "doPowerOn", Qt::QueuedConnection);
}

void TsInstance::doPowerOn()
{
	/* TS19b-3：核心模式由核心自己读 NVM、登记断点、算首拍，
	   旧 Ts* 运行态完全不参与（两条链互斥，避免双写）。 */
	if (m_coreMode)
	{
		corePowerOn();
		return;
	}

	std::string err;
	const bool ok = m_rt.powerOn(m_cfgRx.nvm(), m_def.cpuId, m_bpLimit,
								 m_localPoints, err);

	if (!ok)
	{
		/* 上电失败：GO 一律撤回，避免状态帧出现 SAFE_MODE 却带 GO_ACTIVE 的矛盾 */
		QMutexLocker lock(&m_mutex);
		m_snap.goActive = false;
		m_snap.goState = SIT_DBG_GO_NONE;
	}

	publishRuntime();

	/* 上电 = RAM 复位：内存清空、变量写回初值、周期计数归零（TS07）
	   + 采集槽位清零并按新运行配置装配（TS08）
	   + 写回状态机复位（TS09）
	   + 波形注入状态装配（TS10） */
	initControlLaw();
	initSampler();
	initWriteback();
	initWave();
	initTx();

	/* 漏命中监测只对"已登记"的点计漏：未登记的点本来就不该命中，
	   算进去会每拍报漏，把降级判据变成噪声（03 §4.7.3） */
	m_miss.configure(m_rt.registeredMask());
	m_statusDirty = true;

	if (!ok)
	{
		logText(QString::fromLocal8Bit("上电：未加载到有效配置（%1）—— 进 SAFE_MODE，只发状态帧")
				.arg(QString::fromLocal8Bit(err.c_str())));
		return;
	}

	const RuntimeConfig &cfg = m_rt.config();
	logText(QString::fromLocal8Bit("上电：boot=%1，配置 seq=%2（槽 %3），槽位 %4 / 组 %5，采集 %6 条")
			.arg(m_rt.bootSeq())
			.arg(m_rt.activeSeq())
			.arg(QString(QChar(m_rt.sourceSlot())))
			.arg((int)m_rt.plan().maxEnd)
			.arg((int)m_rt.plan().groupCount)
			.arg((int)cfg.samples.size()));

	logText(QString::fromLocal8Bit("断点登记 %1/%2，unregMask=0x%3")
			.arg((int)m_rt.bpUsed())
			.arg((int)m_rt.bpLimit())
			.arg((int)m_rt.unregMask(), 4, 16, QLatin1Char('0')));

	if (m_rt.addrMismatch() != 0 || m_rt.sampleRejected() != 0)
	{
		logText(QString::fromLocal8Bit("  地址不符 %1 点、丢弃采集 %2 条（cpuId/宽度/容量/槽位冲突）")
				.arg(m_rt.addrMismatch())
				.arg(m_rt.sampleRejected()));
	}

	/* GO：auto 且 autoGoCycle=0 → 立即放行；manual 等 0x01；auto 且 >0 等第 N 拍（TS07） */
	{
		const bool autoMode = (cfg.goMode == 0);
		const bool immediate = autoMode && (cfg.autoGoCycle == 0);

		m_autoGoCycle = cfg.autoGoCycle;

		QMutexLocker lock(&m_mutex);
		m_snap.goState = autoMode ? (uint8_t)SIT_DBG_GO_AUTO : (uint8_t)SIT_DBG_GO_MANUAL;
		m_snap.goActive = immediate;
		refreshStateLocked();
	}

	if (cfg.goMode != 0)
	{
		logText(QString::fromLocal8Bit("GO：manual（等 0x01 放行）"));
	}
	else if (cfg.autoGoCycle == 0)
	{
		logText(QString::fromLocal8Bit("GO：auto，autoGoCycle=0 → 本次上电已放行"));
	}
	else
	{
		logText(QString::fromLocal8Bit("GO：auto，等第 %1 拍放行（周期由 TS07 接入）")
				.arg(cfg.autoGoCycle));
	}
}

/* ------------------------------------------------------------------
 * TS19b-3：核心模式（真实调试任务 + 钩子回调）
 *
 * 上电顺序（与方案 §2.5 七步一致，宿主只负责备料）：
 *   ① 内存/桩变量复位 → ② 打开 <nvmDir>_core → ③ 绑定桥 →
 *   ④ sitdbg_early_init（读 NVM/登记/pre(1)/最后使能）→ ⑤ 发布快照
 * 周期顺序：桩 step(fireHooks=true) → sitdbg_task_poll（post/pre/开闸）。
 * ------------------------------------------------------------------ */

plat_pc_host_t TsInstance::makeCoreHostOps()
{
	plat_pc_host_t o;

	memset(&o, 0, sizeof(o));
	o.mem_read = &TsInstance::coreMemRead;
	o.mem_write = &TsInstance::coreMemWrite;
	o.mem_premap = &TsInstance::corePremap;
	o.nvm_read = &TsInstance::coreNvmRead;
	o.nvm_erase = &TsInstance::coreNvmErase;
	o.nvm_write = &TsInstance::coreNvmWrite;
	o.nvm_commit = &TsInstance::coreNvmCommit;
	o.nvm_boot_seq = &TsInstance::coreNvmBootSeq;
	o.udp_send = &TsInstance::coreUdpSend;
	o.udp_recv = &TsInstance::coreUdpRecv;
	o.log = &TsInstance::coreLogText;
	o.fault_latch = &TsInstance::coreFaultLatch;
	o.test_pre_delay = &TsInstance::corePreDelay;
	o.di_gse = &TsInstance::coreDiGse;
	return o;
}

bool TsInstance::coreNvmOpen(std::string &err)
{
	const QString dir = m_def.nvmDir + QStringLiteral("_core");
	QDir().mkpath(dir);

	/* 一次性迁移：仅在首次建立 <nvmDir>_core 且未写 core_migrated.flag 时执行。
	   核心能直接读「无头槽」（sitdbg_nvm.h:11，gen=0 按 seq 择优），升级后不必重下；
	   带独立标记文件后，用户执行「清 NVM」再上电不会把旧目录配置重新复活（TS19g-1 P0-4）。 */
	const QString flagPath = QDir(dir).filePath(QStringLiteral("core_migrated.flag"));
	const QString coreA = QDir(dir).filePath(QStringLiteral("nvm_a.bin"));
	const QString coreB = QDir(dir).filePath(QStringLiteral("nvm_b.bin"));
	if (!QFile::exists(flagPath))
	{
		if (!QFile::exists(coreA) && !QFile::exists(coreB))
		{
			const QString oldA = QDir(m_def.nvmDir).filePath(QStringLiteral("nvm_a.bin"));
			const QString oldB = QDir(m_def.nvmDir).filePath(QStringLiteral("nvm_b.bin"));
			bool copied = false;
			if (QFile::exists(oldA))
			{
				copied = QFile::copy(oldA, coreA) || copied;
			}
			if (QFile::exists(oldB))
			{
				copied = QFile::copy(oldB, coreB) || copied;
			}
			if (copied)
			{
				logText(QString::fromLocal8Bit("核心 NVM：已从旧目录一次性复制 %1 → %2")
						.arg(QDir::toNativeSeparators(m_def.nvmDir))
						.arg(QDir::toNativeSeparators(dir)));
			}
		}
		QFile mf(flagPath);
		if (mf.open(QIODevice::WriteOnly | QIODevice::Truncate))
		{
			mf.write("migrated=1\n");
			mf.close();
		}
	}

	m_coreNvmOpen = (m_coreNvm.open(dir.toLocal8Bit().constData(), err) == Ok);
	return m_coreNvmOpen;
}

void TsInstance::corePowerOn()
{
	static const plat_pc_host_t ops = makeCoreHostOps();
	sitdbg_init_cfg_t ic;
	sitdbg_snapshot_t sn;
	std::string err;
	bool nvmOk = false;
	int rc = 0;
	size_t n = 0;
	size_t i = 0;

	if (m_core == NULL)
	{
		m_core = new ::sitdbg_ctx();
	}

	/* TS19b-3b：调试任务线程正在 poll 这块 ctx（self_cycle / frag_rx / txbuf
	   全是它的私有状态），清零前必须先 request_stop + join。 */
	coreTaskStop();
	if (m_coreThread != NULL)
	{
		/* join 超时：线程还在跑，此时 memset 就是 UB。宁可不做这次上电，
		   也不能把两边的状态搅在一起（日志里已说明原因）。 */
		return;
	}

	memset(m_core, 0, sizeof(*m_core));		/* 上电 = RAM 复位 */

	/* 停机期间积下的帧一律作废：上电是新的会话，旧 0x12 分片或旧 0x13
	   回执再发出去只会让上位机的状态机对不上号。此刻线程已 join，安全。 */
	m_coreRxHead.store(0u);
	m_coreRxTail.store(0u);
	m_coreTxHead.store(0u);
	m_coreTxTail.store(0u);

	/* 先复位内存与桩变量：early_init 要按配置预映射，预映射必须落在
	   复位之后，否则 ControlLaw::init 会把页清掉（钩子路径又回到分配）。 */
	initControlLaw();

	/* 旧 Ts* 对象（Sampler/WriteBack/Wave/TxStream）在核心模式下不被驱动，
	   也不初始化 —— 它们读的是 m_rt，而核心模式根本不加载 m_rt。 */

	nvmOk = coreNvmOpen(err);
	{
		QMutexLocker lock(&m_mutex);
		m_snap.powered = true;
		m_snap.cfgReady = nvmOk;
		m_snap.cycleCounter = 0;
		m_snap.cyclesRun = 0;
		/* 上电 = 重新具备运行条件：核心模式下 0x01 归核心，宿主再也收不到
		   doGoInternal，若这里不恢复，停止过一次之后律就永远不跑了。 */
		m_snap.runEnabled = true;
		m_hitCounts[0] = 0;
		m_hitCounts[1] = 0;
		m_hitCounts[2] = 0;
		m_hitCounts[3] = 0;
		m_hitCounts[4] = 0;
		for (int k = 0; k < 5; ++k)
		{
			m_snap.hitCount[k] = 0;
		}
	}
	if (!nvmOk)
	{
		logText(QString::fromLocal8Bit("核心 NVM 目录不可用：%1 —— 0x12 将回 NVM_WRITE")
				.arg(QString::fromLocal8Bit(err.c_str())));
	}

	memset(&ic, 0, sizeof(ic));
	ic.plat_user = this;
	ic.cpu_id = m_def.cpuId;
	ic.allow_cfg_in_run = m_allowCfgInRun.load() ? 1u : 0u;
	m_loggedFirstHit = false;
	m_loggedFirstWrite = false;
	m_loggedFirstWave = false;
	/* 真机只有 5 个断点通道；故障面板允许 0..16（演练），核心只认真实通道数。
	   >5 时按 5 报，避免状态帧出现 "4/8" 这种上机不存在的口径。 */
	{
		int bpEff = m_bpLimit;
		if (bpEff > 5)
		{
			bpEff = 5;
		}
		ic.bp_limit = (uint8_t)bpEff;
	}
	ic.cycle_us = (uint32_t)(m_cycleMs > 0 ? m_cycleMs : 10) * 1000u;
	ic.spin_ms = 1u;
	ic.wait_budget_ms = (uint16_t)(2 * (m_cycleMs > 0 ? m_cycleMs : 10));
	n = m_localPoints.size() < (size_t)SIT_PP_MAX
		? m_localPoints.size() : (size_t)SIT_PP_MAX;
	ic.local_point_cnt = (uint8_t)n;
	for (i = 0; i < n; ++i)
	{
		ic.local_points[i].pp_id = m_localPoints[i].id;
		ic.local_points[i].addr = m_localPoints[i].addr;
	}

	if (plat_pc_bind(this, &ops) != 0)
	{
		coreDiag(QString::fromLocal8Bit("boot: bind FAILED (slot table full) -> legacy"));
		m_coreMode = false;
		m_coreThreaded = false;		/* 槽表满：退回旧链路，不留半套线程配置 */
		return;
	}
	/* 同步硬件通道上限到平台槽，避免首次上电/重绑后与 ic.bp_limit 脱节 */
	(void)plat_pc_set_dbgreg_count_ex(this, ic.bp_limit);

	coreDiag(QString::fromLocal8Bit("boot: engine=core cpu=%1 bp=%2 nvmOpen=%3")
			 .arg((int)ic.cpu_id)
			 .arg((int)ic.bp_limit)
			 .arg(m_coreNvmOpen ? 1 : 0));

	rc = sitdbg_early_init(m_core, &ic);
	coreDiag(QString::fromLocal8Bit("boot: early_init rc=%1 state=%2 loaded=%3 reg=0x%4")
			 .arg(rc)
			 .arg((int)m_core->diag.state)
			 .arg((int)m_core->cfg.loaded)
			 .arg((uint32_t)m_core->disp.registered_mask, 4, 16, QLatin1Char('0')));

	/* 本次上电的配置画像（只在这里读一次：0x12 提交时核心会临时改写 ctx->cfg，
	   实例线程此刻去读会读到半截，所以缓存成宿主成员，summary 行引用缓存）。 */
	m_coreCfgSeq = m_core->cfg.seq;
	m_coreCfgSamples = m_core->cfg.sample_cnt;
	m_coreCfgSampleRej = m_core->cfg.sample_rejected;
	m_coreCfgGroups = m_core->disp.group_cnt;
	const uint32_t bootSlots = (uint32_t)m_core->disp.max_end;
	const uint32_t bootSeq = m_core->diag.boot_seq;
	const uint8_t bootPick = m_core->diag.nvm_pick;
	const uint32_t bootWrites = (uint32_t)m_core->cfg.write_cnt;
	const uint32_t bootWaves = (uint32_t)m_core->cfg.wave_cnt;
	coreDiag(QString::fromLocal8Bit(
				 "boot: cfg seq=%1 smp=%2 rej=%3 grp=%4 writes=%5 waves=%6")
			 .arg(m_coreCfgSeq)
			 .arg((int)m_coreCfgSamples)
			 .arg((int)m_coreCfgSampleRej)
			 .arg((int)m_coreCfgGroups)
			 .arg((int)bootWrites)
			 .arg((int)bootWaves));

	/* TS19g-2（P1-3）：上电静态画像在起独立线程前一次性写入快照，供 UI 卡片与提示展示 */
	{
		QMutexLocker lock(&m_mutex);
		m_snap.bootSeq = bootSeq;
		m_snap.activeSeq = m_coreCfgSeq;
		m_snap.cfgSlot = (bootPick == 1u) ? 'a' : ((bootPick == 2u) ? 'b' : 0);
		m_snap.rtGroups = (uint8_t)(m_coreCfgGroups > 255u ? 255u : m_coreCfgGroups);
		m_snap.rtSlots = bootSlots;
		m_snap.sampleEntries = (uint32_t)m_coreCfgSamples;
		m_snap.sampleRejected = (uint32_t)m_coreCfgSampleRej;
		m_snap.writeEntries = bootWrites;
		m_snap.waveEntries = bootWaves;
		m_snap.txDataFrames = 0u;
		m_snap.txIncompleteFrames = 0u;
		m_snap.txPktSeq = 0u;
	}

	/* 0 条采集 = 没有组表 = 不发任何数据帧，上位机看到的是"在线但没数"。
	   这属于"不静默丢数据"里的静默，必须在启动时就喊出来，而不是等现场猜。 */
	if (m_core->cfg.loaded != 0u && m_coreCfgSamples == 0u)
	{
		logText(QString::fromLocal8Bit(
					 "核心：本机配置里 0 条采集（被 cpuId 过滤 %1 条）→ 不会产生任何回传数据帧；"
					 "检查下发的是不是本机的配置")
				 .arg((int)m_coreCfgSampleRej));
	}

	memset(&sn, 0, sizeof(sn));
	if (rc == SITDBG_OK && m_core->cfg.loaded != 0u)
	{
		syncDynamicVarsFromCore(true);
	}
	else
	{
		syncDynamicVarsFromCore(false);
	}
	if (sitdbg_get_snapshot(m_core, &sn) == SITDBG_OK)
	{
		corePublish();
	}

	/* TS19b-3b：early_init 的七步（读 NVM/登记/pre(1)/使能）都在**本线程**跑完，
	   之后才把 poll 交给独立线程 —— 一条线程只能有一个 poll 者。
	   SAFE_MODE 也要起：0x14 请求同样要靠 poll 里的 udp_pump 才能应答。 */
	coreTaskStart();

	logText(QString::fromLocal8Bit("核心：%1（引擎 core，%2）")
			.arg(QString::fromLatin1(sitdbg_build_tag()))
			.arg(m_coreNvmOpen
				 ? QDir::toNativeSeparators(m_def.nvmDir + QStringLiteral("_core"))
				 : QString::fromLocal8Bit("NVM 不可用")));

	if (rc == SITDBG_E_NOCFG)
	{
		if (!m_diGse.load())
		{
			logText(QString::fromLocal8Bit(
						"[上电] GSE=低（硬件总门旁路）→ 正常飞控态 SAFE_MODE（跳过 NVM 与断点登记，不注入）"));
		}
		else
		{
			logText(QString::fromLocal8Bit(
						"核心：无有效配置 → SAFE_MODE（不登记断点、不注入、只发 0x14）"));
		}
		return;
	}
	if (rc != SITDBG_OK)
	{
		logText(QString::fromLocal8Bit("核心：early_init 失败（%1）→ SAFE_MODE").arg(rc));
		return;
	}
	if (m_core->cfg.loaded == 0u)
	{
		logText(QString::fromLocal8Bit(
					"[上电] 主动空配置（seq=%1）→ 已恢复正常态 SAFE_MODE（0 断点、0 回传，随时可下发新配置）")
				.arg(m_coreCfgSeq));
		return;
	}

	/* TS19g-2（P1-2）：修正启动日志字段 —— 输出真实已登记点数、槽位数、组数 */
	{
		uint16_t m = sn.registered_mask;
		uint8_t regPts = 0u;
		while (m != 0u)
		{
			regPts = (uint8_t)(regPts + (uint8_t)(m & 1u));
			m = (uint16_t)(m >> 1);
		}
		logText(QString::fromLocal8Bit(
					"[上电] boot=%1，seq=%2，断点 %3/%4（mask=0x%5），采集 %6 / 写回 %7 / 波形 %8；GO=%9")
				.arg(bootSeq)
				.arg(m_coreCfgSeq)
				.arg((int)regPts)
				.arg((int)m_core->diag.bp_limit_eff)
				.arg((uint32_t)sn.registered_mask, 4, 16, QLatin1Char('0'))
				.arg((int)m_coreCfgSamples)
				.arg((int)bootWrites)
				.arg((int)bootWaves)
				.arg(sn.go_released ? QString::fromLocal8Bit("已放行")
									: QString::fromLocal8Bit("等待放行")));
	}
}

void TsInstance::coreCycle()
{
	uint32_t cycle = 0;
	qint64 dtUs = 0;
	uint32_t dt = 0;

	{
		QMutexLocker lock(&m_mutex);
		cycle = m_snap.cycleCounter;
	}

	/* fireHooks 恒为 true：GO 闸在核心里（未放行只推计数、不动变量）。
	   这正是方案里「GO 前不回调」那条 P0 的修法。 */
	m_law.step(cycle, m_mem, true);

	/* 非阻塞一步：udp_pump → 状态周期 → check_beat → post(k) → pre(k+1) → 开闸。
	   TS19b-3b：独立线程模式下 poll 归调试任务线程（一条线程只能有一个 poll 者），
	   本线程只推控制律 —— 钩子回调仍然在**本线程**执行，这正是要验证的形态。 */
	if (!m_coreThreaded)
	{
		(void)sitdbg_task_poll(m_core);
	}

	dtUs = m_cycleTimer.restart() / 1000;
	dt = (dtUs > 0 && dtUs < 0xFFFFFFFFLL) ? (uint32_t)dtUs : 0u;

	{
		QMutexLocker lock(&m_mutex);
		m_snap.cycleCounter = cycle + 1u;
		m_snap.cyclesRun = m_snap.cycleCounter;
		m_snap.faultMissSuppressed = m_faultMissCount;
		if (dt > 0u)
		{
			m_snap.cycleLastUs = dt;
			if (m_snap.cycleMinUs == 0u || dt < m_snap.cycleMinUs)
			{
				m_snap.cycleMinUs = dt;
			}
			if (dt > m_snap.cycleMaxUs)
			{
				m_snap.cycleMaxUs = dt;
			}
		}
		updateVarSnap();
	}
}

void TsInstance::corePublish()
{
	sitdbg_snapshot_t sn;
	uint16_t mask = 0;
	uint8_t bp = 0;
	int i = 0;

	if (m_core == NULL)
	{
		return;
	}
	memset(&sn, 0, sizeof(sn));
	if (sitdbg_get_snapshot(m_core, &sn) != SITDBG_OK)
	{
		return;
	}

	const uint32_t hookViol = plat_pc_hook_violations_ex(this);
	bool logHit = false;
	bool logWrite = false;
	bool logWave = false;

	{
		QMutexLocker lock(&m_mutex);
		for (i = 0; i < 5; ++i)
		{
			m_snap.hitCount[i] = sn.hook_calls[i];
			m_hitCounts[i] = sn.hook_calls[i];
		}
		mask = sn.registered_mask;
		while (mask != 0u)
		{
			bp = (uint8_t)(bp + (uint8_t)(mask & 1u));
			mask = (uint16_t)(mask >> 1);
		}
		m_snap.bpUsed = bp;
		m_snap.bpLimit = m_core->diag.bp_limit_eff;
		m_snap.rtLoaded = (sn.config_loaded != 0u);
		m_snap.goActive = (sn.go_released != 0u);
		m_snap.registeredMask = sn.registered_mask;
		m_snap.unregMask = sn.unreg_mask;
		{
			uint16_t missBits = 0u;
			for (i = 0; i < 5; ++i)
			{
				if (m_core->task.miss_cnt[i] > 0u)
				{
					missBits = (uint16_t)(missBits | (uint16_t)(1u << i));
				}
			}
			m_snap.missMask = missBits;
		}
		m_snap.addrMismatch = sn.addr_mismatch;
		m_snap.sampleRuns = sn.act_sample;
		m_snap.sampleUnmapped = m_core->diag.sample_unmapped;
		m_snap.writeWrites = sn.act_write;
		m_snap.writeUnmapped = m_core->diag.write_unmapped;
		m_snap.waveApplied = sn.act_inject;
		m_snap.waveUnmapped = m_core->diag.wave_unmapped;
		m_snap.txIncompleteFrames = m_core->diag.incomplete;
		m_snap.txPktSeq = m_core->task.pkt_seq;
		m_snap.statusPeriodic = (m_core->task.status_mode != 0u);
		m_snap.corePreErr = sn.pre_err;
		m_snap.coreHookErr = sn.hook_err;
		m_snap.coreHookViol = hookViol;
		m_snap.coreState = sn.state;
		m_snap.allowCfgInRun = m_allowCfgInRun.load();
		if (m_core->diag.tx_drop > m_snap.txDrop)
		{
			m_snap.txDrop = m_core->diag.tx_drop;
		}
		if (m_core->task.ack_cache.valid != 0u)
		{
			m_snap.pendingSeq = m_core->task.ack_cache.seq;
			m_snap.cfgLastResult = m_core->task.ack_cache.result;
		}
		/* state/flags 由 rtLoaded/unregMask/goActive 派生（refreshStateLocked）；
		   TS19g-2（P1-3）：核心锁存 FAULT 时必须优先透出，避免被覆盖为 READY/RUN。 */
		refreshStateLocked();
		if (sn.state == (uint8_t)SITDBG_ST_FAULT)
		{
			m_snap.state = (uint8_t)SIT_DBG_STATE_FAULT;
		}

		if (!m_loggedFirstHit
			&& (sn.hook_calls[0] | sn.hook_calls[1] | sn.hook_calls[2]
				| sn.hook_calls[3] | sn.hook_calls[4]) != 0u)
		{
			m_loggedFirstHit = true;
			logHit = true;
		}
		if (!m_loggedFirstWrite && sn.act_write > 0u)
		{
			m_loggedFirstWrite = true;
			logWrite = true;
		}
		if (!m_loggedFirstWave && sn.act_inject > 0u)
		{
			m_loggedFirstWave = true;
			logWave = true;
		}
	}

	if (logHit)
	{
		logText(QString::fromLocal8Bit("[断点] 首次命中已触发（PP0~PP4=%1/%2/%3/%4/%5）")
				.arg(sn.hook_calls[0]).arg(sn.hook_calls[1]).arg(sn.hook_calls[2])
				.arg(sn.hook_calls[3]).arg(sn.hook_calls[4]));
	}
	if (logWrite)
	{
		logText(QString::fromLocal8Bit("[写回] 常值写回已首次生效（累计写 %1 次）")
				.arg(sn.act_write));
	}
	if (logWave)
	{
		logText(QString::fromLocal8Bit("[波形] 波形注入已首次生效（累计注入 %1 次）")
				.arg(sn.act_inject));
	}
}

void TsInstance::coreDiag(const QString &line, bool toUi)
{
	/* 现场诊断：始终落盘 <nvmDir>_core/core_diag.log；仅当 toUi 为真时打进 UI 日志框。 */
	QFile f(coreDiagLogPath());
	if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
	{
		if (f.size() > (qint64)(1024 * 1024))
		{
			f.close();
			if (f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
			{
				/* truncated: keep the newest window */
			}
		}
		QByteArray b = QDateTime::currentDateTime()
					   .toString(QStringLiteral("HH:mm:ss.zzz")).toLatin1();
		b += ' ';
		b += line.toUtf8();
		b += '\n';
		f.write(b);
		f.close();
	}
	if (toUi)
	{
		logText(line);
	}
}

void TsInstance::handleCoreCfgAckEvent(uint32_t result, uint32_t frag, uint32_t seq)
{
	{
		QMutexLocker lock(&m_mutex);
		m_snap.cfgLastResult = (uint8_t)result;
		if (result == 0u && frag == (uint32_t)SIT_CFG_ACK_FRAG_COMMIT)
		{
			m_snap.pendingSeq = seq;
			++m_snap.cfgCommits;
		}
	}

	if (result == 0u && frag == (uint32_t)SIT_CFG_ACK_FRAG_COMMIT)
	{
		logText(QString::fromLocal8Bit(
					"[配置] 收到上位机下发成功：seq=%1（已落盘，点「重新上电」生效）")
				.arg(seq));
	}
	else if (result == (uint32_t)SIT_CFG_ACK_BUSY)
	{
		logText(QString::fromLocal8Bit(
					"[配置] 拒绝上位机下发（BUSY）：核心运行中，请先点「停机」或勾选「允许运行中下发」"));
	}
	else if (result != 0u)
	{
		logText(QString::fromLocal8Bit(
					"[配置] 上位机下发失败：result=%1（1=CRC 2=版本 3=NVM写 4=超长），seq=%2")
				.arg((int)result).arg(seq));
	}
}

void TsInstance::coreLogSummary()
{
	sitdbg_snapshot_t sn;

	if (m_core == NULL)
	{
		return;
	}
	memset(&sn, 0, sizeof(sn));
	if (sitdbg_get_snapshot(m_core, &sn) != SITDBG_OK)
	{
		return;
	}
	const uint32_t hookViol = plat_pc_hook_violations_ex(this);
	const bool showUi = m_uiShowHeartbeat.load();
	if (showUi)
	{
		logThrottled(QString::fromLocal8Bit(
						 "核心计数：cyc=%1 pre=%2 post=%3 hook=%4/%5/%6/%7/%8 "
						 "act(w/i/s)=%9/%10/%11 blocked=%12 skipped=%13 pre_err=%14 hook_err=%15 hook_viol=%16")
					 .arg(sn.cycle)
					 .arg(sn.pre_calls)
					 .arg(sn.post_calls)
					 .arg(sn.hook_calls[0]).arg(sn.hook_calls[1]).arg(sn.hook_calls[2])
					 .arg(sn.hook_calls[3]).arg(sn.hook_calls[4])
					 .arg(sn.act_write).arg(sn.act_inject).arg(sn.act_sample)
					 .arg(sn.blocked)
					 .arg(sn.skipped)
					 .arg((int)sn.pre_err)
					 .arg((int)sn.hook_err)
					 .arg(hookViol),
					 m_coreLogCount, 1, 1000);
	}

	/* 每 5 秒一行：必须按时间闸，不能按调用次数 —— coreLogSummary 每 1 ms
	   被调一次，按次数会变成 200 次/秒写盘，直接把界面拖死（现场已复现）。 */
	if (!m_coreDiagTimer.isValid() || m_coreDiagTimer.elapsed() >= 5000)
	{
		bool runEn = false;
		uint32_t hostCyc = 0u;
		{
			QMutexLocker lock(&m_mutex);
			runEn = m_snap.runEnabled;
			hostCyc = m_snap.cycleCounter;
		}
		m_coreDiagTimer.restart();
		coreDiag(QString::fromLocal8Bit(
					 "summary cyc=%1 pre=%2 post=%3 hook=%4/%5/%6/%7/%8 "
					 "act=%9/%10/%11 blocked=%12 run=%13 paused=%14 hostcyc=%15 "
					 "q=%16/%17 drop=%18/%19 pre_err=%20 smp=%21 rej=%22 grp=%23 hviol=%24")
				 .arg(sn.cycle)
				 .arg(sn.pre_calls).arg(sn.post_calls)
				 .arg(sn.hook_calls[0]).arg(sn.hook_calls[1]).arg(sn.hook_calls[2])
				 .arg(sn.hook_calls[3]).arg(sn.hook_calls[4])
				 .arg(sn.act_write).arg(sn.act_inject).arg(sn.act_sample)
				 .arg(sn.blocked)
				 .arg(runEn ? 1 : 0)
				 .arg(m_paused.load() ? 1 : 0)
				 .arg(hostCyc)
				 .arg((uint32_t)(m_coreRxTail.load(std::memory_order_acquire)
								 - m_coreRxHead.load(std::memory_order_relaxed)))
				 .arg((uint32_t)(m_coreTxTail.load(std::memory_order_acquire)
								 - m_coreTxHead.load(std::memory_order_relaxed)))
				 .arg(m_coreRxDrop.load())
				 .arg(m_coreTxDrop.load())
				 .arg((uint32_t)sn.pre_err)
				 .arg((int)m_coreCfgSamples)
				 .arg((int)m_coreCfgSampleRej)
				 .arg((int)m_coreCfgGroups)
				 .arg(hookViol), showUi);
	}
}

/* ---- 宿主桥：内存 ------------------------------------------------- */

int TsInstance::coreMemRead(void *u, uint32_t addr, uint8_t width, uint32_t *out)
{
	TsInstance *self = reinterpret_cast<TsInstance *>(u);
	uint8_t buf[4];
	uint32_t v = 0u;
	uint8_t i;

	if (self == NULL || out == NULL || width == 0u || width > 4u)
	{
		return -1;
	}
	/* TS19g-1（P0-2）：走非分配只读接口，避免钩子/调试线程并发改 m_pages 或写统计 */
	if (!self->m_mem.readMapped(addr, buf, (size_t)width))
	{
		return -1;
	}
	for (i = 0u; i < width; ++i)
	{
		v = (v << 8) | (uint32_t)buf[i];
	}
	*out = v;
	return 0;
}

int TsInstance::coreMemWrite(void *u, uint32_t addr, uint8_t width, uint32_t val)
{
	TsInstance *self = reinterpret_cast<TsInstance *>(u);
	uint8_t buf[4];
	uint8_t i;

	if (self == NULL || width == 0u || width > 4u)
	{
		return -1;
	}
	for (i = 0u; i < width; ++i)
	{
		buf[width - 1u - i] = (uint8_t)(val & 0xFFu);
		val >>= 8;
	}
	/* TS19g-1（P0-2）：只写已预映射页，严禁在钩子上下文触发 pageForWrite 分配 */
	return self->m_mem.writeMapped(addr, buf, (size_t)width) ? 0 : -1;
}

int TsInstance::corePremap(void *u, uint32_t addr, uint32_t width)
{
	TsInstance *self = reinterpret_cast<TsInstance *>(u);

	if (self == NULL)
	{
		return -1;
	}
	self->m_mem.premapRange(addr, width);
	return 0;
}

/* ---- 宿主桥：NVM（字节透明，择优在核心） -------------------------- */

int TsInstance::coreNvmRead(void *u, uint8_t slot, uint8_t *buf, uint32_t cap,
							uint32_t *outLen)
{
	TsInstance *self = reinterpret_cast<TsInstance *>(u);
	std::string err;
	std::vector<uint8_t> data;
	char ch = (slot == 0u) ? 'a' : 'b';

	if (self == NULL || buf == NULL || outLen == NULL || slot > 1u)
	{
		return -1;
	}
	if (!self->m_coreNvmOpen)
	{
		return -1;
	}
	if (self->m_coreNvm.readSlot(ch, data, err) != Ok)
	{
		return -1;
	}
	if (data.empty() || data.size() > (size_t)cap)
	{
		return -1;
	}
	memcpy(buf, &data[0], data.size());
	*outLen = (uint32_t)data.size();
	return 0;
}

int TsInstance::coreNvmErase(void *u, uint8_t slot)
{
	TsInstance *self = reinterpret_cast<TsInstance *>(u);
	std::string err;

	if (self == NULL || slot > 1u)
	{
		return -1;
	}
	if (!self->m_coreNvmOpen)
	{
		return -1;
	}
	return (self->m_coreNvm.eraseSlot(slot == 0u ? 'a' : 'b', err) == Ok) ? 0 : -1;
}

int TsInstance::coreNvmWrite(void *u, uint8_t slot, const uint8_t *buf, uint32_t len)
{
	TsInstance *self = reinterpret_cast<TsInstance *>(u);
	std::string err;

	if (self == NULL || buf == NULL || slot > 1u)
	{
		return -1;
	}
	if (!self->m_coreNvmOpen)
	{
		return -1;
	}
	return (self->m_coreNvm.writeSlotRaw(slot == 0u ? 'a' : 'b',
										 buf, (size_t)len, err) == Ok) ? 0 : -1;
}

int TsInstance::coreNvmCommit(void *u, uint8_t slot)
{
	TsInstance *self = reinterpret_cast<TsInstance *>(u);
	QFile f;
	QByteArray line;

	if (self == NULL || slot > 1u)
	{
		return -1;
	}
	/* 择优由核心按 16 B 槽头里的 gen 完成；这里只留一行诊断痕迹（§2.13.2）。 */
	f.setFileName(QDir(self->m_def.nvmDir + QStringLiteral("_core"))
				  .filePath(QStringLiteral("core_active.txt")));
	if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
	{
		line = QByteArray("slot=") + (slot == 0u ? 'a' : 'b') + "\n";
		f.write(line);
		f.close();
	}
	return 0;
}

int TsInstance::coreNvmBootSeq(void *u, uint32_t *out)
{
	TsInstance *self = reinterpret_cast<TsInstance *>(u);
	std::string err;
	uint32_t seq = 0u;

	if (self == NULL || out == NULL)
	{
		return -1;
	}
	if (!self->m_coreNvmOpen)
	{
		*out = 0u;
		return 0;
	}
	if (self->m_coreNvm.bumpBootSeq(seq, err) != Ok)
	{
		return -1;
	}
	*out = seq;
	return 0;
}

/* ---- 宿主桥：网络 / 日志 / 延迟 ----------------------------------- */

int TsInstance::coreUdpSend(void *u, const uint8_t *buf, uint32_t len)
{
	TsInstance *self = reinterpret_cast<TsInstance *>(u);

	if (self == NULL || buf == NULL || len == 0u)
	{
		return -1;
	}
	/* TS19b-3b：独立线程下**禁止**核心线程直接 writeDatagram（QUdpSocket 只能在
	   它的所属线程用）。入 TX 环，由实例线程的 onTick 排空；环满返回 -1，
	   让核心按 tx_drop 计数，不静默丢。 */
	if (self->m_coreThreaded)
	{
		return self->coreTxPush(buf, len) ? 0 : -1;
	}
	bool isTxFrame = false;
	if (len >= 2u)
	{
		const uint16_t head = (uint16_t)(((uint16_t)buf[0] << 8) | (uint16_t)buf[1]);
		if (head == (uint16_t)SIT_HEAD_TX_FRAME)
		{
			isTxFrame = true;
			self->logPacket(true, head, buf, (size_t)len, true);
		}
		else if (head == (uint16_t)SIT_HEAD_CMD_ACK && len >= (uint32_t)SIT_CMD_FRAME_FIXED)
		{
			const uint16_t cmd = (uint16_t)buf[SIT_OFF_CMD];
			self->logPacket(true, cmd, buf, (size_t)len,
							cmd == (uint16_t)SIT_CMD_DEBUG_STATUS);
		}
	}
	if (!self->sendBytes(buf, (size_t)len))
	{
		return -1;
	}
	if (isTxFrame)
	{
		QMutexLocker lock(&self->m_mutex);
		self->m_snap.txDataFrames++;
	}
	return 0;
}

int TsInstance::coreUdpRecv(void *u, uint8_t *buf, uint32_t cap)
{
	TsInstance *self = reinterpret_cast<TsInstance *>(u);

	if (self == NULL || buf == NULL)
	{
		return -1;
	}
	/* 同线程模式：命令由 handleDatagram 直接交给核心，环里永远是空的。
	   独立线程模式：udp_pump 从这里取，返回值语义与 plat_udp_recv 一致
	   （0 = 没有帧，>0 = 字节数，<0 = 丢弃）。 */
	if (!self->m_coreThreaded)
	{
		return 0;
	}
	return self->coreRxPop(buf, cap);
}

void TsInstance::coreLogText(void *u, uint8_t level, const char *msg)
{
	TsInstance *self = reinterpret_cast<TsInstance *>(u);

	if (self == NULL || msg == NULL)
	{
		return;
	}
	if (level == (uint8_t)SITDBG_LOG_ERR)
	{
		self->logText(QString::fromLatin1("[core E] ") + QString::fromLatin1(msg));
	}
	else
	{
		self->logText(QString::fromLatin1("[core] ") + QString::fromLatin1(msg));
	}
}

void TsInstance::coreFaultLatch(void *u, uint16_t code)
{
	TsInstance *self = reinterpret_cast<TsInstance *>(u);

	if (self == NULL)
	{
		return;
	}
	self->logText(QString::fromLocal8Bit("核心故障锁存：code=0x%1")
				  .arg((uint32_t)code, 4, 16, QLatin1Char('0')));
}

void TsInstance::corePreDelay(void *u)
{
	TsInstance *self = reinterpret_cast<TsInstance *>(u);
	const uint32_t us = runOptions().preDelayUs;

	if (self == NULL || us == 0u)
	{
		return;
	}
	self->m_coreDelay.start();
	while ((uint64_t)(self->m_coreDelay.nsecsElapsed() / 1000) < (uint64_t)us)
	{
		/* 忙等：故意造「pre 迟到」，只在 --pre-delay-us 下进入 */
	}
}

int TsInstance::coreDiGse(void *u)
{
	TsInstance *self = reinterpret_cast<TsInstance *>(u);

	if (self == NULL)
	{
		return 1;
	}
	return self->m_diGse.load() ? 1 : 0;
}

/* ------------------------------------------------------------------
 * TS19b-3b：调试任务线程
 * ------------------------------------------------------------------ */

void TsInstance::coreTaskStart()
{
	if (!m_coreThreaded || !m_coreMode || m_core == NULL || m_coreThread != NULL)
	{
		return;
	}
	m_core->stop_req = 0u;			/* 上电 memset 已清；这里兜底一次 */
	m_coreThread = new CoreTaskThread(m_core);
	m_coreThread->setObjectName(QString::fromLatin1("TsCore%1").arg((int)m_def.cpuId));
	m_coreThread->start();			/* run() → task_main：task_init + while(!stop_req) poll */
	coreDiag(QString::fromLocal8Bit("thread: 调试任务独立线程已启动（cpu=%1）")
			 .arg((int)m_def.cpuId));
}

void TsInstance::coreTaskStop()
{
	QThread *t = m_coreThread;

	if (t == NULL)
	{
		return;
	}
	/* 先置 stop_req：task_main 最迟一个 spin_ms（1 ms）退出，不会等到 wait_budget。
	   置完之后只等 join，**不再碰 m_core 的其它字段**。 */
	if (m_core != NULL)
	{
		sitdbg_task_request_stop(m_core);
	}
	if (QThread::currentThread() == t)
	{
		return;						/* 不允许在调试线程内自等（调用方只有实例线程/析构） */
	}
	if (!t->wait(3000))
	{
		/* 正常一步 ≤ pre 忙等（最大 20 ms）。走到这里说明卡在宿主回调里，
		   此时**不 delete、不清零**：宁可让线程活着，也不能制造 UB。
		   下一条上电会因 m_coreThread != NULL 直接拒绝（见 corePowerOn）。 */
		coreDiag(QString::fromLocal8Bit(
					 "thread: 调试任务 3 s 未退出 —— 保留线程与 ctx，本次不继续"));
		return;
	}
	delete t;
	m_coreThread = NULL;
}

/* ------------------------------------------------------------------
 * TS19b-3b：RX / TX 环（单生产者 · 单消费者，无锁）
 *
 * 一旦有两条线程，ctx 里就有两份"只属于一条线程"的状态：
 *   ctx->task.frag_rx / pkt_seq / status_mode   → 调试线程
 *   QUdpSocket（writeDatagram 必须在本线程）     → 实例线程
 * 谁越界谁就是把 0x12 的六片重组拆散（现场表现仍是"分片确认超时"），
 * 或者从非 socket 线程发报文。所以字节只走环，不共享指针。
 * ------------------------------------------------------------------ */

bool TsInstance::coreRxPush(const uint8_t *frame, uint32_t len)
{
	const uint32_t tail = m_coreRxTail.load(std::memory_order_relaxed);
	const uint32_t head = m_coreRxHead.load(std::memory_order_acquire);

	if (frame == NULL || len == 0u || len > (uint32_t)kCoreQFrameMax)
	{
		m_coreRxDrop.fetch_add(1u);
		return false;
	}
	if ((uint32_t)(tail - head) >= (uint32_t)kCoreQSlots)
	{
		m_coreRxDrop.fetch_add(1u);		/* 满：丢新帧，不覆盖已排队的命令 */
		return false;
	}
	memcpy(m_coreRxQ[tail % (uint32_t)kCoreQSlots], frame, (size_t)len);
	m_coreRxQLen[tail % (uint32_t)kCoreQSlots] = len;
	m_coreRxTail.store(tail + 1u, std::memory_order_release);	/* 先数据后游标 */
	return true;
}

int TsInstance::coreRxPop(uint8_t *buf, uint32_t cap)
{
	const uint32_t head = m_coreRxHead.load(std::memory_order_relaxed);
	const uint32_t tail = m_coreRxTail.load(std::memory_order_acquire);
	const uint32_t slot = head % (uint32_t)kCoreQSlots;

	if (buf == NULL)
	{
		return -1;
	}
	if (head == tail)
	{
		return 0;						/* 空：udp_pump 结束本圈 */
	}
	/* TS19g-1（P0-1）：必须在 head.store(release) 释放槽位前缓存长度 */
	const uint32_t len = m_coreRxQLen[slot];
	if (len > cap)
	{
		m_coreRxHead.store(head + 1u, std::memory_order_release);
		m_coreRxDrop.fetch_add(1u);		/* 不静默卡住整条队 */
		return -1;
	}
	memcpy(buf, m_coreRxQ[slot], (size_t)len);
	m_coreRxHead.store(head + 1u, std::memory_order_release);
	return (int)len;
}

bool TsInstance::coreTxPush(const uint8_t *frame, uint32_t len)
{
	const uint32_t tail = m_coreTxTail.load(std::memory_order_relaxed);
	const uint32_t head = m_coreTxHead.load(std::memory_order_acquire);

	if (frame == NULL || len == 0u || len > (uint32_t)kCoreQFrameMax)
	{
		m_coreTxDrop.fetch_add(1u);
		return false;
	}
	if ((uint32_t)(tail - head) >= (uint32_t)kCoreQSlots)
	{
		m_coreTxDrop.fetch_add(1u);		/* 核心会把这个算成 tx_drop */
		return false;
	}
	memcpy(m_coreTxQ[tail % (uint32_t)kCoreQSlots], frame, (size_t)len);
	m_coreTxQLen[tail % (uint32_t)kCoreQSlots] = len;
	m_coreTxTail.store(tail + 1u, std::memory_order_release);
	return true;
}

int TsInstance::coreTxPop(uint8_t *buf, uint32_t cap)
{
	const uint32_t head = m_coreTxHead.load(std::memory_order_relaxed);
	const uint32_t tail = m_coreTxTail.load(std::memory_order_acquire);
	const uint32_t slot = head % (uint32_t)kCoreQSlots;

	if (buf == NULL)
	{
		return -1;
	}
	if (head == tail)
	{
		return 0;
	}
	/* TS19g-1（P0-1）：必须在 head.store(release) 释放槽位前缓存长度 */
	const uint32_t len = m_coreTxQLen[slot];
	if (len > cap)
	{
		m_coreTxHead.store(head + 1u, std::memory_order_release);
		m_coreTxDrop.fetch_add(1u);
		return -1;
	}
	memcpy(buf, m_coreTxQ[slot], (size_t)len);
	m_coreTxHead.store(head + 1u, std::memory_order_release);
	return (int)len;
}

void TsInstance::coreTxDrain()
{
	uint8_t frame[kCoreQFrameMax];
	uint32_t i;
	int got;

	/* 每 tick（1 ms）最多一轮 kCoreQSlots 帧：核心 100 Hz 回传 + 状态帧远小于此，
	   也不给一次超长队列把 tick 拖长的机会（剩下的下一 tick 继续）。 */
	for (i = 0u; i < (uint32_t)kCoreQSlots; ++i)
	{
		got = coreTxPop(frame, (uint32_t)sizeof(frame));
		if (got <= 0)
		{
			break;
		}
		/* TS19g-1（P0-6）：先验帧头再区分 TxFrame(0xFFFF) 与应答帧(0x44AA)，
		   避免数据帧偏移 6 字节恰好等于 0x13 时被误判为 CfgAck；同时补齐报文日志。 */
		const uint16_t head = (got >= 2)
			? (uint16_t)(((uint16_t)frame[0] << 8) | (uint16_t)frame[1])
			: 0u;
		if (head == (uint16_t)SIT_HEAD_TX_FRAME)
		{
			logPacket(true, head, frame, (size_t)got, true);
		}
		else if (head == (uint16_t)SIT_HEAD_CMD_ACK && got >= (int)SIT_CMD_FRAME_FIXED)
		{
			const uint16_t cmd = (uint16_t)frame[SIT_OFF_CMD];
			logPacket(true, cmd, frame, (size_t)got,
					  cmd == (uint16_t)SIT_CMD_DEBUG_STATUS);
			/* 0x13 回执就地解：独立线程下 m_core->txbuf 归调试线程，Qt 线程不能反读。
			   这一行是现场区分 BUSY(5) 与整包回执(0xFFFF) 的唯一证据（3a §8.4 的口径）。 */
			if (cmd == (uint16_t)SIT_CMD_CFG_ACK
				&& got >= (int)((uint32_t)SIT_OFF_PAYLOAD + (uint32_t)SIT_CFG_ACK_LEN))
			{
				const uint32_t result = (uint32_t)frame[SIT_OFF_PAYLOAD + 3];
				const uint32_t frag = (((uint32_t)frame[SIT_OFF_PAYLOAD + 4] << 8)
									   | (uint32_t)frame[SIT_OFF_PAYLOAD + 5]);
				const uint32_t ackSeq = (((uint32_t)frame[SIT_OFF_PAYLOAD + 6] << 24)
										 | ((uint32_t)frame[SIT_OFF_PAYLOAD + 7] << 16)
										 | ((uint32_t)frame[SIT_OFF_PAYLOAD + 8] << 8)
										 | (uint32_t)frame[SIT_OFF_PAYLOAD + 9]);
				coreDiag(QString::fromLocal8Bit("[core] tx cmd=0x13 ackResult=%1 ackFrag=0x%2")
						 .arg((int)result).arg(frag, 4, 16, QLatin1Char('0')));
				if (result == (uint32_t)SIT_CFG_ACK_BUSY)
				{
					coreDiag(QString::fromLocal8Bit(
								 "配置下发被门禁拒绝（ACK=BUSY）：核心在 RUN/WAIT_GO，"
								 "先点「停止」再下发（上位机的 0x02 按 Q-08 不动作）"));
				}
				handleCoreCfgAckEvent(result, frag, ackSeq);
			}
		}
		if (sendBytes(frame, (size_t)got) && head == (uint16_t)SIT_HEAD_TX_FRAME)
		{
			QMutexLocker lock(&m_mutex);
			m_snap.txDataFrames++;
		}
	}
}

void TsInstance::publishRuntime()
{
	QMutexLocker lock(&m_mutex);
	m_snap.powered = true;
	m_snap.rtLoaded = m_rt.loaded();
	m_snap.cfgSlot = m_rt.sourceSlot();
	m_snap.bootSeq = m_rt.bootSeq();
	m_snap.activeSeq = m_rt.activeSeq();
	m_snap.bpUsed = m_rt.bpUsed();
	m_snap.bpLimit = m_rt.bpLimit();
	m_snap.unregMask = m_rt.unregMask();
	m_snap.missMask = 0;
	m_snap.addrMismatch = m_rt.addrMismatch();
	m_snap.sampleRejected = m_rt.sampleRejected();
	m_snap.rtGroups = m_rt.plan().groupCount;
	m_snap.rtSlots = (uint32_t)m_rt.plan().maxEnd;
	refreshStateLocked();
}

void TsInstance::refreshStateLocked()
{
	const uint8_t oldState = m_snap.state;
	const uint8_t oldFlags = m_snap.flags;

	/* 状态与标志由纯函数推导（TsStatus），避免 state 说 SAFE_MODE 却带 GO_ACTIVE 这类矛盾 */
	m_snap.flags = statusFlags(m_snap.rtLoaded, m_snap.unregMask,
							   m_snap.goActive, m_snap.cfgReady);
	m_snap.state = statusState(m_snap.rtLoaded, m_snap.unregMask, m_snap.goActive);

	if (m_snap.state != oldState || m_snap.flags != oldFlags)
	{
		m_statusDirty = true;		/* 状态变化立即发（tick 里 flush，最迟 1 ms） */
	}
}

/* ------------------------------------------------------------------
 * 线程内：建 socket、加入组播、起定时器
 * ------------------------------------------------------------------ */

void TsInstance::onThreadStarted()
{
	if (m_socket != NULL)
	{
		return;		/* 重启时不该重复进入；防御 */
	}

	/* NVM 先开：配置下发要落盘，socket 起不来也得先把存储状态说清楚 */
	{
		std::string nvmErr;
		const bool cfgOk = m_cfgRx.open(m_def.nvmDir.toLocal8Bit().constData(), nvmErr);
		{
			QMutexLocker lock(&m_mutex);
			m_snap.cfgReady = cfgOk;
		}
		if (cfgOk)
		{
			const char slot = m_cfgRx.nvmActiveSlot();
			logText(QString::fromLocal8Bit("NVM：%1（active 槽 %2，seq %3）")
					.arg(QDir::toNativeSeparators(m_def.nvmDir))
					.arg(slot == 0 ? QString::fromLocal8Bit("无") : QString(QChar(slot)))
					.arg(m_cfgRx.nvmActiveSeq()));
		}
		else
		{
			logText(QString::fromLocal8Bit("NVM 目录不可用：%1 —— 配置下发将回 NVM_WRITE")
					.arg(QString::fromLocal8Bit(nvmErr.c_str())));
		}
	}

	/* 上电：boot.seq+1 → 读 A/B 取 seq 大者 → 解析 → 登记断点（TS06） */
	doPowerOn();

	/* TS14：固化镜像目录（**与 NVM 分开**：清 NVM 不清镜像）。
	   相对路径按当前工作目录解析，与 nvmDir 同一口径。 */
	{
		const QString flashDir = m_def.flashDir;
		QDir().mkpath(flashDir);
		if (!QDir(flashDir).exists())
		{
			logText(QString::fromLocal8Bit("固化目录不可用：%1 —— 0x09 将回 fail:open_failed")
					.arg(QDir::toNativeSeparators(flashDir)));
		}
		else
		{
			const QString binPath = QDir(flashDir).filePath(
				QString::fromLatin1("flash_cpu%1.bin").arg((int)m_def.cpuId));
			const QString metaPath = QDir(flashDir).filePath(
				QString::fromLatin1("flash_cpu%1.meta").arg((int)m_def.cpuId));

			m_solidify.setPaths(binPath.toLocal8Bit().constData(),
								metaPath.toLocal8Bit().constData());
			m_solidify.setFlash((uint32_t)kFlashBaseDefault, (uint32_t)kFlashCapacityDefault);

			logText(QString::fromLocal8Bit("固化镜像：%1（基址 0x%2，容量 %3 KB）")
					.arg(QDir::toNativeSeparators(binPath))
					.arg((uint32_t)kFlashBaseDefault, 8, 16, QLatin1Char('0'))
					.arg((uint32_t)kFlashCapacityDefault / 1024u));
		}
	}

	QUdpSocket *sock = new QUdpSocket(this);

	/* ShareAddress|ReuseAddressHint：允许上位机/伪上位机与本实例共用同一端口
	   （组播接收本就是「多订阅者」语义；不给这两个标志时 bind 会失败） */
	if (!sock->bind(QHostAddress::AnyIPv4, m_def.port,
					QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint))
	{
		{
			QMutexLocker lock(&m_mutex);
			m_snap.netOk = false;
			m_snap.state = SIT_DBG_STATE_FAULT;
		}
		logText(QString::fromLocal8Bit("bind 失败（端口 %1）：%2 —— 本实例置 FAIL_NET，不影响其他实例")
				.arg((int)m_def.port).arg(sock->errorString()));
		sock->deleteLater();
		startTickTimer();		/* 线程仍在跑，UI 能看到 tick 在动 */
		return;
	}

	sock->setSocketOption(QAbstractSocket::MulticastTtlOption, 1);
	sock->setSocketOption(QAbstractSocket::MulticastLoopbackOption, 1);

	if (!sock->joinMulticastGroup(m_groupAddr))
	{
		{
			QMutexLocker lock(&m_mutex);
			m_snap.netOk = false;
			m_snap.state = SIT_DBG_STATE_FAULT;
		}
		logText(QString::fromLocal8Bit("加入组播组 %1 失败：%2 —— 本实例置 FAIL_NET")
				.arg(m_group).arg(sock->errorString()));
		sock->close();
		sock->deleteLater();
		startTickTimer();
		return;
	}

	m_socket = sock;
	connect(m_socket, &QUdpSocket::readyRead, this, &TsInstance::onReadyRead);

	{
		QMutexLocker lock(&m_mutex);
		m_snap.netOk = true;
		/* bind 成功只改网络状态：state/flags 必须由运行态重算。
		   这里若写死 READY，会覆盖 doPowerOn() 算好的 RUN / SAFE_MODE，
		   出现 state=READY 却带 flags=0x41（GO_ACTIVE）的矛盾帧（MVP P1-1）。 */
		refreshStateLocked();
	}

	logText(QString::fromLocal8Bit("监听中：%1:%2（本机 CPU%3）")
			.arg(m_group).arg((int)m_def.port).arg((int)m_def.cpuId));

	/* TS13：把期望名单在启动时说清楚，构型失败时不必再猜"到底期望什么" */
	if (!m_def.expectedElf.isEmpty())
	{
		logText(QString::fromLocal8Bit("构型期望名单（%1 个）：%2")
				.arg(m_def.expectedElf.size())
				.arg(m_def.expectedElf.join(QString::fromLatin1(","))));
	}

	startTickTimer();

	/* 上电后的第一帧状态：让上位机不必等 0x14 查询就能看到本机在线 */
	sendStatusFrame(0, 1, 0);
}

void TsInstance::startTickTimer()
{
	if (m_tickTimer != NULL)
	{
		return;
	}

	m_tickTimer = new QTimer(this);
	m_tickTimer->setTimerType(Qt::PreciseTimer);
	m_tickTimer->setInterval(kTickIntervalMs);
	connect(m_tickTimer, &QTimer::timeout, this, &TsInstance::onTick);

	m_tickElapsed.start();
	m_tickTimer->start();
}

void TsInstance::onThreadStopped()
{
	/* TS19b-3b：先停调试任务线程。它还在用 m_mem / m_coreNvm / ctx，
	   必须在拆 socket 与退出线程之前收干净（顺序与析构一致）。 */
	coreTaskStop();
	if (m_statusTimer != NULL)
	{
		m_statusTimer->stop();
		delete m_statusTimer;
		m_statusTimer = NULL;
	}
	if (m_tickTimer != NULL)
	{
		m_tickTimer->stop();
		delete m_tickTimer;
		m_tickTimer = NULL;
	}
	if (m_socket != NULL)
	{
		m_socket->close();
		delete m_socket;
		m_socket = NULL;
	}

	QMutexLocker lock(&m_mutex);
	m_snap.netOk = false;
	m_snap.statusPeriodic = false;
	m_snap.state = SIT_DBG_STATE_BOOT;
}

/* ------------------------------------------------------------------
 * 收包
 * ------------------------------------------------------------------ */

void TsInstance::onReadyRead()
{
	while (m_socket != NULL && m_socket->hasPendingDatagrams())
	{
		const qint64 pending = m_socket->pendingDatagramSize();
		if (pending <= 0)
		{
			break;
		}

		QByteArray datagram;
		datagram.resize((int)pending);
		const qint64 n = m_socket->readDatagram(datagram.data(), datagram.size());
		if (n <= 0)
		{
			break;
		}
		datagram.resize((int)n);

		{
			QMutexLocker lock(&m_mutex);
			m_snap.rxDatagrams++;
		}

		handleDatagram(datagram);
	}
}

void TsInstance::handleDatagram(const QByteArray &datagram)
{
	/* 自己的数据帧经组播回环回到本端口：不是命令，直接丢弃。
	   否则每 10 ms 会被 parseCmdFrame 判成 BadHead，parseErrors 虚增。 */
	if (datagram.size() >= 2)
	{
		const uint8_t *p = reinterpret_cast<const uint8_t *>(datagram.constData());
		const uint16_t head = (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
		if (head == (uint16_t)SIT_HEAD_TX_FRAME)
		{
			logPacket(false, head, p, (size_t)datagram.size(), true);
			return;
		}
	}

	CmdFrame frame;
	const ParseResult pr = parseCmdFrame(
		reinterpret_cast<const uint8_t *>(datagram.constData()),
		(size_t)datagram.size(), frame);

	/* TS17：收到的报文（含非法帧/回环应答；命令字解析不出记 0）。
	   状态帧是周期帧，只在“详细”开启时进表。 */
	logPacket(false, (pr == ParseOk) ? frame.cmd : (uint16_t)0,
			  reinterpret_cast<const uint8_t *>(datagram.constData()),
			  (size_t)datagram.size(),
			  (pr == ParseOk) && (frame.cmd == (uint16_t)SIT_CMD_DEBUG_STATUS));

	if (pr != ParseOk)
	{
		{
			QMutexLocker lock(&m_mutex);
			m_snap.parseErrors++;
		}
		if (m_coreMode && datagram.size() > 200)
		{
			coreDiag(QString::fromLocal8Bit("[core] host-parse FAILED pr=%1 len=%2")
					 .arg((int)pr).arg(datagram.size()));
		}
		logThrottled(QString::fromLocal8Bit("丢弃非法帧（%1，%2 B）")
					 .arg(QString::fromLatin1(parseResultText(pr)))
					 .arg(datagram.size()),
					 m_parseErrLogCount, 3, 100);
		return;
	}

	if (frame.head != (uint16_t)SIT_HEAD_CMD_REQ)
	{
		/* 自己发出去的 0x44AA 应答经组播回环又回到本端口：正常现象，不回复 */
		QMutexLocker lock(&m_mutex);
		m_snap.ignoredAcks++;
		return;
	}

	if (frame.cpuId != m_def.cpuId)
	{
		{
			QMutexLocker lock(&m_mutex);
			m_snap.wrongCpu++;
		}
		if (m_coreMode && datagram.size() > 200)
		{
			coreDiag(QString::fromLocal8Bit(
						 "[core] cpu MISMATCH frame=%1 self=%2 len=%3 cmd=0x%4")
					 .arg((int)frame.cpuId).arg((int)m_def.cpuId)
					 .arg(datagram.size()).arg(hexByte(frame.cmd)));
		}
		logThrottled(QString::fromLocal8Bit("忽略错 CPU 号命令（帧 cpu=%1，本机 %2，cmd=0x%3）")
					 .arg((int)frame.cpuId).arg((int)m_def.cpuId).arg(hexByte(frame.cmd)),
					 m_wrongCpuLogCount, 3, 100);
		return;
	}

	{
		QMutexLocker lock(&m_mutex);
		m_snap.rxCommands++;
		m_hasRx = true;
		m_lastRxAtMs = m_uptime.elapsed();
	}

	/* TS19b-3：核心命令优先。0x01~0x06/0x12/0x14 归核心；0x08/0x09/0x10/0x11/0x15
	   仍然交回宿主（构型/固化/地址/空间查询/取消构型，Q-43 透传）。 */
	if (m_coreMode && m_core != NULL)
	{
		const uint8_t *raw = reinterpret_cast<const uint8_t *>(datagram.constData());
		const uint32_t rawLen = (uint32_t)datagram.size();
		const int cls = sitdbg_is_core_cmd(raw, rawLen);

		if (cls < 0)
		{
			{
				QMutexLocker lock(&m_mutex);
				m_snap.parseErrors++;
			}
			coreDiag(QString::fromLocal8Bit(
						 "[core] rx BAD-FRAME len=%1 cmd=0x%2 cpu=%3")
					 .arg(rawLen).arg(hexByte(frame.cmd)).arg((int)frame.cpuId));
			return;
		}
		if (cls > 0)
		{
			uint32_t txBefore = 0;
			uint32_t txAfter = 0;
			int r = 0;

			/* TS19b-3b 独立线程：Qt 线程**绝不**调 sitdbg_on_udp_rx —— 它会写
			   ctx->task.frag_rx / pkt_seq / txbuf，而这三样归调试线程。0x12 六片
			   重组一旦被两条线程各写一半，整包校验必失败，现场表现仍然是
			   「分片确认超时」。这里只入 RX 环；回执字段由实例线程排空 TX 环时
			   按帧解（coreTxDrain），观感与 3a 的 core_diag 一行一致。 */
			if (m_coreThreaded)
			{
				const bool queued = coreRxPush(raw, rawLen);

				if (!queued)
				{
					logThrottled(QString::fromLocal8Bit(
									 "核心 RX 队列满，丢弃命令 0x%1（%2 B）；累计丢 %3 帧")
								 .arg(hexByte(frame.cmd)).arg(rawLen)
								 .arg(m_coreRxDrop.load()),
								 m_coreRxLogCount, 3, 100);
				}
				if ((uint8_t)frame.cmd == (uint8_t)SIT_CMD_CFG_DOWNLOAD || !queued)
				{
					coreDiag(QString::fromLocal8Bit(
								 "[core] rx cmd=0x%1 len=%2 cpu=%3 queued=%4 "
								 "q=%5 rxdrop=%6 txdrop=%7")
							 .arg(hexByte(frame.cmd)).arg(rawLen).arg((int)frame.cpuId)
							 .arg(queued ? 1 : 0)
							 .arg((uint32_t)(m_coreRxTail.load(std::memory_order_acquire)
											 - m_coreRxHead.load(std::memory_order_relaxed)))
							 .arg(m_coreRxDrop.load())
							 .arg(m_coreTxDrop.load()));
				}
				return;
			}

			{
				QMutexLocker lock(&m_mutex);
				txBefore = m_snap.txFrames;
			}
			r = sitdbg_on_udp_rx(m_core, raw, rawLen);
			{
				QMutexLocker lock(&m_mutex);
				txAfter = m_snap.txFrames;
			}
			(void)txAfter;
			/* 0x12 的每一片、以及任何非 0 返回都落盘：现场只看这一行就能分清
			   「没收到 / 收到被拒 / 收到已回」。TS19g-1（P0-6）：仅当实际发出
			   0x44AA/0x13 时才解 ackResult/ackFrag，避免非 0x12 报错反读旧 txbuf。 */
			if ((uint8_t)frame.cmd == (uint8_t)SIT_CMD_CFG_DOWNLOAD || r != 0)
			{
				const uint8_t *tx = m_core->txbuf;
				const uint32_t txDelta = txAfter - txBefore;
				const uint16_t txHead = (uint16_t)(((uint16_t)tx[0] << 8) | (uint16_t)tx[1]);
				const bool hasCfgAck = ((uint8_t)frame.cmd == (uint8_t)SIT_CMD_CFG_DOWNLOAD)
					&& (txDelta > 0u)
					&& (txHead == (uint16_t)SIT_HEAD_CMD_ACK)
					&& (tx[SIT_OFF_CMD] == (uint8_t)SIT_CMD_CFG_ACK);

				if (hasCfgAck)
				{
					const uint32_t ackResult = (uint32_t)tx[SIT_OFF_PAYLOAD + 3];
					const uint32_t ackFrag = (((uint32_t)tx[SIT_OFF_PAYLOAD + 4] << 8)
											  | (uint32_t)tx[SIT_OFF_PAYLOAD + 5]);
					const uint32_t ackSeq = (((uint32_t)tx[SIT_OFF_PAYLOAD + 6] << 24)
											 | ((uint32_t)tx[SIT_OFF_PAYLOAD + 7] << 16)
											 | ((uint32_t)tx[SIT_OFF_PAYLOAD + 8] << 8)
											 | (uint32_t)tx[SIT_OFF_PAYLOAD + 9]);
					coreDiag(QString::fromLocal8Bit(
								 "[core] rx cmd=0x%1 len=%2 cpu=%3 ret=%4 tx=%5 "
								 "ackResult=%6 ackFrag=0x%7 "
								 "rx_bad=%8 other=%9 unknown=%10 passthru=%11")
							 .arg(hexByte(frame.cmd)).arg(rawLen).arg((int)frame.cpuId).arg(r)
							 .arg(txDelta)
							 .arg((int)ackResult)
							 .arg(ackFrag, 4, 16, QLatin1Char('0'))
							 .arg(m_core->diag.rx_bad)
							 .arg(m_core->diag.rx_other_cpu)
							 .arg(m_core->diag.rx_unknown)
							 .arg(m_core->diag.rx_passthrough));

					if (ackResult == (uint32_t)SIT_CFG_ACK_BUSY)
					{
						coreDiag(QString::fromLocal8Bit(
									 "配置下发被门禁拒绝（ACK=BUSY）：核心在 RUN/WAIT_GO，"
									 "先点「停止」再下发（上位机的 0x02 按 Q-08 不动作）"));
					}
					handleCoreCfgAckEvent(ackResult, ackFrag, ackSeq);
				}
				else
				{
					coreDiag(QString::fromLocal8Bit(
								 "[core] rx cmd=0x%1 len=%2 cpu=%3 ret=%4 tx=%5 "
								 "rx_bad=%6 other=%7 unknown=%8 passthru=%9")
							 .arg(hexByte(frame.cmd)).arg(rawLen).arg((int)frame.cpuId).arg(r)
							 .arg(txDelta)
							 .arg(m_core->diag.rx_bad)
							 .arg(m_core->diag.rx_other_cpu)
							 .arg(m_core->diag.rx_unknown)
							 .arg(m_core->diag.rx_passthrough));
				}
			}
			return;
		}
	}

	handleFrame(frame);
}

/* ------------------------------------------------------------------
 * 命令路由
 * ------------------------------------------------------------------ */

void TsInstance::handleFrame(const CmdFrame &frame)
{
	switch ((uint8_t)frame.cmd)
	{
	case (uint8_t)SIT_CMD_RUN:
		doGoInternal();
		replyText(frame, "OK");
		logText(QString::fromLocal8Bit("0x01 运行：GO 放行（manual 模式；控制律本就在跑）"));
		break;

	case (uint8_t)SIT_CMD_STOP:
		{
			bool go = false;
			{
				QMutexLocker lock(&m_mutex);
				go = m_snap.goActive;
			}
			if (!go)
			{
				/* 00 §7 TS15 异常：未 GO 时 0x02 无副作用但回 OK。
				   未 GO 时控制律本来就在跑（GO 只放行调试链路），
				   这里若照常停周期，"无副作用"就不成立。 */
				replyText(frame, "OK");
				logText(QString::fromLocal8Bit("0x02 停止：当前未 GO，无副作用（仿真约定）"));
				break;
			}
		}
		doStopInternal();
		replyText(frame, "OK");
		logText(QString::fromLocal8Bit("0x02 停止：控制周期停、撤 GO（重启需 0x01）"));
		break;

	case (uint8_t)SIT_CMD_RESET:
		doResetInternal();
		replyText(frame, "OK");
		logText(QString::fromLocal8Bit("0x03 复位：周期计数清零、变量回初值、GO 保持（不重载配置，重载是上电）"));
		break;

	case (uint8_t)SIT_CMD_RESET_AND_STOP:
		doResetInternal();
		doStopInternal();
		replyText(frame, "OK");
		logText(QString::fromLocal8Bit("0x04 停止并复位：周期计数清零、变量回初值、控制周期停"));
		break;

	case (uint8_t)SIT_CMD_DEBUG_STATUS:
		handleStatusRequest(frame);
		break;		/* 0x14 自行回状态帧，不走文本应答 */

	case (uint8_t)SIT_CMD_READ_DATA:
	case (uint8_t)SIT_CMD_WRITE_DATA:
		replyText(frame, "UNSUPPORTED");
		logText(QString::fromLocal8Bit("命令 0x%1 已停用：读数据改周期回传，写数据改配置 writes[]")
				.arg(hexByte(frame.cmd)));
		break;

	case (uint8_t)SIT_CMD_CFG_DOWNLOAD:
		handleConfigFragment(frame);
		break;		/* 0x12 回的是 0x13/CfgAck，不走文本应答 */

	case (uint8_t)SIT_CMD_STRUCTURE:
		handleStructure(frame);
		break;		/* 0x08 回 "ELFStructure:...,OK/FAILED" 文本 */

	case (uint8_t)SIT_CMD_CANCEL_STRUCTURE:
		handleCancelStructure(frame);
		break;		/* U53：0x15 取消构型，回 "ELFUnstructure:OK" */

	case (uint8_t)SIT_CMD_SOLIDIFY:
		handleSolidify(frame);
		break;		/* 0x09 回 "success" / "fail:<原因>" */

	case (uint8_t)SIT_CMD_ADDR_QUERY:
		handleAddrQuery(frame);
		break;		/* 0x10 回文本 "ADDR:0x..."（草案 v0，字段待冻结） */

	case (uint8_t)SIT_CMD_SPACE_INFO:
		handleSpaceInfo(frame);
		break;		/* 0x11 回文本 "SPACE:base=...,capacity=..."（草案 v0） */

	default:
		{
			QMutexLocker lock(&m_mutex);
			m_snap.unknownCmd++;
		}
		replyText(frame, "UNSUPPORTED");
		logThrottled(QString::fromLocal8Bit("未定义命令 0x%1，回 UNSUPPORTED").arg(hexByte(frame.cmd)),
					 m_unknownLogCount, 3, 100);
		break;
	}
}

/* ------------------------------------------------------------------
 * 运行控制（TS15）：协议命令与 DI 动作共用
 *
 * 0x01/0x02/0x03/0x04 与 DI 的 RESET/ATT/FAIL_RESET 落到同一组函数，
 * 避免"脚本停一次、DI 停一次"两套语义。调用方必须已经在实例线程。
 * ------------------------------------------------------------------ */

void TsInstance::doGoInternal()
{
	if (m_coreMode && m_core != NULL)
	{
		/* TS19g-1（P0-3）：独立线程下先短停调试任务，再改 m_core，防与 poll 并发竞争 */
		const bool restart = m_coreThreaded && (m_coreThread != NULL);
		if (restart)
		{
			coreTaskStop();
			if (m_coreThread != NULL)
			{
				return;
			}
		}
		(void)sitdbg_cmd_go(m_core);
		corePublish();
		{
			QMutexLocker lock(&m_mutex);
			m_snap.runEnabled = true;
		}
		if (restart)
		{
			coreTaskStart();
		}
		return;
	}

	QMutexLocker lock(&m_mutex);
	m_snap.goActive = true;
	m_snap.runEnabled = true;
	if (m_snap.goState == (uint8_t)SIT_DBG_GO_NONE)
	{
		m_snap.goState = (uint8_t)SIT_DBG_GO_MANUAL;
	}
	refreshStateLocked();
}

void TsInstance::doStopInternal()
{
	if (m_coreMode && m_core != NULL)
	{
		/* TS19g-1（P0-3）：独立线程下先短停调试任务，再撤 GO */
		const bool restart = m_coreThreaded && (m_coreThread != NULL);
		if (restart)
		{
			coreTaskStop();
			if (m_coreThread != NULL)
			{
				return;
			}
		}
		(void)sitdbg_cmd_soft_stop(m_core);
		corePublish();
		{
			QMutexLocker lock(&m_mutex);
			m_snap.runEnabled = false;
		}
		if (restart)
		{
			coreTaskStart();
		}
		return;
	}

	QMutexLocker lock(&m_mutex);
	m_snap.runEnabled = false;
	/* Q4（TS15 拍板）：停止同时撤 GO —— statusState() 只看 goActive，
	   保留 GO 会报 RUN 却没有周期，状态帧自相矛盾。继续要再发 0x01。 */
	m_snap.goActive = false;
	refreshStateLocked();
}

void TsInstance::doResetInternal()
{
	if (m_coreMode && m_core != NULL)
	{
		/* 仿真软复位：先短停调试线程，先复位 RAM 变量回初值，再调 soft_reset
		   （其内部 pre_segment(1) 才能捕获复位后的正确 shadow），最后恢复线程（TS19g-1 P0-3）。
		   实机 DIF_RESET 是硬复位，走的是重新上电，不经过这里。 */
		const bool restart = m_coreThreaded && (m_coreThread != NULL);
		if (restart)
		{
			coreTaskStop();
			if (m_coreThread != NULL)
			{
				return;
			}
		}
		m_law.reset(m_mem);
		m_loggedFirstHit = false;
		m_loggedFirstWrite = false;
		m_loggedFirstWave = false;
		(void)sitdbg_cmd_soft_reset(m_core);
		corePublish();
		{
			QMutexLocker lock(&m_mutex);
			m_snap.cycleCounter = 0u;
			m_snap.cyclesRun = 0u;
		}
		if (restart)
		{
			coreTaskStart();
		}
		return;
	}

	{
		QMutexLocker lock(&m_mutex);
		m_snap.cycleCounter = 0;
		m_snap.cyclesRun = 0;		/* 与 cycleCounter 同步；状态帧的 cycle 从 0 重新计 */
	}
	m_law.reset(m_mem);		/* 变量回初值（不重新分配） */
	m_wb.reset();			/* 写回状态机回 IDLE，避免复位后拿陈旧 shadow 回写 */
	m_wave.reset();			/* 波形相位/三角/扫频状态归零 */
	m_miss.resetCounters();	/* 漏命中计数重来，但已降级的点不恢复（单向） */
	/* 不碰 m_rt / m_cfgRx：复位不重载配置，重载只在上电（TS15 审查点） */
}

bool TsInstance::doFailResetInternal()
{
	QMutexLocker lock(&m_mutex);
	if (m_snap.state != (uint8_t)SIT_DBG_STATE_FAULT || !m_snap.netOk)
	{
		return false;		/* 网络没建起来置的 FAULT 不清：清了会骗上位机 */
	}
	refreshStateLocked();	/* 由运行态重算（TS16 起还要清 faultLatched） */
	return true;
}

/* 虚拟 DI：UI 线程调用 → 实例线程执行 */
void TsInstance::applyDiscrete(bool gse, bool writeEnabled, uint8_t action)
{
	m_diGse.store(gse);
	if (!m_thread->isRunning())
	{
		/* 线程没起：只更新快照，动作不排队（避免下次启动时突然复位/停机） */
		QMutexLocker lock(&m_mutex);
		m_snap.diGse = gse;
		m_snap.diFlashWrEn = writeEnabled;
		return;
	}

	QMetaObject::invokeMethod(this, [this, gse, writeEnabled, action]()
	{
		doApplyDiscrete(gse, writeEnabled, action);
	}, Qt::QueuedConnection);
}

void TsInstance::doApplyDiscrete(bool gse, bool writeEnabled, uint8_t action)
{
	m_diGse.store(gse);
	{
		QMutexLocker lock(&m_mutex);
		m_snap.diGse = gse;
		m_snap.diFlashWrEn = writeEnabled;
		if (action != (uint8_t)DiActionNone)
		{
			m_snap.diLastAction = action;
			++m_snap.diActions;
		}
	}

	/* 写使能每次同步（幂等）：GSE 落下但没有 FlashWrEnChanged 事件时，
	   0x09 也必须立刻被拦住 */
	m_solidify.setWriteEnabled(writeEnabled);

	switch (action)
	{
	case (uint8_t)DiActionReset:
		doResetInternal();
		logText(QString::fromLocal8Bit("DIF_RESET：复位（cycle=0、变量回初值；GO 保持）"));
		break;

	case (uint8_t)DiActionStop:
		doStopInternal();
		logText(QString::fromLocal8Bit("DIF_ATT：停机、撤 GO、硬件摘除断点使能并恢复活动写回原值"));
		break;

	case (uint8_t)DiActionFailReset:
		if (doFailResetInternal())
		{
			logText(QString::fromLocal8Bit("DIF_FAIL_RESET：FAULT 已清"));
		}
		else
		{
			logText(QString::fromLocal8Bit("DIF_FAIL_RESET：无锁存故障可清（网络失败置的 FAULT 不清）"));
		}
		break;

	default:
		break;		/* DiActionFlashWrEnChanged：写使能已在上面的 setWriteEnabled 生效 */
	}
}

/* ------------------------------------------------------------------
 * 故障注入（TS16）：UI 线程只写原子量，实例线程读
 *
 * bpLimit 不能在这里直接改 m_rt（实例线程对象），由 onTick 轮询后重登记。
 * ------------------------------------------------------------------ */

void TsInstance::applyFaults(int dropRatePct, int stopTxSec, int corruptMode, int bpLimitVal,
							 uint32_t missMask, bool halfWrite, int noAckMode, bool wrongSeqOn,
							 int ackDelayMs)
{
	m_faults.apply(dropRatePct, stopTxSec, corruptMode, bpLimitVal,
				   missMask, halfWrite, noAckMode, wrongSeqOn, ackDelayMs);
}

void TsInstance::resetFaults()
{
	m_faults.reset();
}

/* TS17：变量监视快照（UI 线程调用，持锁拷贝） */
QVector<VarValueSnap> TsInstance::varValues() const
{
	QMutexLocker lock(&m_mutex);
	QVector<VarValueSnap> out;
	out.reserve(m_varWatchCount);
	const qint64 now = m_uptime.elapsed();

	for (int i = 0; i < m_varWatchCount; ++i)
	{
		VarValueSnap v = m_varSnap[i];
		if (v.valid && m_varChangedAt[i] >= 0)
		{
			const qint64 age = now - m_varChangedAt[i];
			v.ageMs = (age <= 0) ? 0u
				: ((age > 0xFFFFFFFELL) ? 0xFFFFFFFEu : (uint32_t)age);
		}
		else
		{
			v.ageMs = 0xFFFFFFFFu;
		}
		out.push_back(v);
	}
	return out;
}

QVector<VarWatchRow> TsInstance::varWatchRows() const
{
	QMutexLocker lock(&m_mutex);
	QVector<VarWatchRow> out;
	const int n = qMin(m_varWatchCount, m_watchMeta.size());
	out.reserve(n);
	const qint64 now = m_uptime.elapsed();

	for (int i = 0; i < n; ++i)
	{
		const WatchMeta &wm = m_watchMeta.at(i);
		VarWatchRow r;
		r.name = wm.name;
		r.driver = wm.driver;
		r.addr = wm.addr;
		r.type = wm.type;
		r.width = wm.width;
		r.isDynamic = wm.isDynamic;
		r.snap = m_varSnap[i];
		if (r.snap.valid && m_varChangedAt[i] >= 0)
		{
			const qint64 age = now - m_varChangedAt[i];
			r.snap.ageMs = (age <= 0) ? 0u
				: ((age > 0xFFFFFFFELL) ? 0xFFFFFFFEu : (uint32_t)age);
		}
		else
		{
			r.snap.ageMs = 0xFFFFFFFFu;
		}
		out.push_back(r);
	}
	return out;
}

void TsInstance::setForceAllCyclic(bool on)
{
	m_forceAllCyclic.store(on);
	if (!m_thread->isRunning())
	{
		QMutexLocker lock(&m_mutex);
		m_snap.forceAllCyclic = on;
		return;
	}
	QMetaObject::invokeMethod(this, [this, on]()
	{
		if (m_core != NULL)
		{
			const bool restart = m_coreThreaded && (m_coreThread != NULL);
			if (restart)
			{
				coreTaskStop();
			}
			if (!on)
			{
				m_law.reset(m_mem);
			}
			syncDynamicVarsFromCore(true);
			corePublish();
			if (restart && m_coreThread == NULL)
			{
				coreTaskStart();
			}
		}
		else
		{
			QMutexLocker lock(&m_mutex);
			m_snap.forceAllCyclic = on;
		}
		logText(QString::fromLocal8Bit("[变量] 固有桩变量驱动切换为：%1")
				.arg(on ? QString::fromLocal8Bit("三循环")
						: QString::fromLocal8Bit("默认物理模型")));
	}, Qt::QueuedConnection);
}

void TsInstance::syncDynamicVarsFromCore(bool alignShadow)
{
	const bool forceAll = m_forceAllCyclic.load();
	std::vector<SimVar> dynVars;
	std::vector<uint32_t> seenAddrs;
	uint32_t dynIdx = 0u;

	auto overlapsStatic = [this](uint32_t addr, uint8_t width) -> bool
	{
		const uint64_t a0 = (uint64_t)addr;
		const uint64_t a1 = a0 + (uint64_t)(width > 0u ? width : 1u);
		for (size_t i = 0; i < m_vars.size(); ++i)
		{
			const SimVar &sv = m_vars[i];
			const uint64_t b0 = (uint64_t)sv.addr;
			const uint64_t b1 = b0 + (uint64_t)(sv.width > 0u ? sv.width : 1u);
			if (a0 < b1 && b0 < a1)
			{
				return true;
			}
		}
		return false;
	};

	auto maybeAdd = [&](uint32_t addr, uint8_t type, uint8_t width)
	{
		if (addr == 0u || width == 0u
			|| type == (uint8_t)SIT_TYPE_ARRAY
			|| type == (uint8_t)SIT_TYPE_STRUCT)
		{
			return;
		}
		for (size_t k = 0; k < seenAddrs.size(); ++k)
		{
			if (seenAddrs[k] == addr)
			{
				return;
			}
		}
		if (!forceAll && overlapsStatic(addr, width))
		{
			return;
		}
		seenAddrs.push_back(addr);
		SimVar dv = ControlLaw::makeCyclicVar(addr, type, width, dynIdx);
		QString dynName = QString::fromLatin1("ELF#%1").arg(dynIdx);
		if (forceAll)
		{
			for (size_t s = 0; s < m_vars.size(); ++s)
			{
				if (m_vars[s].addr == addr)
				{
					dynName = QString::fromStdString(m_vars[s].name);
					break;
				}
			}
		}
		dv.name = dynName.toStdString();
		dynVars.push_back(dv);
		++dynIdx;
	};

	if (m_core != NULL && m_core->cfg.loaded != 0u)
	{
		uint16_t i;
		for (i = 0u; i < m_core->cfg.sample_cnt; ++i)
		{
			maybeAdd(m_core->cfg.samples[i].addr,
					 m_core->cfg.samples[i].type,
					 m_core->cfg.samples[i].width);
		}
		for (i = 0u; i < m_core->cfg.write_cnt; ++i)
		{
			maybeAdd(m_core->cfg.writes[i].addr,
					 m_core->cfg.writes[i].type,
					 m_core->cfg.writes[i].width);
		}
		for (i = 0u; i < m_core->cfg.wave_cnt; ++i)
		{
			maybeAdd(m_core->cfg.waves[i].target_addr,
					 m_core->cfg.waves[i].target_type,
					 m_core->cfg.waves[i].target_width);
		}
	}

	const bool activeBypass = forceAll && !dynVars.empty();
	if (dynVars.empty())
	{
		m_law.clearDynamicVars();
	}
	else
	{
		m_law.setDynamicVars(m_mem, dynVars, activeBypass);
		if (alignShadow && m_core != NULL && m_core->cfg.loaded != 0u)
		{
			/* 写入初值（含「恒定为 1」）后重抓首拍 shadow，确保 start_cycle==1 的写回恢复回 1 */
			(void)sitdbg_cmd_soft_reset(m_core);
		}
	}

	{
		QMutexLocker lock(&m_mutex);
		m_watchMeta.clear();

		for (size_t i = 0; i < m_vars.size() && m_watchMeta.size() < (int)kMaxWatchVars; ++i)
		{
			const SimVar &sv = m_vars[i];
			WatchMeta wm;
			wm.name = QString::fromStdString(sv.name);
			wm.driver = QString::fromLocal8Bit("物理模型");
			wm.addr = sv.addr;
			wm.type = sv.type;
			wm.width = sv.width;
			wm.isDynamic = false;
			if (activeBypass)
			{
				for (size_t d = 0; d < dynVars.size(); ++d)
				{
					if (dynVars[d].addr == sv.addr)
					{
						wm.driver = cyclicDriverName(dynVars[d].behavior);
						wm.isDynamic = true;
						break;
					}
				}
			}
			m_watchMeta.push_back(wm);
		}

		for (size_t d = 0; d < dynVars.size() && m_watchMeta.size() < (int)kMaxWatchVars; ++d)
		{
			const SimVar &dv = dynVars[d];
			bool exists = false;
			for (int k = 0; k < m_watchMeta.size(); ++k)
			{
				if (m_watchMeta.at(k).addr == dv.addr)
				{
					exists = true;
					break;
				}
			}
			if (exists)
			{
				continue;
			}
			WatchMeta wm;
			wm.name = QString::fromStdString(dv.name);
			wm.driver = cyclicDriverName(dv.behavior);
			wm.addr = dv.addr;
			wm.type = dv.type;
			wm.width = dv.width;
			wm.isDynamic = true;
			m_watchMeta.push_back(wm);
		}

		m_varWatchCount = m_watchMeta.size();
		for (int i = 0; i < (int)kMaxWatchVars; ++i)
		{
			m_varSnap[i] = VarValueSnap();
			m_varChangedAt[i] = -1;
		}
		m_snap.dynVarCount = (uint32_t)dynVars.size();
		m_snap.forceAllCyclic = forceAll;
		++m_snap.varSchemaVersion;
		updateVarSnap();
	}

	if (!dynVars.empty())
	{
		logText(QString::fromLocal8Bit("[变量] 已自动装配 %1 个动态 ELF 变量（自增 / 正弦 / 恒定为1 循环）")
				.arg((int)dynVars.size()));
	}
}

void TsInstance::setPacketLog(bool enabled, bool detail)
{
	m_packetLog.store(enabled);
	m_packetDetail.store(detail);
}

void TsInstance::setPaused(bool on)
{
	m_paused.store(on);
}

void TsInstance::stopCore()
{
	if (!m_thread->isRunning())
	{
		logText(QString::fromLocal8Bit("[控制] 实例未启动，无法停机"));
		return;
	}
	QMetaObject::invokeMethod(this, [this]()
	{
		doStopInternal();
		logText(QString::fromLocal8Bit("[控制] 手动停机：核心进入 STOP（UDP 保持在线，可下发配置）"));
	}, Qt::QueuedConnection);
}

void TsInstance::resumeCore()
{
	if (!m_thread->isRunning())
	{
		logText(QString::fromLocal8Bit("[控制] 实例未启动，无法放行"));
		return;
	}
	QMetaObject::invokeMethod(this, [this]()
	{
		doGoInternal();
		logText(QString::fromLocal8Bit("[控制] 手动放行：核心恢复运行"));
	}, Qt::QueuedConnection);
}

void TsInstance::setAllowCfgInRun(bool on)
{
	m_allowCfgInRun.store(on);
	if (!m_thread->isRunning())
	{
		QMutexLocker lock(&m_mutex);
		m_snap.allowCfgInRun = on;
		return;
	}
	QMetaObject::invokeMethod(this, [this, on]()
	{
		if (m_core != NULL)
		{
			const bool restart = m_coreThreaded && (m_coreThread != NULL);
			if (restart)
			{
				coreTaskStop();
			}
			m_core->init.allow_cfg_in_run = on ? 1u : 0u;
			if (restart && m_coreThread == NULL)
			{
				coreTaskStart();
			}
		}
		QMutexLocker lock(&m_mutex);
		m_snap.allowCfgInRun = on;
	}, Qt::QueuedConnection);
}

void TsInstance::setShowHeartbeatLog(bool on)
{
	m_uiShowHeartbeat.store(on);
}

QString TsInstance::coreDiagLogPath() const
{
	return QDir(m_def.nvmDir + QStringLiteral("_core"))
		.filePath(QStringLiteral("core_diag.log"));
}

void TsInstance::handleStatusRequest(const CmdFrame &frame)
{
	const uint8_t mode = (frame.payloadLen >= 1)
		? frame.payload[0]
		: (uint8_t)SIT_DBG_REQ_QUERY;

	{
		QMutexLocker lock(&m_mutex);
		m_snap.statusReqCount++;
	}

	if (mode == (uint8_t)SIT_DBG_REQ_START)
	{
		if (m_statusTimer == NULL)
		{
			m_statusTimer = new QTimer(this);
			m_statusTimer->setInterval(kStatusPeriodMs);
			connect(m_statusTimer, &QTimer::timeout, this, &TsInstance::onStatusTimer);
		}
		m_statusTimer->start();
		{
			QMutexLocker lock(&m_mutex);
			m_snap.statusPeriodic = true;
		}
		logText(QString::fromLocal8Bit("0x14 mode=1：周期上报已启动（%1 ms；TS12 再精化）")
				.arg(kStatusPeriodMs));
	}
	else if (mode == (uint8_t)SIT_DBG_REQ_STOP)
	{
		if (m_statusTimer != NULL)
		{
			m_statusTimer->stop();
		}
		{
			QMutexLocker lock(&m_mutex);
			m_snap.statusPeriodic = false;
		}
		logText(QString::fromLocal8Bit("0x14 mode=2：周期上报已停止"));
	}
	else if (mode != (uint8_t)SIT_DBG_REQ_QUERY)
	{
		logText(QString::fromLocal8Bit("0x14 请求 mode=%1 未定义，按单次查询处理").arg((int)mode));
	}

	/* mode 0/1/2 都立即回一帧（1 只是多启一个定时器） */
	sendStatusFrame(0, 1, 0);
}

void TsInstance::onStatusTimer()
{
	sendStatusFrame(0, 1, 0);
}

/* ------------------------------------------------------------------
 * 0x12 配置分片下发（TS05）
 * ------------------------------------------------------------------ */

void TsInstance::handleConfigFragment(const CmdFrame &frame)
{
	/* TS16：故障开关同步给 ConfigRx（两个对象都只在本线程用） */
	m_cfgRx.setCorruptMode(m_faults.corruptCfg.load());
	m_cfgRx.setHalfWrite(m_faults.nvmHalfWrite.load());

	CfgAckEvent acks[2];

	/* 1) 分片 ack 必须**先**发：上位机是停等，200 ms（A-5 可配）没 ack 就重发 */
	const int n = m_cfgRx.onFragment(frame.payload, frame.payloadLen, acks, 2);
	for (int i = 0; i < n; ++i)
	{
		sendCfgAck(acks[i]);
	}

	/* 2) 收齐才校验 + 落盘，再回整包 ack（顺序反了上位机还在 TX_SENDING，会丢弃 commit） */
	if (m_cfgRx.isComplete())
	{
		const uint32_t triesBefore = m_cfgRx.commitTries();
		CfgAckEvent ack;
		if (m_cfgRx.commit(&ack, 1) == 1)
		{
			sendCfgAck(ack);
			if (m_cfgRx.commitTries() != triesBefore)
			{
				/* 只在真正尝试过一次时记日志：重复末片触发的"重发 ack"不刷屏 */
				if (ack.result == (uint8_t)SIT_CFG_ACK_OK)
				{
					logText(QString::fromLocal8Bit("配置已落盘：seq=%1，%2 片，槽 %3（重启后生效）")
							.arg(ack.seq)
							.arg((int)m_cfgRx.fragCnt())
							.arg(QString(QChar(m_cfgRx.nvmActiveSlot()))));
				}
				else
				{
					logText(QString::fromLocal8Bit("配置落盘失败：result=%1（1 CRC / 2 版本 / 3 NVM 写 / 4 太大），seq=%2")
							.arg((int)ack.result).arg(ack.seq));
				}
			}
		}
	}

	refreshCfgSnapshot();
}

/* ------------------------------------------------------------------
 * 0x08 构型（TS13）
 * ------------------------------------------------------------------ */

void TsInstance::handleStructure(const CmdFrame &frame)
{
	/* 期望名单来自 TargetSim.xml 的 <ExpectedElf>；为空 = 全接受 */
	std::vector<std::string> expected;
	expected.reserve((size_t)m_def.expectedElf.size());
	for (int i = 0; i < m_def.expectedElf.size(); ++i)
	{
		expected.push_back(m_def.expectedElf.at(i).toStdString());
	}

	StructureResult r;
	std::string why;
	const std::string reply = handleStructureRequest(
		reinterpret_cast<const char *>(frame.payload), (size_t)frame.payloadLen,
		expected, r, &why);

	{
		QMutexLocker lock(&m_mutex);
		m_snap.configStatus = r.ok ? 1 : 2;
		m_snap.configElfCount = (uint8_t)(r.received.size() > 255u ? 255u : r.received.size());
	}

	/* 应答必须是纯 ASCII/UTF-8：上位机靠 contains("OK") 判成功 */
	replyText(frame, reply.c_str());

	/* 日志用中文（只进本机控制台，不上线）；名字本身是 ASCII */
	if (r.ok)
	{
		logText(QString::fromLocal8Bit("0x08 构型：%1 个 ELF 已核对通过（%2）")
				.arg((int)r.received.size())
				.arg(QString::fromStdString(joinNames(r.received))));
	}
	else if (!r.prefixOk)
	{
		logText(QString::fromLocal8Bit("0x08 构型失败：负载前缀不是 ELFStructure:（%1）")
				.arg(QString::fromLocal8Bit(why.c_str())));
	}
	else if (r.listEmpty)
	{
		logText(QString::fromLocal8Bit("0x08 构型失败：ELF 列表为空"));
	}
	else if (r.truncated)
	{
		logText(QString::fromLocal8Bit("0x08 构型失败：名字条数或长度超上限（收到 %1 条，上限 %2 条 / %3 字符）")
				.arg((int)r.received.size())
				.arg((int)kStructMaxNames)
				.arg((int)kStructMaxNameLen));
	}
	else
	{
		logText(QString::fromLocal8Bit("0x08 构型失败：%1 个 ELF 不在期望名单（%2）")
				.arg((int)r.unexpected.size())
				.arg(QString::fromStdString(joinNames(r.unexpected))));
	}
}

/* ------------------------------------------------------------------
 * 0x15 取消构型（U53）：清除当前构型状态，回复 "ELFUnstructure:OK"
 * ------------------------------------------------------------------ */

void TsInstance::handleCancelStructure(const CmdFrame &frame)
{
	{
		QMutexLocker lock(&m_mutex);
		m_snap.configStatus = 0;	/* 0 = 未配置/未构型 */
		m_snap.configElfCount = 0;
	}

	replyText(frame, "ELFUnstructure:OK");
	logText(QString::fromLocal8Bit("0x15 取消构型成功：已复位构型状态（未配置）"));
}

/* ------------------------------------------------------------------
 * 0x09 固化（TS14）：逐片写镜像 + 末片整包校验
 * ------------------------------------------------------------------ */

void TsInstance::handleSolidify(const CmdFrame &frame)
{
	std::string detail;
	const std::string reply = m_solidify.onFragment(
		frame.payload, (size_t)frame.payloadLen,
		(uint32_t)frame.pktNo, (uint32_t)frame.pktTotal, (uint32_t)frame.addr, &detail);

	/* 先回执再打日志：上位机是停等的，1 s 收不到就判超时 */
	replyText(frame, reply.c_str());
	publishSolidifyStats();

	const SolidifyStats &st = m_solidify.stats();

	if (reply == "success")
	{
		if (st.completed)
		{
			logText(QString::fromLocal8Bit("0x09 固化完成：%1 字节 / %2 片，crc32=0x%3（整包校验通过）")
					.arg(st.totalBytes).arg(st.fragments)
					.arg(st.crc32, 8, 16, QLatin1Char('0')));
		}
		else if (frame.pktNo == 0)
		{
			logText(QString::fromLocal8Bit("0x09 开始固化：%1 字节 / %2 片，基址 0x%3")
					.arg(st.totalBytes)
					.arg((int)frame.pktTotal)
					.arg((uint32_t)frame.addr, 8, 16, QLatin1Char('0')));
		}
		return;
	}

	logText(QString::fromLocal8Bit("0x09 固化失败：%1（片 %2/%3，基址 0x%4）")
			.arg(QString::fromLocal8Bit(detail.c_str()))
			.arg((uint32_t)frame.pktNo)
			.arg((uint32_t)frame.pktTotal)
			.arg((uint32_t)frame.addr, 8, 16, QLatin1Char('0')));
}

void TsInstance::handleAddrQuery(const CmdFrame &frame)
{
	const std::string text = m_solidify.buildAddrQueryText();

	replyText(frame, text.c_str());
	logText(QString::fromLocal8Bit("0x10 地址查询：回 \"%1\"（草案 v0，字段待飞控方冻结）")
			.arg(QString::fromStdString(text)));
}

void TsInstance::handleSpaceInfo(const CmdFrame &frame)
{
	const std::string text = m_solidify.buildSpaceInfoText();

	replyText(frame, text.c_str());
	logText(QString::fromLocal8Bit("0x11 空间信息：回 \"%1\"（草案 v0，字段待飞控方冻结）")
			.arg(QString::fromStdString(text)));
}

void TsInstance::publishSolidifyStats()
{
	const SolidifyStats st = m_solidify.stats();

	QMutexLocker lock(&m_mutex);
	m_snap.solFragments = st.fragments;
	m_snap.solTotalBytes = st.totalBytes;
	m_snap.solCrc32 = st.crc32;
	m_snap.solCompleted = st.completed;
	m_snap.solLastOk = st.lastOk;
}

void TsInstance::sendCfgAck(const CfgAckEvent &ack)
{
	/* TS16：noAck 三态：0=关 / -1=全部不回 / N=只丢第 N 片一次 */
	const int noAck = m_faults.noAck.load();
	if (noAck == kFaultNoAckAll)
	{
		{
			QMutexLocker lock(&m_mutex);
			m_snap.faultAcksDropped++;
		}
		logThrottled(QString::fromLocal8Bit("故障：丢弃 CfgAck（noAck=全部）"),
					 m_faultAckLogCount, 2, 50);
		return;
	}
	if (noAck > 0 && ack.fragIdx != (uint16_t)SIT_CFG_ACK_FRAG_COMMIT
		&& (int)ack.fragIdx + 1 == noAck)
	{
		m_faults.noAck.store(0);		/* 一次性：丢完即恢复，避免无限重传 */
		{
			QMutexLocker lock(&m_mutex);
			m_snap.faultAcksDropped++;
		}
		logText(QString::fromLocal8Bit("故障：已丢第 %1 片 CfgAck（一次性，已自动关闭）")
				.arg(noAck));
		return;
	}

	CfgAckEvent out = ack;
	if (m_faults.wrongSeq.load())
	{
		out.seq = ack.seq + 1;
	}

	/* TS16：延迟发送（允许乱序；单条延迟不影响实例线程） */
	const int delay = m_faults.ackDelayMs.load();
	if (delay > 0)
	{
		QTimer::singleShot(delay, this, [this, out]()
		{
			sendCfgAckNow(out);
		});
		return;
	}

	sendCfgAckNow(out);
}

void TsInstance::sendCfgAckNow(const CfgAckEvent &ack)
{
	uint8_t buf[kReplyBufLen];
	const size_t n = buildCfgAck(buf, sizeof(buf), ack.cpuId, ack.result,
								 ack.fragIdx, ack.seq);
	if (n == 0)
	{
		QMutexLocker lock(&m_mutex);
		m_snap.txDrop++;
		return;
	}

	logPacket(true, (uint16_t)SIT_CMD_CFG_ACK, buf, n, false);
	sendBytes(buf, n);
}

void TsInstance::refreshCfgSnapshot()
{
	QMutexLocker lock(&m_mutex);
	m_snap.pendingSeq = m_cfgRx.pendingSeq();
	m_snap.cfgFragRecv = m_cfgRx.fragRecvCount();
	m_snap.cfgFragCnt = m_cfgRx.fragCnt();
	m_snap.cfgCommits = m_cfgRx.commitCount();
	m_snap.cfgLastResult = m_cfgRx.lastResult();
	m_snap.faultCfgCorrupt = m_cfgRx.corruptCount();
	m_snap.faultCfgHalfWrite = m_cfgRx.halfWriteCount();
}

/* ------------------------------------------------------------------
 * 应答
 * ------------------------------------------------------------------ */

void TsInstance::replyText(const CmdFrame &frame, const char *text)
{
	const QByteArray payload(text);
	uint8_t buf[kReplyBufLen];

	const size_t n = buildCmdFrame(buf, sizeof(buf), frame.cmd, (uint16_t)m_def.cpuId,
								   frame.pktNo, frame.pktTotal, frame.addr,
								   reinterpret_cast<const uint8_t *>(payload.constData()),
								   (size_t)payload.size());
	if (n == 0)
	{
		{
			QMutexLocker lock(&m_mutex);
			m_snap.txDrop++;
		}
		logText(QString::fromLocal8Bit("组应答帧失败（cmd=0x%1，负载 %2 B）")
				.arg(hexByte(frame.cmd)).arg(payload.size()));
		return;
	}

	logPacket(true, frame.cmd, buf, n, false);
	sendBytes(buf, n);
}

void TsInstance::sendStatusFrame(uint32_t pktNo, uint32_t pktTotal, uint32_t addr)
{
	DbgStatus st;

	/* 核心模式下 0x14 一律由核心组帧（它才有 boot_seq / config_seq / 5 通道）。
	   宿主这份用的是 m_snap 的旧字段（boot=0、seq=0、bpLimit=8），一旦混发，
	   上位机只比 boot_seq，就会把 0→N 误判成"检测到重新上电"——现场已复现。 */
	if (m_coreMode)
	{
		return;
	}

	memset(&st, 0, sizeof(st));

	{
		QMutexLocker lock(&m_mutex);
		st.cpuId = m_def.cpuId;
		st.state = m_snap.state;
		st.flags = m_snap.flags;
		st.goState = m_snap.goState;
		st.bpUsed = m_snap.bpUsed;
		st.bpLimit = m_snap.bpLimit;
		st.unregMask = m_snap.unregMask;
		st.missMask = m_snap.missMask;
		st.bootSeq = m_snap.bootSeq;
		st.configSeq = m_snap.activeSeq;	/* 必须报 active，不能报 pending（TS05/TS06 判据） */
		st.cycleCounter = m_snap.cycleCounter;
		st.txDrop = (uint16_t)qMin<uint32_t>(m_snap.txDrop, 0xFFFFu);
	}

	uint8_t payload[kDbgStatusLen];
	const size_t plen = buildDbgStatus(payload, sizeof(payload), st);
	if (plen == 0)
	{
		QMutexLocker lock(&m_mutex);
		m_snap.txDrop++;
		return;
	}

	uint8_t buf[kReplyBufLen];
	const size_t n = buildCmdFrame(buf, sizeof(buf), (uint16_t)SIT_CMD_DEBUG_STATUS,
								   (uint16_t)m_def.cpuId, pktNo, pktTotal, addr,
								   payload, plen);
	if (n == 0)
	{
		QMutexLocker lock(&m_mutex);
		m_snap.txDrop++;
		return;
	}

	logPacket(true, (uint16_t)SIT_CMD_DEBUG_STATUS, buf, n, true);
	sendBytes(buf, n);
}

bool TsInstance::sendBytes(const uint8_t *data, size_t len)
{
	if (len == 0)
	{
		return false;
	}
	if (m_socket == NULL)
	{
		QMutexLocker lock(&m_mutex);
		m_snap.txDrop++;
		return false;
	}

	/* 应答复用组播：与 fake_target.py 同口径（不是单播回源），
	   上位机按「加入组 + 绑同端口」收，回源会因端口不同收不到 */
	const qint64 n = m_socket->writeDatagram(reinterpret_cast<const char *>(data),
											 (qint64)len, m_groupAddr, m_def.port);
	if (n != (qint64)len)
	{
		{
			QMutexLocker lock(&m_mutex);
			m_snap.txDrop++;
		}
		logThrottled(QString::fromLocal8Bit("发送失败（%1 B）：%2")
					 .arg((int)len).arg(m_socket->errorString()),
					 m_txDropLogCount, 3, 100);
		return false;
	}

	QMutexLocker lock(&m_mutex);
	m_snap.txFrames++;
	return true;
}

/* ------------------------------------------------------------------
 * 1 ms tick：本步只计数与量间隔，TS07 起推进 10 ms 控制周期
 * ------------------------------------------------------------------ */

/* ------------------------------------------------------------------
 * 1 ms tick → 10 ms 控制周期（TS07）
 *
 * 用「累计实际经过时间」推进，而不是数 10 个 tick：Windows 的 1 ms 定时器
 * 会被拉长到 1~15 ms，数 tick 会把周期误差放大成系统性偏差。
 * 落后 >3 拍时只跑一拍，其余计入 missedCycles（**不补跑**，避免雪崩）。
 * ------------------------------------------------------------------ */

void TsInstance::onTick()
{
	const qint64 gapUs = m_tickElapsed.nsecsElapsed() / 1000;
	m_tickElapsed.restart();

	/* TS19b-3b：独立线程模式下，本函数是**唯一**写 QUdpSocket 的地方。
	   核心线程组好的帧在这里落地（暂停/停机也要排，0x13 回执与状态帧
	   不因周期冻结而丢）。 */
	if (m_coreThreaded && m_core != NULL)
	{
		coreTxDrain();
	}

	/* TS16：bpLimit 变更轮询（1 ms 一次原子 load）。m_rt 是实例线程对象，
	   重登记只能在这里做；停机时也生效 */
	const int wantBp = m_faults.bpLimit.load();
	if (wantBp != m_appliedBpLimit)
	{
		m_appliedBpLimit = wantBp;
		m_bpLimit = wantBp;
		if (m_coreMode)
		{
			/* 核心的通道数在 early_init 登记时定型，运行中改不了；
			   记下来、下次上电生效（状态帧里的 registeredMask 才是真值）。
			   注意：不能在这里 return —— 本拍的控制周期还要照常跑。 */
			(void)plat_pc_set_dbgreg_count_ex(this, (uint8_t)wantBp);
			{
				QMutexLocker lock(&m_mutex);
				m_snap.faultBpChanges++;
			}
			logText(QString::fromLocal8Bit("故障：bpLimit → %1（核心模式：下次上电生效）")
					.arg(wantBp));
		}
		else
		{
			const bool applied = m_rt.setBpLimit(wantBp, m_localPoints);
			{
				QMutexLocker lock(&m_mutex);
				m_snap.faultBpChanges++;
			}
			publishRuntime();		/* bpUsed / unregMask / state 跟着重算 */
			logText(QString::fromLocal8Bit("故障：bpLimit → %1（%2）")
					.arg(wantBp)
					.arg(applied ? QString::fromLocal8Bit("已立即重登记")
								 : QString::fromLocal8Bit("配置未加载，下次上电生效")));
		}
	}

	bool running = false;
	const bool paused = m_paused.load();
	{
		QMutexLocker lock(&m_mutex);
		m_snap.tickCount++;
		m_snap.paused = paused;
		if (gapUs > 0 && (uint64_t)gapUs > (uint64_t)m_snap.maxTickGapUs)
		{
			m_snap.maxTickGapUs = (uint32_t)qMin<qint64>(gapUs, 0xFFFFFFFE);
		}
		running = m_snap.runEnabled;
	}

	/* TS17：UI「暂停」——冻结周期，状态帧/状态机照常 */
	if (paused)
	{
		m_sched.reset();
		if (m_coreMode)
		{
			/* TS19g-2（P1-4）：同线程暂停期间仍推进 udp_pump 与 0x14 周期上报 */
			if (!m_coreThreaded && m_core != NULL)
			{
				(void)sitdbg_task_poll(m_core);
			}
			corePublish();
			coreLogSummary();
			return;			/* 核心模式下 0x14 由核心自己发，宿主不补 */
		}
		publishSampleStats();
		publishWriteStats();
		publishWaveStats();
		flushStatusIfDirty();
		logStatusChanges();
		return;
	}

	if (!running)
	{
		m_sched.reset();		/* 停机期间不攒拍，避免恢复时爆发 */
		if (m_coreMode)
		{
			/* TS19g-2（P1-4）：同线程停机期间仍推进 udp_pump 与 0x14 周期上报 */
			if (!m_coreThreaded && m_core != NULL)
			{
				(void)sitdbg_task_poll(m_core);
			}
			corePublish();
			coreLogSummary();
			return;
		}
		publishSampleStats();
		publishWriteStats();
		publishWaveStats();
		flushStatusIfDirty();
		logStatusChanges();
		return;
	}

	const uint32_t n = m_sched.advance((gapUs > 0) ? (uint64_t)gapUs : 0u, (uint32_t)m_cycleMs);

	/* auto 模式的到点放行：放在周期循环**之外**，避免日志的堆分配混进单拍路径。
	   核心模式下放行判定在 sitdbg_task_poll 内（Q-48：先装 R3 再开闸）。 */
	if (!m_coreMode && n > 0 && maybeAutoGo())
	{
		logText(QString::fromLocal8Bit("GO：auto 到第 %1 拍，已自动放行").arg(m_autoGoCycle));
	}

	for (uint32_t i = 0; i < n; ++i)
	{
		runCycle();
	}

	/* 采集/写回/注入的统计与异常日志也放在周期循环之外：周期内只做内存读写。
	   核心模式下这些计数由核心快照派生，宿主的旧对象不再被驱动。 */
	if (m_coreMode)
	{
		corePublish();
		coreLogSummary();
		return;
	}

	publishSampleStats();
	logSampleAnomalies();
	publishWriteStats();
	logWriteAnomalies();
	publishWaveStats();
	logWaveAnomalies();

	/* 状态变化立即发（不等到下一个 1 s 周期），并记录降级变化 */
	flushStatusIfDirty();
	logStatusChanges();
}

bool TsInstance::maybeAutoGo()
{
	QMutexLocker lock(&m_mutex);
	if (m_snap.goActive || !m_snap.rtLoaded
		|| m_snap.goState != (uint8_t)SIT_DBG_GO_AUTO)
	{
		return false;
	}
	if (m_snap.cycleCounter < m_autoGoCycle)
	{
		return false;
	}
	m_snap.goActive = true;
	refreshStateLocked();
	return true;
}

void TsInstance::runCycle()
{
	if (m_coreMode)
	{
		coreCycle();
		return;
	}

	uint32_t cycle = 0;
	bool fireHooks = false;
	{
		QMutexLocker lock(&m_mutex);
		cycle = m_snap.cycleCounter;
		fireHooks = m_snap.goActive;	/* GO 未放行：控制律照跑，调试链路不回调 */
	}

	/* 前置段：先推进波形状态（注入值），再推进写回状态机。
	   两者都在控制律之前，对应 03 §4.5.2 的 post(k) → pre(k+1)。 */
	m_wave.prepare(cycle);
	m_wb.prepare(cycle, m_mem);

	m_law.step(cycle, m_mem, fireHooks);

	/* 后置段：每拍一帧。未 GO 不发数据帧（只发状态），与 03 §4.6 一致；
	   发送失败只 txDrop++，不重传、不补发积压包。 */
	if (fireHooks)
	{
		sendDataFrame();
	}

	/* 漏命中判定：本拍应命中却没命中的点，连续 N 拍即降级（单向）。
	   **只在 GO 放行时判定**：未放行时回调根本不跑，若照常计漏，
	   80 ms（8 拍）内所有点都会被误判成"降级"，这是最容易踩的假降级。 */
	uint16_t missMask = 0;
	uint16_t newlyDegraded = 0;
	if (fireHooks)
	{
		m_miss.endCycle(missMask, newlyDegraded);
	}
	else
	{
		m_miss.resetCounters();
	}

	const qint64 dtUs = m_cycleTimer.restart() / 1000;
	const uint32_t dt = (dtUs > 0 && dtUs < 0xFFFFFFFFLL) ? (uint32_t)dtUs : 0;

	QMutexLocker lock(&m_mutex);
	m_snap.missMask = missMask;
	m_snap.faultMissSuppressed = m_faultMissCount;
	if (newlyDegraded != 0)
	{
		m_snap.unregMask = (uint16_t)(m_snap.unregMask | newlyDegraded);
		refreshStateLocked();
	}
	m_snap.cycleCounter = cycle + 1;
	m_snap.cyclesRun = m_snap.cycleCounter;
	if (dt > 0)
	{
		m_snap.cycleLastUs = dt;
		if (m_snap.cycleMinUs == 0 || dt < m_snap.cycleMinUs)
		{
			m_snap.cycleMinUs = dt;
		}
		if (dt > m_snap.cycleMaxUs)
		{
			m_snap.cycleMaxUs = dt;
		}
	}
	for (int i = 0; i < 5; ++i)
	{
		m_snap.hitCount[i] = m_hitCounts[i];
	}
	m_snap.missedCycles = m_sched.missedCycles();

	/* TS17：变量值快照（仍持锁） */
	updateVarSnap();
}

void TsInstance::onPointHit(uint8_t ppId, uint32_t cycle)
{
	/* TS16：missPp 抑制该点命中 —— 不记命中、不喂 MissWatch，
	   让它按"连续缺失"累计；该点的采集/写回/注入同拍也不执行 */
	if (ppId < 32u && (m_faults.missPp.load() & (1u << ppId)) != 0)
	{
		++m_faultMissCount;
		logThrottled(QString::fromLocal8Bit("故障：抑制 PP%1 命中（missPp）").arg((int)ppId),
					 m_faultMissLogCount, 1, 500);
		return;
	}

	if (ppId < 5)
	{
		++m_hitCounts[ppId];
	}
	m_miss.onPointHit(ppId);

	/* TS08 采集 / TS09 写回 / TS10 注入 都挂在这个回调里，按各自的 ppId 分派：
	   注入(PP0) → 采集(PP1/PP3/PP4) → 写回(PP2)，与 03 §5.2 的分派表一致。 */
	m_wave.apply(ppId, cycle, m_mem);
	m_sampler.collect(ppId, m_mem);
	m_wb.apply(ppId, cycle, m_mem);
}

void TsInstance::pointHookThunk(void *ctx, uint8_t ppId, uint32_t cycle)
{
	TsInstance *self = static_cast<TsInstance *>(ctx);

	if (self == NULL)
	{
		return;
	}
	if (self->m_coreMode)
	{
		uint32_t pcAddr = 0u;
		bool hasAddr = false;

		if (self->m_core == NULL)
		{
			return;
		}
		/* TS19g-1（P0-5）：按硬件断点寄存器使能态门控 —— SAFE_MODE / bpLimit 不足 /
		   漏命中降级 / FAULT 关通道后不进钩子（TS19 §六无配置不中断）。 */
		for (size_t i = 0; i < self->m_localPoints.size(); ++i)
		{
			if (self->m_localPoints[i].id == ppId)
			{
				pcAddr = self->m_localPoints[i].addr;
				hasAddr = true;
				break;
			}
		}
		if (!hasAddr || ppId >= (uint8_t)SIT_PP_MAX
			|| self->m_core->disp.pp[ppId].registered == 0u
			|| plat_pc_is_addr_enabled(self, pcAddr) == 0)
		{
			return;
		}
		/* TS16/TS19g-1：核心模式接入 missPp —— 抑制该点命中，可现场验证 8 拍漏命中降级 */
		if (ppId < 32u && (self->m_faults.missPp.load() & (1u << ppId)) != 0u)
		{
			++self->m_faultMissCount;
			self->logThrottled(QString::fromLocal8Bit("故障：核心模式抑制 PP%1 命中（missPp）")
							   .arg((int)ppId),
							   self->m_faultMissLogCount, 1, 500);
			return;
		}
		/* 核心模式：拍号由核心的 cycle_counter 维护，宿主这个 cycle 只喂桩的
		   env（counter/sine），不能拿去做触发或区间比较（§2.13.3 结论 B）。 */
		(void)cycle;
		sitdbg_hook_entry_pc(self->m_core, ppId);
		return;
	}
	self->onPointHit(ppId, cycle);
}

void TsInstance::initControlLaw()
{
	std::string missing;
	const bool ready = m_law.init(m_mem, m_vars, missing);
	m_law.setPointHook(&TsInstance::pointHookThunk, this);

	memset(m_hitCounts, 0, sizeof(m_hitCounts));
	m_sched.reset();
	m_cycleTimer.start();

	{
		QMutexLocker lock(&m_mutex);
		m_snap.lawReady = ready;
		m_snap.cycleCounter = 0;
		m_snap.cyclesRun = 0;
		m_snap.missedCycles = 0;
		m_snap.cycleLastUs = 0;
		m_snap.cycleMinUs = 0;
		m_snap.cycleMaxUs = 0;
		memset(m_snap.hitCount, 0, sizeof(m_snap.hitCount));
	}

	if (ready)
	{
		logText(QString::fromLocal8Bit("控制律桩就绪：%1 个变量，周期 %2 ms，PP0~PP4 顺序执行")
				.arg((int)m_vars.size()).arg(m_cycleMs));
	}
	else
	{
		logText(QString::fromLocal8Bit("控制律桩缺变量：%1（按缺省值降级运行）")
				.arg(QString::fromLocal8Bit(missing.c_str())));
	}
}

/* ------------------------------------------------------------------
 * 采集装配与统计（TS08）
 * ------------------------------------------------------------------ */

void TsInstance::initSampler()
{
	const RuntimeConfig &cfg = m_rt.config();
	m_sampler.configure(cfg.samples, m_def.cpuId, (uint32_t)Runtime::kSlotCapacity);

	m_lastLogUnmapped = 0;
	m_lastLogSlotErr = 0;
	m_lastLogBadWidth = 0;
	m_lastLogCrossGroup = 0;
	m_sampleLogCount = 0;

	publishSampleStats();

	if (!m_rt.loaded())
	{
		return;		/* SAFE_MODE：没有运行配置，采集表为空 */
	}

	const SampleStats &st = m_sampler.stats();
	logText(QString::fromLocal8Bit("采集装配：%1 条，占 %2 槽；PP 分布 0:%3 1:%4 2:%5 3:%6 4:%7")
			.arg(st.entries)
			.arg(m_sampler.slotCount())
			.arg(m_sampler.entriesAt(0))
			.arg(m_sampler.entriesAt(1))
			.arg(m_sampler.entriesAt(2))
			.arg(m_sampler.entriesAt(3))
			.arg(m_sampler.entriesAt(4)));

	if (st.wrongCpu != 0 || st.slotErr != 0 || st.badWidth != 0 || st.badType != 0
		|| st.badPp != 0 || st.crossGroup != 0)
	{
		logText(QString::fromLocal8Bit(
			"采集装配异常：cpuId 不符 %1、槽位越界 %2、宽度非法 %3、聚合类型 %4、ppId 越界 %5、跨组 %6"
			"（前五项已丢弃，跨组仅告警；聚合类型 = 整块数组/结构体，规则只允许单个元素）")
			.arg(st.wrongCpu).arg(st.slotErr).arg(st.badWidth).arg(st.badType)
			.arg(st.badPp).arg(st.crossGroup));
	}
}

void TsInstance::publishSampleStats()
{
	const SampleStats st = m_sampler.stats();

	QMutexLocker lock(&m_mutex);
	m_snap.sampleEntries = st.entries;
	m_snap.sampleRuns = st.runs;
	m_snap.sampleUnmapped = st.unmapped;
	m_snap.sampleSlotErr = st.slotErr;
	m_snap.sampleBadWidth = st.badWidth;
	m_snap.sampleBadPp = st.badPp;
	m_snap.sampleCrossGroup = st.crossGroup;
}

void TsInstance::logSampleAnomalies()
{
	const SampleStats &st = m_sampler.stats();
	if (st.unmapped == m_lastLogUnmapped
		&& st.slotErr == m_lastLogSlotErr
		&& st.badWidth == m_lastLogBadWidth
		&& st.crossGroup == m_lastLogCrossGroup)
	{
		return;
	}

	/* 限流：首次立即报，之后每秒一条（tick=1 ms）。计数一直在累加，
	   日志不做逐拍输出——周期路径不许分配，也不能把界面刷死。 */
	++m_sampleLogCount;
	if (m_sampleLogCount != 1 && (m_sampleLogCount % 1000) != 0)
	{
		return;
	}

	m_lastLogUnmapped = st.unmapped;
	m_lastLogSlotErr = st.slotErr;
	m_lastLogBadWidth = st.badWidth;
	m_lastLogCrossGroup = st.crossGroup;

	logText(QString::fromLocal8Bit(
		"采集异常：未映射 %1、槽位越界 %2、宽度非法 %3、跨组 %4（已累计，非单拍）")
		.arg(st.unmapped).arg(st.slotErr).arg(st.badWidth).arg(st.crossGroup));
}

/* ------------------------------------------------------------------
 * 写回装配与统计（TS09）
 * ------------------------------------------------------------------ */

void TsInstance::initWriteback()
{
	const RuntimeConfig &cfg = m_rt.config();
	m_wb.configure(cfg.writes, (uint32_t)kWriteSlotCapacity);

	m_lastLogWriteErr = 0;
	m_writeLogCount = 0;

	publishWriteStats();

	if (!m_rt.loaded())
	{
		return;		/* SAFE_MODE：没有运行配置，写回表为空 */
	}

	const WriteStats &st = m_wb.stats();
	if (st.entries != 0 || st.badWidth != 0 || st.badRange != 0
		|| st.wrapErr != 0 || st.slotDup != 0)
	{
		logText(QString::fromLocal8Bit("写回装配：%1 条；丢弃 宽度 %2 / 区间 %3 / slot 越界 %4 / slot 重复 %5")
				.arg(st.entries).arg(st.badWidth).arg(st.badRange)
				.arg(st.wrapErr).arg(st.slotDup));
	}
}

void TsInstance::publishWriteStats()
{
	const WriteStats st = m_wb.stats();

	QMutexLocker lock(&m_mutex);
	m_snap.writeEntries = st.entries;
	m_snap.writeWrites = st.writes;
	m_snap.writeRestores = st.restores;
	m_snap.writeWrapErr = st.wrapErr;
	m_snap.writeBadCfg = st.badWidth + st.badRange + st.slotDup;
	m_snap.writeUnmapped = st.unmapped;
}

void TsInstance::logWriteAnomalies()
{
	const WriteStats &st = m_wb.stats();
	const uint32_t errs = st.badWidth + st.badRange + st.slotDup + st.wrapErr + st.unmapped;
	if (errs == m_lastLogWriteErr)
	{
		return;
	}

	/* 与采集同口径：首次立即报，之后每秒一条 */
	++m_writeLogCount;
	if (m_writeLogCount != 1 && (m_writeLogCount % 1000) != 0)
	{
		return;
	}

	m_lastLogWriteErr = errs;
	logText(QString::fromLocal8Bit(
		"写回异常：宽度非法 %1、区间反了 %2、slot 越界 %3、slot 重复 %4、未映射 %5（已累计）")
		.arg(st.badWidth).arg(st.badRange).arg(st.wrapErr)
		.arg(st.slotDup).arg(st.unmapped));
}

/* ------------------------------------------------------------------
 * 波形注入装配与统计（TS10）
 * ------------------------------------------------------------------ */

void TsInstance::initWave()
{
	const RuntimeConfig &cfg = m_rt.config();
	m_wave.configure(cfg.waves, m_cycleMs, (uint32_t)kWaveSlotCapacity);

	m_lastLogWaveErr = 0;
	m_waveLogCount = 0;

	publishWaveStats();

	if (!m_rt.loaded())
	{
		return;		/* SAFE_MODE：没有运行配置，注入表为空 */
	}

	const WaveStats &st = m_wave.stats();
	if (st.entries != 0 || st.badType != 0 || st.badFreq != 0
		|| st.badRange != 0 || st.badMode != 0 || st.wrapErr != 0 || st.slotDup != 0)
	{
		logText(QString::fromLocal8Bit(
			"波形装配：%1 条；丢弃 类型 %2 / 频率 %3 / 区间 %4 / 注入方式 %5 / slot 越界 %6 / slot 重复 %7")
			.arg(st.entries).arg(st.badType).arg(st.badFreq).arg(st.badRange)
			.arg(st.badMode).arg(st.wrapErr).arg(st.slotDup));
	}
}

void TsInstance::publishWaveStats()
{
	const WaveStats st = m_wave.stats();

	QMutexLocker lock(&m_mutex);
	m_snap.waveEntries = st.entries;
	m_snap.waveApplied = st.applied;
	m_snap.waveBadCfg = st.badType + st.badFreq + st.badRange + st.badMode
		+ st.wrapErr + st.slotDup;
	m_snap.waveUnmapped = st.unmapped;
}

void TsInstance::logWaveAnomalies()
{
	const WaveStats &st = m_wave.stats();
	const uint32_t errs = st.badType + st.badFreq + st.badRange + st.badMode
		+ st.wrapErr + st.slotDup + st.unmapped;
	if (errs == m_lastLogWaveErr)
	{
		return;
	}

	++m_waveLogCount;
	if (m_waveLogCount != 1 && (m_waveLogCount % 1000) != 0)
	{
		return;
	}

	m_lastLogWaveErr = errs;
	logText(QString::fromLocal8Bit(
		"波形异常：类型 %1、频率 %2、区间 %3、注入方式 %4、slot 越界 %5、slot 重复 %6、未映射 %7（已累计）")
		.arg(st.badType).arg(st.badFreq).arg(st.badRange).arg(st.badMode)
		.arg(st.wrapErr).arg(st.slotDup).arg(st.unmapped));
}

/* ------------------------------------------------------------------
 * 回传组帧（TS11）
 * ------------------------------------------------------------------ */

void TsInstance::initTx()
{
	m_tx.configure(m_rt.plan(), m_rt.activeSeq());

	{
		QMutexLocker lock(&m_mutex);
		m_snap.txDataFrames = 0;
		m_snap.txIncompleteFrames = 0;
		m_snap.txPktSeq = 0;
	}

	if (m_rt.loaded() && m_tx.groupCount() > 0)
	{
		logText(QString::fromLocal8Bit("回传：%1 组（每组最多 %2 槽），activeSeq=%3，flags.bit7=%4")
				.arg((int)m_tx.groupCount())
				.arg((int)kTxSlotsPerPkt)
				.arg(m_rt.activeSeq())
				.arg((m_rt.activeSeq() & 1u) != 0 ? 1 : 0));
	}
}

/* xorshift32：周期路径不用 rand()（可能带锁），也不追求统计质量 */
uint32_t TsInstance::nextFaultRand()
{
	uint32_t x = m_faultRng;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	m_faultRng = (x != 0) ? x : 0x9E3779B9u;
	return m_faultRng;
}

/* TS17：报文日志。periodic=true 的帧（TxFrame/状态帧）只在"详细"开启时记 */
void TsInstance::logPacket(bool tx, uint16_t cmd, const uint8_t *data, size_t len, bool periodic)
{
	if (!m_packetLog.load())
	{
		return;
	}
	if (periodic && !m_packetDetail.load())
	{
		return;
	}
	if (data == NULL)
	{
		len = 0;
	}

	QString hex;
	const size_t n = (len < 24u) ? len : 24u;
	for (size_t i = 0; i < n; ++i)
	{
		if (i != 0)
		{
			hex += QLatin1Char(' ');
		}
		hex += QString::fromLatin1("%1").arg((int)data[i], 2, 16, QLatin1Char('0')).toUpper();
	}
	if (len > n)
	{
		hex += QString::fromLatin1(" ...");
	}

	emit packetLine((int)m_def.cpuId, tx, cmd, (int)len, hex);
}

/* TS17：每拍更新变量原始值。调用方持 m_mutex。
   只读已映射页，避免把"地址写错"算进 Memory::unmappedReads。 */
void TsInstance::updateVarSnap()
{
	const qint64 now = m_uptime.elapsed();
	const int n = qMin(m_varWatchCount, m_watchMeta.size());

	for (int i = 0; i < n; ++i)
	{
		const WatchMeta &wm = m_watchMeta.at(i);
		VarValueSnap &s = m_varSnap[i];

		const uint32_t last = wm.addr + ((wm.width > 0u) ? (uint32_t)wm.width - 1u : 0u);
		if (!m_mem.isMapped(wm.addr) || !m_mem.isMapped(last))
		{
			s.valid = false;
			continue;
		}

		uint8_t buf[8];
		memset(buf, 0, sizeof(buf));
		const size_t w = (wm.width <= 8u) ? (size_t)wm.width : 8u;
		if (w > 0 && !m_mem.readMapped(wm.addr, buf, w))
		{
			s.valid = false;
			continue;
		}

		if (!s.valid || memcmp(s.raw, buf, w) != 0)
		{
			memcpy(s.raw, buf, w);
			if (w < 8)
			{
				memset(s.raw + w, 0, 8 - w);
			}
			m_varChangedAt[i] = now;
		}
		s.valid = true;
		s.type = wm.type;
		s.width = wm.width;
	}
}

void TsInstance::sendDataFrame()
{
	/* SAFE_MODE（没加载到有效配置）不发数据帧，只发状态帧（03 §4.6） */
	if (!m_rt.loaded())
	{
		return;
	}

	/* TS16：stopTxAfterSec —— 开关值变化即重新计时；到点只停数据帧 */
	const int stopSec = m_faults.stopTxAfterSec.load();
	if (stopSec != m_stopTxSec)
	{
		m_stopTxSec = stopSec;
		m_stopTxStartMs = (stopSec > 0) ? m_uptime.elapsed() : -1;
		if (m_stopTxActive)
		{
			m_stopTxActive = false;
			QMutexLocker lock(&m_mutex);
			m_snap.faultTxStopped = false;
		}
		if (stopSec <= 0)
		{
			logText(QString::fromLocal8Bit("故障：stopTxAfterSec 关闭，恢复数据帧"));
		}
	}
	if (stopSec > 0 && m_stopTxStartMs >= 0
		&& m_uptime.elapsed() - m_stopTxStartMs >= (qint64)stopSec * 1000)
	{
		if (!m_stopTxActive)
		{
			m_stopTxActive = true;
			{
				QMutexLocker lock(&m_mutex);
				m_snap.faultTxStopped = true;
			}
			logText(QString::fromLocal8Bit(
				"故障：stopTxAfterSec=%1 到点，停发数据帧（状态帧继续）").arg(stopSec));
		}
		return;
	}

	/* TS16：dropRate 只丢 TxFrame，每帧独立随机 */
	const int dropPct = m_faults.dropRate.load();
	if (dropPct > 0 && (int)(nextFaultRand() % 100u) < dropPct)
	{
		{
			QMutexLocker lock(&m_mutex);
			m_snap.faultTxDropped++;
		}
		logThrottled(QString::fromLocal8Bit("故障：丢弃 TxFrame（dropRate=%1%）").arg(dropPct),
					 m_faultDropLogCount, 2, 200);
		return;
	}

	uint8_t buf[kTxFrameMaxLen];

	const size_t n = m_tx.nextFrame(buf, sizeof(buf),
									m_sampler.slotValues(), m_sampler.slotCount(),
									m_rt.degraded());
	if (n == 0)
	{
		return;		/* 无组表 / 组帧失败：不发；计数在 TxStream 里 */
	}

	logPacket(true, (uint16_t)SIT_HEAD_TX_FRAME, buf, n, true);

	if (!sendBytes(buf, n))
	{
		return;		/* txDrop 已由 sendBytes 计数；不重传 */
	}

	QMutexLocker lock(&m_mutex);
	m_snap.txDataFrames++;
	m_snap.txPktSeq = m_tx.pktSeq();
	if ((buf[5] & (uint8_t)SIT_TXF_INCOMPLETE) != 0)
	{
		m_snap.txIncompleteFrames++;
	}
}

void TsInstance::flushStatusIfDirty()
{
	bool dirty = false;
	{
		QMutexLocker lock(&m_mutex);
		dirty = m_statusDirty;
		m_statusDirty = false;
	}

	if (!dirty || m_socket == NULL)
	{
		return;		/* 还没 bind 成功：等下次变化或 0x14 查询 */
	}

	/* 状态变化立即补发一帧（mode=0 语义，不影响周期上报定时器） */
	sendStatusFrame(0, 1, 0);
}

void TsInstance::logStatusChanges()
{
	uint8_t state = 0;
	uint16_t unreg = 0;
	uint16_t miss = 0;
	{
		QMutexLocker lock(&m_mutex);
		state = m_snap.state;
		unreg = m_snap.unregMask;
		miss = m_snap.missMask;
	}

	if (state == m_lastLogState && unreg == m_lastLogUnregMask)
	{
		return;
	}

	m_lastLogState = state;
	m_lastLogUnregMask = unreg;
	logText(QString::fromLocal8Bit("状态变化：state=%1，unregMask=0x%2，本拍漏点 0x%3")
			.arg((int)state)
			.arg((int)unreg, 4, 16, QLatin1Char('0'))
			.arg((int)miss, 4, 16, QLatin1Char('0')));
}

/* ------------------------------------------------------------------
 * 日志：跨线程走信号；同类错误限流，避免刷爆界面
 * ------------------------------------------------------------------ */

void TsInstance::logText(const QString &text)
{
	emit logLine((int)m_def.cpuId, text);
}

void TsInstance::logThrottled(const QString &text, uint32_t &counter,
							  uint32_t firstN, uint32_t everyN)
{
	++counter;
	if (counter <= firstN || (everyN > 0 && (counter % everyN) == 0))
	{
		logText(text);
	}
}

} /* namespace ts */
