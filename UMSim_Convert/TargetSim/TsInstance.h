#ifndef TS_INSTANCE_H
#define TS_INSTANCE_H

/*
 * TsInstance.h —— 单个目标机实例的会话层（TS04）
 *
 * 一个实例 = 一个 CPU：独立线程、独立 QUdpSocket、独立 1 ms 定时器、独立统计。
 * UI 线程只调 start() / stop() / snapshot()，**不碰 socket**（04 号文同类纪律）。
 *
 * 约束：
 *  1) 本文件含 Q_OBJECT，**不得** include proto_def.h / crc16.h：
 *     本工程 moc 命令行没有 ..\shared\proto 的 include 路径（04 号文 D3）。
 *     协议常量只在 TsInstance.cpp 里引用；TsProtocol.h 可以包含（它自身不依赖 proto_def.h）。
 *  2) 回环：实例自己发出的 0x44AA 应答经组播回环会回到本端口，属正常现象，
 *     必须先判帧头再分派，否则「自己的应答被当成命令再回一次」。
 *  3) 本步只做「会话 + 命令路由 + 状态帧」。配置/采集/写回/注入/控制律分别由
 *     TS05~TS12 接入；本类只留接口位（snapshot 里的 pendingSeq/cycleCounter 等）。
 */

#include <QObject>
#include <QString>
#include <QVector>
#include <QHostAddress>
#include <QElapsedTimer>
#include <QMutex>
#include <stdint.h>
#include <atomic>
#include <vector>

#include "TsSimConfig.h"
#include "TsProtocol.h"
#include "TsConfigRx.h"
#include "TsRuntime.h"
#include "TsMemory.h"
#include "TsControlLaw.h"
#include "TsSampling.h"
#include "TsWriteback.h"
#include "TsWave.h"
#include "TsTxStream.h"
#include "TsStatus.h"
#include "TsSolidify.h"
#include "TsFaults.h"
#include "TsNvm.h"

class QThread;
class QUdpSocket;
class QTimer;

/* TS19b-3：sitdbg 核心上下文，定义在 shared/sitdbg/include/sitdbg_ctx.h。
   这里只前置声明并持指针 —— 该头间接带 proto_def.h，本头有 Q_OBJECT，
   moc 没有那条 include 路径（04 D3）。 */
struct sitdbg_ctx;

/* 平台桥表（plat_pc_host_t 的底层结构）：只在 .cpp 里定义，头文件只要
   一个不完整类型即可声明返回它的函数。 */
struct plat_pc_host_s;

namespace ts
{

/* ------------------------------------------------------------------
 * 变量监视（TS17）：一个变量最近一次的原始值
 *
 * raw 是目标机字节序（大端）的前 8 字节；更宽的 array/struct 只显示前缀。
 * ageMs 由 varValues() 现算：0xFFFFFFFF = 尚未成功读取/从未变化。
 * ------------------------------------------------------------------ */
struct VarValueSnap
{
	bool     valid;
	uint8_t  type;
	uint8_t  width;
	uint8_t  raw[8];
	uint32_t ageMs;

	VarValueSnap();
};

/* U2：变量监视行（包含固有变量与配置中自动发现的外部 ELF 变量） */
struct VarWatchRow
{
	QString      name;
	QString      driver;
	uint32_t     addr;
	uint8_t      type;
	uint8_t      width;
	bool         isDynamic;
	VarValueSnap snap;

	VarWatchRow();
};

/* ------------------------------------------------------------------
 * 实例快照：UI 每 500 ms 取一份值，跨线程只传值，不传指针
 * ------------------------------------------------------------------ */
struct InstanceSnapshot
{
	uint8_t  cpuId;
	uint16_t port;

	bool     threadRunning;		/* 实例线程在跑（由 isRunning() 现算，不存状态） */
	bool     netOk;				/* bind + join 成功 */
	bool     goActive;			/* 0x01 已放行 */
	bool     runEnabled;		/* 控制律运行使能（0x02/0x04 清） */
	bool     paused;			/* TS17：UI「暂停」——周期冻结，GO/状态不变 */
	bool     statusPeriodic;	/* 0x14 mode=1 已启周期上报 */

	uint8_t  state;				/* sit_dbg_state_t */
	uint8_t  goState;			/* sit_dbg_go_* */
	uint8_t  flags;				/* sit_dbg_flag_t 组合（TS06 起按运行态算） */
	uint8_t  bpUsed;			/* 已登记断点数（TS06 起为真值） */
	uint8_t  bpLimit;

