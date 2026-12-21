#pragma once

#include <QAction>
#include <QStandardItemModel>
#include <QStandardItem>
#include <QStyledItemDelegate>
#include <QItemDelegate>
#include <QAbstractItemModel>
#include <QModelIndex> 
#include <QInputDialog>
#include <QMessageBox>
#include <QPixmap>
#include <QThread>
#include <QTimer>
#include <QMutex>

#include "SITToolForward.h"
#include "Data/DataManager.h"
#include "../SITToolTools.h"
#include "../TestRunControlUI/TestRunConfigInfo.h"
#include "../data/debugconfig/DebugStatusMeta.h"	// S04：0x14 状态帧（+ 元类型声明）
#include "ThreadWork/MulticastThreadWork.h"
#include "Elf/ElfData/GlobalVarInfo.h"
#include "SITToolTools.h"


/*
	单CPU控制类，用于对单CPU数据下发和状态反馈
*/

class CPURunControlManager : public QObject
{
	Q_OBJECT

public:
	CPURunControlManager(const QString & cpuFullName, QObject* parent = nullptr);
	~CPURunControlManager();

	//获取CPUNAME
	QString getCpuFullName() { return m_cpuFullName; };

	// 00c Step 7：下发链路要拿到底层 worker（跨线程 invoke 它的 slot）
	MulticastThreadWork *threadWorker() const { return m_threadWorker; }

	/* S01：本 CPU 的回传数据桥（绘图/动态分析表读快照用）。
	   线程还没起来时为 nullptr；返回的指针归 worker 所有，不要 delete、不要跨停止缓存。 */
	const DebugDataBus *dataBus() const
	{
		return (m_threadWorker == nullptr) ? nullptr : m_threadWorker->dataBus();
	}

	/* S05：本 CPU 最近一次收到回传帧的时刻（ms，0 = 从未收到） */
	quint64 lastRxMs() const
	{
		return (m_threadWorker == nullptr) ? 0 : m_threadWorker->lastRxMs();
	}

	/* S05：回传统计（丢包率用）。线程未就绪返回 false */
	bool txPacketStats(quint32 &totalFrames, quint32 &gapPackets) const
	{
		return (m_threadWorker == nullptr) ? false : m_threadWorker->txPacketStats(totalFrames, gapPackets);
	}

	/* S07：最后收到的回传包序号（0 = 还没收到过） */
	quint16 lastPktSeq() const
	{
		return (m_threadWorker == nullptr) ? 0 : m_threadWorker->lastPktSeq();
	}

	/* S09：配置序号不一致的累计帧数（历史累计，仅供统计/自动记录兜底基线；
	   记录门控已改用 0x14 生效 seq 与非粘滞的 txLastFrameConfigMatched） */
	quint32 txConfigMismatchCount() const
	{
		return (m_threadWorker == nullptr) ? 0 : m_threadWorker->txConfigMismatchCount();
	}

	/* 记录门控修复：最近一帧合法回传的配置序号是否与本次下发一致（非粘滞） */
	bool txLastFrameConfigMatched() const
	{
		return (m_threadWorker == nullptr) ? true : m_threadWorker->txLastFrameConfigMatched();
	}

	//获取当前CPU状态
	CPURunStatus getCurrentCPURunStatus() { return m_currentCPURunStatus; }

	//获取当前CPU构型失败原因
	QString getCPUStructureFailedInfo() { return m_CPUStructureFailedInfo; }

	void sendOperationControlCmd(const CmdType &cmdType);										//下发运行控制指令 运行 停止 复位 复位-停止	
	void sendSystemCmd(const CmdType &cmdType, unsigned int currentFrameCount, unsigned int totalFrameCounts, unsigned int address, const QString & payload);						//下发系统固化、构型指令

	/* S12：固化专用下发（二进制负载，不经 QString）。
	   表 8 负载含 0x00 / ≥0x80 字节，QString::toUtf8() 会改变字节序列。
	   片号口径与配置下发（0x12）对齐：fragIdx **0 基**，fragTotal 为**总片数 N**。 */
	void sendSolidifyCmd(unsigned int fragIdx, unsigned int fragTotal, unsigned int address, const QByteArray & payload);

public slots:	
	void slotOperationControlCmdAck(const CmdType &cmdType, const QByteArray & payload, bool isSuccse);		//运行 停止 复位 复位-停止 写入值回复帧  固化 构型 

signals:
	void signalStartMulticastThreadWorker();		//启动组播线程
	void signalStopMulticastThreadWorker();			//关闭组播线程