	uint32_t bootSeq;			/* 本次上电序号（boot.seq，TS06） */
	uint32_t activeSeq;			/* 当前生效配置序号（上电加载的那个） */
	uint32_t pendingSeq;		/* 已落盘未生效（TS05） */

	/* 运行态（TS06） */
	bool     powered;			/* 已执行过至少一次上电流程 */
	bool     rtLoaded;			/* 上电成功加载到有效配置 */
	char     cfgSlot;			/* 从哪个槽加载：'a'/'b'/0 */
	uint16_t unregMask;			/* 未登记的已启用程序点（bit=ppId） */
	uint16_t registeredMask;	/* U1：已登记的程序点掩码（bit=ppId） */
	uint16_t missMask;			/* 周期内漏掉的点（TS07 起统计） */
	uint32_t addrMismatch;		/* 地址与本地点表不符的点数 */
	uint32_t corePreErr;		/* U1：前置段迟到计数 */
	uint32_t coreHookErr;		/* U1：钩子异常计数 */
	uint32_t coreHookViol;		/* U1：钩子违禁监测计数 */
	uint8_t  coreState;			/* U1：sitdbg_state_t 原值 */
	bool     allowCfgInRun;		/* U1：仿真允许运行中下发开关 */
	uint32_t sampleRejected;	/* 被丢弃的采集条目数（cpu/宽度/容量/冲突） */
	uint16_t rtGroups;			/* 组表组数 */
	uint32_t rtSlots;			/* 占用槽位数（maxEnd） */
	uint32_t cycleCounter;		/* TS07 起每拍 +1 */
	uint32_t varSchemaVersion;	/* U2：监视表结构版本号（上电/切驱动时递增） */
	uint32_t dynVarCount;		/* U2：已自动装配的动态 ELF 变量数 */
	bool     forceAllCyclic;	/* U2：是否强制固有桩变量也走三循环 */

	/* 采集执行（TS08） */
	uint32_t sampleEntries;		/* 参与采集的条目（本机、字段合法） */
	uint32_t sampleRuns;		/* 实际采集成功的条目次数 */
	uint32_t sampleUnmapped;	/* 地址未映射（读 0）的次数 */
	uint32_t sampleSlotErr;		/* slot+need 超容量（配置期丢弃） */
	uint32_t sampleBadWidth;	/* width=0 或超 56 B */
	uint32_t sampleBadPp;		/* ppId >= 16（无可命中的程序点） */
	uint32_t sampleCrossGroup;	/* 变量跨两个回传组（仅校验，不丢弃） */

	/* 写回执行（TS09） */
	uint32_t writeEntries;		/* 参与写回的条目 */
	uint32_t writeWrites;		/* 实际写目标值的次数 */
	uint32_t writeRestores;		/* 恢复 shadow 的次数 */
	uint32_t writeWrapErr;		/* slot 越界（条目丢弃） */
	uint32_t writeBadCfg;		/* 宽度非法 + 区间反了 + slot 重复 */
	uint32_t writeUnmapped;		/* 目标地址页面未映射（读 shadow 或写目标） */

	/* 波形注入（TS10） */
	uint32_t waveEntries;		/* 参与注入的条目 */
	uint32_t waveApplied;		/* 实际写入次数 */
	uint32_t waveBadCfg;		/* 类型/频率/区间/注入方式/slot 非法（合计） */
	uint32_t waveUnmapped;		/* 目标地址页面未映射 */

	/* 回传组帧（TS11） */
	uint32_t txDataFrames;		/* 发出的 TxFrame 数（成功写入 socket 的） */
	uint32_t txIncompleteFrames;/* 其中带 INCOMPLETE 位的帧数 */
	uint16_t txPktSeq;			/* 下一帧将使用的包号 */

	uint32_t rxDatagrams;		/* 收到的 UDP 报文总数（含非法帧/错号） */
	uint32_t rxCommands;		/* 通过校验且 CPU 号正确的命令帧 */
	uint32_t txFrames;			/* 成功发出的帧 */
	uint32_t unknownCmd;		/* 未定义命令字 */
	uint32_t wrongCpu;			/* CPU 号不是本机的命令 */
	uint32_t parseErrors;		/* 帧头/长度/校验/帧尾错 */
	uint32_t ignoredAcks;		/* 自身 0x44AA 应答回环，正常但需可见 */
	uint32_t txDrop;			/* 发送失败 */
	uint32_t statusReqCount;	/* 0x14 请求次数 */