	//反馈日志信息 logState:0:NormalText  1:WarnText  2:ErrorText
	void signalSendLogInfo(const CmdType &cmdType, const QString & logInfo, int logState = 0);

	//数据下发
	void signalSendCmdData(const CmdType &cmdType, unsigned int currentFrameCount, unsigned int totalFrameCounts, unsigned int address, const QByteArray & payload);

	//数据读取回传

	//执行状态反馈
	void siganlRunStateFeedback(const CmdType &cmdType, const QString & cpuName, bool isSuccess);

	/* 00c Step 7：配置下发结果（转发 MulticastThreadWork 的同名信号，并补上 CPU 全名）
	   S07：lastFragNo = 失败时最后处理到的片号（1 基），异常日志用来定位"卡在第几片" */
	void signalConfigDownloadResult(const QString &cpuFullName, bool success, int failReason, int lastFragNo);

	/* S06：配置下发进度（转发 MulticastThreadWork 的同名信号，并补上 CPU 全名）
	   fragNo 为 1 基当前片号 */
	void signalConfigDownloadProgress(const QString &cpuFullName, int fragNo, int fragCnt);

	/* S04（A-2）：0x14 调试状态帧（已解析）。
	   st.cpuId 就是本台 CPU 号；再带一份全名，界面不必反查。 */
	void signalDebugStatus(const QString &cpuFullName, const DebugStatus &st);

	/* TS14：0x10/0x11 回复（文本草案 v0）
	   0x10 → "ADDR:0x00100000"；0x11 → "SPACE:base=0x00100000,capacity=0x00400000"
	   解析成功才发；认不出（将来改成二进制或目标机回别的）就只记 hex 日志。 */
	void signalSolidifyAddrReply(const QString &cpuFullName, quint32 base);
	void signalSolidifySpaceReply(const QString &cpuFullName, quint32 base, quint32 capacity);

public:
	/* S04：向本台发 0x14 请求（mode：0=单次查询 1=启周期上报 2=停，见 U40 §五）。
	   配置落盘成功后自动发一次 mode=1，界面不必手动点。 */
	void requestDebugStatus(uint8_t mode);

private:
	
	void initConnect();

	/* TS14：解析 0x10/0x11 的文本回复（草案 v0）；认不出就什么都不发 */
	void parseSolidifyReply(const CmdType &cmdType, const QByteArray &payload);

	QString m_cpuFullName;

	CPURunStatus m_currentCPURunStatus = CPUInit;	//当前CPU运行状态

	/*线程初始化*/
	void initThreadWorker();
	/* S13：必须显式初始化 —— BFCC 无以太网不建线程，若指针是野值，
	   SynchroDebugManagerUI 里 `threadWorker() != nullptr` 的判断会成立并对野指针建连接。 */
	MulticastThreadWork* m_threadWorker = nullptr;
	QThread* m_multicastThread = nullptr;
	void connectThreadWorker(QThread *thread, MulticastThreadWork *worker);
	void disconnectThreadWorker(QThread *thread, MulticastThreadWork *worker);

	/*
		脚本信息
	*/
	QString m_xmlFullDir = QString("%1/%2").arg(ApplicationTools::getCurrentAppDir()).arg("Script");//存放xml脚本的路径	
	void runScript(const QList<ScriptInfo> &scriptInfoList);
	void sendInstruction(const ScriptInfo &scriptInfo, ErrorStatus & runState);		//处理脚本发送命令
	
	QMutex m_mutex;
	bool m_isWaitForReceive = false;	//接收结果
	ErrorStatus m_currentErrorStatus = RunError;		//执行结果
	int m_waitTime = 100;	//执行脚本的等待时间

	//更新CPU运行状态
	void updateCPURunStatus(CmdType cmdType, bool isSuccess);

	//当前传入的固化相关信息
	unsigned int m_solidifyCurrentFrameCount;
	unsigned int m_solidifyTFrameCounts;
	unsigned int m_solidifyAddress;


	//构型失败原因
	QString m_CPUStructureFailedInfo;
};