	bool     cfgReady;			/* NVM 目录可用（open 成功） */
	uint16_t cfgFragRecv;		/* 本次下发已收片数 */
	uint16_t cfgFragCnt;		/* 本次下发总片数（0 = 没有进行中的下发） */
	uint32_t cfgCommits;		/* 成功提交次数 */
	uint8_t  cfgLastResult;		/* 最近一次整包回执的 result */

	uint64_t tickCount;			/* 1 ms 定时器触发次数（TS07 起驱动控制周期） */
	uint32_t maxTickGapUs;		/* 相邻 tick 最大间隔（us），只记录不承诺精度 */
	uint32_t lastRxAgeMs;		/* 距最近一帧的毫秒数；从未收过 = 0xFFFFFFFF */

	/* 控制周期（TS07） */
	uint32_t cyclesRun;			/* 已执行拍数（= cycleCounter，另给一份便于 UI 显示） */
	uint32_t missedCycles;		/* 落后 >3 拍时丢弃的拍数（不补跑） */
	uint32_t cycleLastUs;		/* 最近一拍的实际间隔 */
	uint32_t cycleMinUs;
	uint32_t cycleMaxUs;
	uint32_t hitCount[5];		/* 各程序点回调次数（PP0~PP4） */
	bool     lawReady;			/* 控制律桩绑定完整（5 个变量都在） */

	/* 构型（TS13）：0 = 未收到 0x08，1 = 成功，2 = 失败 */
	uint8_t  configStatus;
	uint8_t  configElfCount;	/* 最近一次请求里的 ELF 名字个数 */

	/* 固化（TS14） */
	uint32_t solFragments;		/* 已写片数 */
	uint32_t solTotalBytes;		/* 本次映像总字节数 */
	uint32_t solCrc32;			/* 末片整包校验的 CRC32 */
	bool     solCompleted;		/* 本次映像是否已完整校验 */
	bool     solLastOk;			/* 最近一片是否成功 */

	/* 虚拟 DI（TS15）：值由 UI 线程投递，实例线程执行后回填 */
	bool     diGse;				/* 本 FCC 的 GSE 总门（高=有效） */
	bool     diFlashWrEn;		/* 写使能有效值（GSE && FLASH_WR_EN） */
	uint8_t  diLastAction;		/* 最近一次 DI 动作（ts::DiAction；0 = 无） */
	uint32_t diActions;			/* 累计 DI 动作数（含被忽略之外的已执行动作） */

	/* 故障注入（TS16） */
	uint32_t faultTxDropped;	/* dropRate 丢掉的数据帧 */
	bool     faultTxStopped;	/* stopTxAfterSec 已到点 */
	uint32_t faultAcksDropped;	/* noAck 丢掉的 CfgAck */
	uint32_t faultMissSuppressed;	/* missPp 抑制的命中次数 */
	uint32_t faultBpChanges;	/* bpLimit 变更次数 */
	uint32_t faultCfgCorrupt;	/* corruptCfg 实际损坏次数 */
	uint32_t faultCfgHalfWrite;	/* nvmHalfWrite 实际半写次数 */

	InstanceSnapshot();
};

/* ------------------------------------------------------------------
 * 实例
 * ------------------------------------------------------------------ */
class TsInstance : public QObject
{
	Q_OBJECT

public:
	/* **不能有 parent**：Qt 禁止 moveToThread 带 parent 的对象。
	   生命周期由持有者显式 delete（UMSim_Convert::rebuildInstances）。
	   localPoints = 本机程序点表（来自 TargetSim.xml），用于上电时的地址门禁；
	   vars / cycleMs = 变量表与控制周期（TS07 起驱动控制律桩）。 */
	TsInstance(const SimInstanceDef &def, const QString &group,
			   const std::vector<LocalPoint> &localPoints,
			   const std::vector<SimVar> &vars, int cycleMs);
	~TsInstance();

	const SimInstanceDef &def() const { return m_def; }
	InstanceSnapshot snapshot() const;
	bool isRunning() const;

	/* 启停：可在 UI 线程反复调用；stop() 阻塞到实例线程收尾完成 */
	void start();
	void stop();

	/* 清 NVM（界面「清 NVM」按钮）：投递到实例线程执行，不影响当前运行态 */
	void clearNvm();

	/* 重新上电（界面「上电」按钮）：重读 A/B、boot.seq+1、重登记断点 */
	void powerOn();

	/* 虚拟 DI（TS15）：**可在 UI 线程调用**，内部投递到实例线程执行。
	   gse / writeEnabled = 该 FCC 当前的总门与写使能有效值（DiscreteBank 计算）；
	   action = ts::DiAction（0=无动作）。写使能每次都会同步到 SolidifySink，
	   所以 GSE 落下即使没有动作，0x09 也会立刻被门禁拦住。 */
	void applyDiscrete(bool gse, bool writeEnabled, uint8_t action);

	/* 故障注入（TS16）：可在 UI 线程调用；只写原子量，实例线程在下一拍/下一帧读取。
	   bpLimit 由实例线程轮询后重登记（1 ms 内生效），这里不直接碰 m_rt。 */
	void applyFaults(int dropRatePct, int stopTxSec, int corruptMode, int bpLimitVal,
					 uint32_t missMask, bool halfWrite, int noAckMode, bool wrongSeqOn,
					 int ackDelayMs);
	void resetFaults();

	/* 变量监视（TS17/U2）：返回每个变量最近一次原始值或完整监视行 */
	QVector<VarValueSnap> varValues() const;
	QVector<VarWatchRow> varWatchRows() const;
	int varCount() const { return m_varWatchCount; }
	void setForceAllCyclic(bool on);

	/* 报文日志（TS17）：detail=false 只记命令帧；true 才记周期 TxFrame/状态帧 */
	void setPacketLog(bool enabled, bool detail);

	/* 暂停（TS17，仿真便利）：冻结控制周期，不动 GO/runEnabled/状态 */
	void setPaused(bool on);

	/* U1：核心停机/恢复、运行中下发便捷开关、心跳日志过滤与诊断文件定位 */
	void stopCore();
	void resumeCore();
	void setAllowCfgInRun(bool on);
	void setShowHeartbeatLog(bool on);
	QString coreDiagLogPath() const;

	/* 组播组地址单一出处：与上位机 configs/ConfigInfo.xml:12、
	   configs/Multicast_Configs.xml:4、UDPSettingInfo.xml:5 的 225.0.1.7 一致。
	   业务代码不要再写一份字面量。 */
	static QString defaultMulticastGroup();

signals:
	/* 跨线程日志：接收方在 UI 线程，Qt 自动排队 */
	void logLine(int cpuId, const QString &text);

	/* 报文日志（TS17）：hex 只给前 24 字节，len 是整帧长度 */
	void packetLine(int cpuId, bool tx, uint16_t cmd, int len, const QString &hex);

private slots:
	void onThreadStarted();
	void onThreadStopped();
	void onReadyRead();
	void onTick();
	void onStatusTimer();
	void doClearNvm();
	void doPowerOn();
	void doApplyDiscrete(bool gse, bool writeEnabled, uint8_t action);	/* TS15：实例线程内执行 */

private:
	/* 运行控制（TS15）：0x01~0x04 与 DI 动作共用，避免两套语义 */
	void doGoInternal();
	void doStopInternal();
	void doResetInternal();
	bool doFailResetInternal();		/* true = 确实清了 FAULT */

	void handleDatagram(const QByteArray &datagram);
	void handleFrame(const CmdFrame &frame);
	void handleStatusRequest(const CmdFrame &frame);
	void handleConfigFragment(const CmdFrame &frame);
	void handleStructure(const CmdFrame &frame);		/* TS13：0x08 构型 */
	void handleCancelStructure(const CmdFrame &frame);	/* U53：0x15 取消构型 */
	void handleSolidify(const CmdFrame &frame);			/* TS14：0x09 固化 */
	void handleAddrQuery(const CmdFrame &frame);		/* TS14：0x10 地址查询（文本草案 v0） */
	void handleSpaceInfo(const CmdFrame &frame);		/* TS14：0x11 空间信息（文本草案 v0） */
	void publishSolidifyStats();

	void replyText(const CmdFrame &frame, const char *text);
	void sendStatusFrame(uint32_t pktNo, uint32_t pktTotal, uint32_t addr);
	bool sendBytes(const uint8_t *data, size_t len);
	void sendCfgAck(const CfgAckEvent &ack);
	void sendCfgAckNow(const CfgAckEvent &ack);		/* TS16：故障过滤后真正组帧发送 */
	uint32_t nextFaultRand();						/* TS16：xorshift32（dropRate） */

	/* TS17：报文日志与变量快照 */
	void logPacket(bool tx, uint16_t cmd, const uint8_t *data, size_t len, bool periodic);
	void updateVarSnap();							/* 调用方持 m_mutex */
	void refreshCfgSnapshot();
	void refreshStateLocked();		/* 由 state/flags 字段推导，调用方持锁 */
	void publishRuntime();			/* 把 m_rt 的结果搬到 m_snap（内部加锁） */

	void startTickTimer();
	void logText(const QString &text);
	void logThrottled(const QString &text, uint32_t &counter,
					  uint32_t firstN, uint32_t everyN);

	/* 控制律（TS07） */
	void initControlLaw();
	bool maybeAutoGo();
	void runCycle();
	void publishCycleStats();
	void onPointHit(uint8_t ppId, uint32_t cycle);
	static void pointHookThunk(void *ctx, uint8_t ppId, uint32_t cycle);

	/* TS19b-3：sitdbg 核心模式（真实调试任务 + 钩子回调）。
	   与旧 Ts* 链路互斥：m_coreMode 为真时周期路径、0x12/0x14、数据帧
	   全部由核心负责，宿主只做桥与显示。 */
	void corePowerOn();
	void coreCycle();
	void corePublish();					/* 核心计数 → m_snap */
	bool coreNvmOpen(std::string &err);	/* <nvmDir>_core + 一次性迁移 */
	void coreLogSummary();				/* 5 s 写盘摘要；UI 仅在勾选心跳时显示 */
	void coreDiag(const QString &line, bool toUi = false);	/* 落盘 core_diag.log */
	void handleCoreCfgAckEvent(uint32_t result, uint32_t frag, uint32_t seq);
	void syncDynamicVarsFromCore(bool alignShadow);	/* U2：提取外部 ELF 变量建三循环 */

	/* TS19b-3b：调试任务独立线程 + 收发队列（Q-18 / Q-50）。
	   两条线程各管一半：调试线程跑 task_main（poll/post/pre），实例线程跑
	   控制律与 QUdpSocket；两边只通过下面的单生产者/单消费者环交换字节。 */
	void coreTaskStart();					/* 幂等：已在跑则不动 */
	void coreTaskStop();					/* request_stop + join；可重复调用 */
	bool coreRxPush(const uint8_t *frame, uint32_t len);	/* 实例线程 → 环 */
	int  coreRxPop(uint8_t *buf, uint32_t cap);				/* 调试线程出队 */
	bool coreTxPush(const uint8_t *frame, uint32_t len);	/* 调试线程 → 环 */
	int  coreTxPop(uint8_t *buf, uint32_t cap);				/* 实例线程出队 */
	void coreTxDrain();						/* onTick：唯一写 socket 的地方 */

	/* 宿主桥：全部静态，第一个参数是 this（plat_user） */
	static int  coreMemRead(void *u, uint32_t addr, uint8_t width, uint32_t *out);
	static int  coreMemWrite(void *u, uint32_t addr, uint8_t width, uint32_t val);
	static int  corePremap(void *u, uint32_t addr, uint32_t width);
	static int  coreNvmRead(void *u, uint8_t slot, uint8_t *buf, uint32_t cap,
							uint32_t *outLen);
	static int  coreNvmErase(void *u, uint8_t slot);
	static int  coreNvmWrite(void *u, uint8_t slot, const uint8_t *buf, uint32_t len);
	static int  coreNvmCommit(void *u, uint8_t slot);
	static int  coreNvmBootSeq(void *u, uint32_t *out);
	static int  coreUdpSend(void *u, const uint8_t *buf, uint32_t len);
	static int  coreUdpRecv(void *u, uint8_t *buf, uint32_t cap);
	static void coreLogText(void *u, uint8_t level, const char *msg);
	static void coreFaultLatch(void *u, uint16_t code);
	static void corePreDelay(void *u);
	static int  coreDiGse(void *u);
	static struct plat_pc_host_s makeCoreHostOps();

	/* 采集（TS08） */
	void initSampler();
	void publishSampleStats();
	void logSampleAnomalies();

	/* 写回（TS09） */
	void initWriteback();
	void publishWriteStats();
	void logWriteAnomalies();

	/* 波形注入（TS10） */
	void initWave();
	void publishWaveStats();
	void logWaveAnomalies();

	/* 回传组帧（TS11） */
	void initTx();
	void sendDataFrame();

	/* 状态帧（TS12） */
	void flushStatusIfDirty();
	void logStatusChanges();

	SimInstanceDef m_def;
	QString        m_group;
	QHostAddress   m_groupAddr;

	QThread    *m_thread;
	QUdpSocket *m_socket;
	QTimer     *m_tickTimer;
	QTimer     *m_statusTimer;
	QElapsedTimer m_tickElapsed;	/* tick 间隔测量 */
	QElapsedTimer m_uptime;			/* 用于算 lastRxAgeMs */

	mutable QMutex m_mutex;			/* 保护 m_snap / m_lastRxAtMs / m_hasRx */
	InstanceSnapshot m_snap;
	qint64 m_lastRxAtMs;
	bool   m_hasRx;

	ConfigRx m_cfgRx;				/* 只在实例线程访问（0x12 处理与清 NVM） */
	Runtime  m_rt;					/* 运行态：只在实例线程访问（上电/周期） */

	/* TS19b-3：核心模式。m_core 在构造里 new、析构里 delete；
	   核心态的内存/NVM/网络全部经 plat_pc_bind 路由回本实例。 */
	::sitdbg_ctx *m_core;
	bool     m_coreMode;			/* TS19e：固定走核心引擎（--legacy-engine 已移除） */
	ts::Nvm  m_coreNvm;				/* <nvmDir>_core 的 A/B（与旧目录分开） */
	bool     m_coreNvmOpen;
	uint32_t m_coreLogCount;
	uint32_t m_coreDiagCount;		/* core_diag.log 的降频计数（5 s 一行） */
	QElapsedTimer m_coreDelay;		/* --pre-delay-us 的忙等计时器 */
	QElapsedTimer m_coreDiagTimer;	/* core_diag.log 的 5 s 时间闸（按调用次数会变成 200 次/秒） */

	/* TS19b-3b：独立线程与两个环。
	   RX：实例线程 push（只放核心命令），调试线程 pop（plat_udp_recv）；
	   TX：调试线程 push（plat_udp_send），实例线程 pop（QUdpSocket）。
	   两端严格一读一写（SPSC），所以用原子游标而**不加锁** —— 锁一旦被强杀
	   打断就是死锁；这里也不需要「先数据后游标」以外的内存序。
	   16 帧 × 1600 B ≈ 25 KB/实例：0x12 一片 1442 B、状态帧 55 B，够用。 */
	QThread *m_coreThread;
	bool     m_coreThreaded;		/* TS19e：默认 true（独立线程），--same-thread 时 false */
	enum { kCoreQSlots = 16, kCoreQFrameMax = 1600 };
	uint8_t  m_coreRxQ[kCoreQSlots][kCoreQFrameMax];
	uint32_t m_coreRxQLen[kCoreQSlots];
	std::atomic<uint32_t> m_coreRxHead;	/* 消费者推进 */
	std::atomic<uint32_t> m_coreRxTail;	/* 生产者推进 */
	std::atomic<uint32_t> m_coreRxDrop;	/* 满/超长丢弃（两端都可能计数） */
	uint8_t  m_coreTxQ[kCoreQSlots][kCoreQFrameMax];
	uint32_t m_coreTxQLen[kCoreQSlots];
	std::atomic<uint32_t> m_coreTxHead;
	std::atomic<uint32_t> m_coreTxTail;
	std::atomic<uint32_t> m_coreTxDrop;	/* 调试线程写，实例线程读 */
	uint32_t m_coreRxLogCount;		/* 队列满日志限流 */
	/* 本次上电的配置画像（上电时从核心读一次并缓存）：0x12 提交期间核心会临时
	   改写 ctx->cfg，实例线程不能就地读，否则 summary 会打出半截数字。 */
	uint32_t m_coreCfgSeq;
	uint16_t m_coreCfgSamples;
	uint16_t m_coreCfgSampleRej;
	uint16_t m_coreCfgGroups;
	std::vector<LocalPoint> m_localPoints;
	int m_bpLimit;					/* 仿真约定，见 TsInstance.cpp 的 kDefaultBpLimit */

	/* 控制周期（TS07）：内存与桩都只在本实例线程访问 */
	Memory m_mem;
	ControlLaw m_law;
	CycleScheduler m_sched;
	std::vector<SimVar> m_vars;
	int m_cycleMs;
	uint32_t m_autoGoCycle;		/* auto 模式的放行拍号（上电时从配置取） */
	uint32_t m_hitCounts[5];
	QElapsedTimer m_cycleTimer;		/* 测相邻两拍的间隔 */

	/* 采集（TS08）：只在本实例线程访问；槽位值留给 TS11 组帧 */
	Sampler m_sampler;
	uint32_t m_lastLogUnmapped;
	uint32_t m_lastLogSlotErr;
	uint32_t m_lastLogBadWidth;
	uint32_t m_lastLogCrossGroup;
	uint32_t m_sampleLogCount;

	/* 写回（TS09）：只在本实例线程访问 */
	WriteBack m_wb;
	uint32_t m_lastLogWriteErr;
	uint32_t m_writeLogCount;

	/* 波形注入（TS10）：只在本实例线程访问 */
	WaveInjector m_wave;
	uint32_t m_lastLogWaveErr;
	uint32_t m_waveLogCount;

	/* 固化（TS14）：写镜像 + 校验；只在本实例线程访问 */
	SolidifySink m_solidify;

	/* 回传组帧（TS11）：只在本实例线程访问 */
	TxStream m_tx;

	/* 状态帧与漏命中（TS12）：只在本实例线程访问 */
	MissWatch m_miss;
	bool      m_statusDirty;		/* state/flags 变了，尽快补发一帧 */
	uint16_t  m_lastLogUnregMask;
	uint8_t   m_lastLogState;

	uint32_t m_parseErrLogCount;
	uint32_t m_wrongCpuLogCount;
	uint32_t m_unknownLogCount;
	uint32_t m_txDropLogCount;

	/* 故障注入（TS16）：m_faults 的原子量由 UI 写、本线程读；其余只在实例线程访问 */
	FaultSwitches m_faults;
	int      m_appliedBpLimit;		/* 已生效的 bpLimit（轮询比较用） */
	int      m_stopTxSec;			/* 已生效的 stopTxAfterSec（变化即重新计时） */
	qint64   m_stopTxStartMs;		/* 停发计时起点；-1 = 未开始 */
	bool     m_stopTxActive;		/* 当前是否处于"已停发" */
	uint32_t m_faultRng;			/* xorshift32 状态（dropRate 用） */
	uint32_t m_faultDropLogCount;
	uint32_t m_faultAckLogCount;
	uint32_t m_faultMissLogCount;
	uint32_t m_faultMissCount;		/* 实例线程计数，每拍搬进快照 */

	/* 变量监视 / 报文 / 暂停（TS17/U2） */
	enum { kMaxWatchVars = 256 };
	struct WatchMeta
	{
		QString  name;
		QString  driver;
		uint32_t addr;
		uint8_t  type;
		uint8_t  width;
		bool     isDynamic;

		WatchMeta() : addr(0u), type(0u), width(0u), isDynamic(false) {}
	};
	QVector<WatchMeta> m_watchMeta;
	VarValueSnap m_varSnap[kMaxWatchVars];
	qint64 m_varChangedAt[kMaxWatchVars];	/* 毫秒（实例 uptime）；-1 = 从未 */
	int m_varWatchCount;
	std::atomic<bool> m_forceAllCyclic;	/* U2：固有变量是否也改用三循环 */
	std::atomic<bool> m_packetLog;
	std::atomic<bool> m_packetDetail;
	std::atomic<bool> m_paused;
	std::atomic<bool> m_allowCfgInRun;	/* U1：允许运行中下发（write 非活跃槽） */
	std::atomic<bool> m_uiShowHeartbeat;/* U1：是否在 UI 控制台打印 1s/5s 心跳 */
	std::atomic<bool> m_diGse;			/* U3：虚拟 DI GSE 总门（true=高，false=低旁路） */
	bool m_loggedFirstHit;				/* U1：本轮上电/复位是否已打首次断点命中 */
	bool m_loggedFirstWrite;			/* U1：本轮上电/复位是否已打首次写回 */
	bool m_loggedFirstWave;				/* U1：本轮上电/复位是否已打首次波形注入 */
};

} /* namespace ts */

#endif /* TS_INSTANCE_H */
