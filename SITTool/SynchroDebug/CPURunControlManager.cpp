#include <QElapsedTimer>
#include <QRegularExpression>
#include <iostream>
#include <QStringListModel>
#include "CPURunControlManager.h"
#include "../StyleTools.h"
#include "Data/DataManager.h"
#include "Elf/ElfFileChoiceUI.h"
#include "PlotUI/PlotUI.h"
#include "SITTool.h"
#include "SITToolTools.h"


CPURunControlManager::CPURunControlManager( const QString & cpuFullName, QObject* parent)
	: QObject(parent),m_cpuFullName(cpuFullName)
{
	initThreadWorker();	
	initConnect();
}

CPURunControlManager::~CPURunControlManager()
{
	// 关闭组播线程
	emit signalStopMulticastThreadWorker();
	if (m_multicastThread)
	{
		m_multicastThread->exit();
		m_multicastThread->wait();
	}
}

void CPURunControlManager::sendOperationControlCmd(const CmdType &cmdType)
{
	QList<ScriptInfo> scriptInfoList;
	ScriptInfo scriptInfo;
	scriptInfo.m_cmdType = cmdType;
	scriptInfo.m_cpuName = m_cpuFullName;
	scriptInfo.m_index = 0;
	scriptInfoList << scriptInfo;

	runScript(scriptInfoList);
}



void CPURunControlManager::sendSystemCmd(const CmdType & cmdType, unsigned int currentFrameCount, unsigned int totalFrameCounts, unsigned int address, const QString & payload)
{
	QList<ScriptInfo> scriptInfoList;
	ScriptInfo scriptInfo;
	scriptInfo.m_cmdType = cmdType;
	scriptInfo.m_cpuName = m_cpuFullName;
	scriptInfo.m_index = 0;
	scriptInfo.m_parameterInfo = payload;
	scriptInfoList << scriptInfo;

	/* 帧内三字段统一按入参记录。原来只对 CmdSolidify 赋值，
	   0x10/0x11 这类"无分片"命令会带着上一次固化的片号/片数/地址发出去 —— 目标机虽然不看，
	   但日志和抓包里会出现莫名其妙的 pkt=37/200。 */
	m_solidifyCurrentFrameCount = currentFrameCount;
	m_solidifyTFrameCounts = totalFrameCounts;
	m_solidifyAddress = address;

	runScript(scriptInfoList);

}


/* S12：固化专用下发。二进制负载不经 QString（见头文件说明）。
   片号口径与配置下发 0x12 对齐：fragIdx 0 基、fragTotal = 总片数 N。 */
void CPURunControlManager::sendSolidifyCmd(unsigned int fragIdx, unsigned int fragTotal,
                                           unsigned int address, const QByteArray & payload)
{
	ScriptInfo scriptInfo;
	scriptInfo.m_cmdType = CmdSolidify;
	scriptInfo.m_cpuName = m_cpuFullName;
	scriptInfo.m_index = 0;
	scriptInfo.m_parameterInfo.clear();
	scriptInfo.m_payloadBytes = payload;	// 二进制旁路
	scriptInfo.m_status = false;

	m_solidifyCurrentFrameCount = fragIdx;
	m_solidifyTFrameCounts = fragTotal;
	m_solidifyAddress = address;

	QList<ScriptInfo> scriptInfoList;
	scriptInfoList << scriptInfo;
	runScript(scriptInfoList);
}

void CPURunControlManager::requestDebugStatus(uint8_t mode)
{
	/* 0x14 请求：负载就 1 字节 mode（U40 §五）。走 signalSendCmdData → worker
	   的 slotSendSystemCmd，与其它命令同一条通道，不另建 socket 路径。 */
	QByteArray payload;
	payload.append(char(mode));

	emit signalSendCmdData(CmdDebugStatus, 0, 1, 0, payload);
}


void CPURunControlManager::slotOperationControlCmdAck(const CmdType &cmdType, const QByteArray & payload, bool isSuccse)
{
	if (cmdType == CmdStructure)	//构型
	{
		QString recivedPayload = payload;
		if (recivedPayload.startsWith("ELFStructure:"))
		{
			QString str = recivedPayload.mid(recivedPayload.indexOf(':') + 1);

			if (str.contains("OK"))
			{
				m_currentErrorStatus = RunSuccess;
			}
			else
			{
				m_currentErrorStatus = RunError;

				/* 失败应答：ELFStructure:<坏名,坏名>,FAILED
				   原实现 mid(indexOf(',')+1, len-7) 在"多个坏名"时会截错，
				   改成：去掉末尾 ",FAILED" 后整段都是坏名，文案才能列出文件名。 */
				const QString body = str.trimmed();
				QString bad = body;
				if (bad.endsWith(QString::fromLatin1(",FAILED"), Qt::CaseInsensitive))
				{
					bad.chop(7);		/* ",FAILED" = 7 字符 */
				}
				else if (bad.compare(QString::fromLatin1("FAILED"), Qt::CaseInsensitive) == 0)
				{
					bad.clear();
				}

				m_CPUStructureFailedInfo = QString::fromLocal8Bit("请检查以下ELF文件(%1)是否与选择ELF文件一致！").arg(bad);
			}
		}
	}
	else if (cmdType == CmdCancelStructure)	//取消构型（U53）
	{
		const QString recivedPayload = QString::fromLatin1(payload).trimmed();
		const bool ok = recivedPayload.startsWith(QString::fromLatin1("ELFUnstructure:"), Qt::CaseInsensitive)
			&& recivedPayload.contains(QString::fromLatin1("OK"), Qt::CaseInsensitive);
		isSuccse = ok;
		m_currentErrorStatus = ok ? RunSuccess : RunError;
	}
	else if (cmdType == CmdSolidify)	//固化
	{
		QString result(payload);
		result.contains("success") ? m_currentErrorStatus = RunSuccess : m_currentErrorStatus = RunError;
		
	}
	else if (cmdType == CmdAddrQuery || cmdType == CmdSpaceInfo)
	{
		/* S12/TS14：0x10/0x11 的字段还没冻结，目标机先回**文本草案**：
		     0x10 → "ADDR:0x00100000"
		     0x11 → "SPACE:base=0x00100000,capacity=0x00400000"
		   能按可打印 ASCII 读就显示文本（走查时一眼能看懂），否则退回 hex。
		   飞控方给出正式字段后，这里再改成按二进制解析。 */
		bool printable = !payload.isEmpty();
		for (int i = 0; i < payload.size() && printable; ++i)
		{
			const unsigned char c = (unsigned char)payload.at(i);
			printable = (c >= 0x20 && c < 0x7F);
		}

		emit signalSendLogInfo(cmdType,
			printable
			? QString::fromLocal8Bit("%1 回复：%2（%3 字节）")
				.arg(getCmdTypeToStr(cmdType))
				.arg(QString::fromLatin1(payload))
				.arg(payload.size())
			: QString::fromLocal8Bit("%1 原始回复（%2 字节）：%3")
				.arg(getCmdTypeToStr(cmdType))
				.arg(payload.size())
				.arg(QString::fromLatin1(payload.toHex(' ').toUpper())), 0);

		/* 草案 v0：认得出 ADDR:/SPACE: 就上抛给固化界面回填，认不出不影响上面的 hex 记录 */
		parseSolidifyReply(cmdType, payload);
	}

	m_mutex.lock();	
	const bool ackOk = isSuccse;
	m_currentErrorStatus = ackOk ? RunSuccess : RunError;
	m_isWaitForReceive = false;
	m_mutex.unlock();
}

/* ------------------------------------------------------------------
 * TS14：0x10/0x11 文本回复解析（草案 v0）
 *
 *   0x10 → "ADDR:0x00100000"
 *   0x11 → "SPACE:base=0x00100000,capacity=0x00400000"
 *
 * 只在**认得出**时上抛；以后目标机换成二进制，这里自然什么都不发，
 * 界面退回"手工填地址"，不会因为解析失败把错误地址填进去。
 * ------------------------------------------------------------------ */

void CPURunControlManager::parseSolidifyReply(const CmdType &cmdType, const QByteArray &payload)
{
	const QString text = QString::fromLatin1(payload).trimmed();

	static const QRegularExpression reAddr(
		QString::fromLatin1("^ADDR:0[xX]([0-9A-Fa-f]{1,8})$"));
	static const QRegularExpression reSpace(
		QString::fromLatin1("^SPACE:base=0[xX]([0-9A-Fa-f]{1,8}),capacity=0[xX]([0-9A-Fa-f]{1,8})$"));

	if (cmdType == CmdAddrQuery)
	{
		const QRegularExpressionMatch m = reAddr.match(text);
		if (m.hasMatch())
		{
			emit signalSolidifyAddrReply(m_cpuFullName, m.captured(1).toUInt(NULL, 16));
		}
		return;
	}

	const QRegularExpressionMatch m = reSpace.match(text);
	if (m.hasMatch())
	{
		emit signalSolidifySpaceReply(m_cpuFullName,
									  m.captured(1).toUInt(NULL, 16),
									  m.captured(2).toUInt(NULL, 16));
	}
}

void CPURunControlManager::initConnect()
{
}

void CPURunControlManager::runScript(const QList<ScriptInfo> &scriptInfoList)
{
	//判断是否是执行状态
	if (scriptInfoList.isEmpty())
	{
		return;
	}

	//脚本执行结果
	bool scriptReslut = true;

	for (int i = 0; i < scriptInfoList.size(); i++)
	{
		const ScriptInfo &scriptInfo = scriptInfoList.at(i);
		const QString &cpuName = scriptInfo.m_cpuName;
		if (cpuName != m_cpuFullName)
		{
			continue;
		}

		//执行脚本
		QString logInfo = QString::fromLocal8Bit("开始执行%1").arg(getCmdTypeToStr(scriptInfo.m_cmdType));
		emit signalSendLogInfo(scriptInfo.m_cmdType,logInfo);

		sendInstruction(scriptInfo,m_currentErrorStatus);			
		switch (m_currentErrorStatus)
		{
		case RunSuccess://执行成功
		{
			QString logInfo = QString::fromLocal8Bit("执行%1成功").arg(getCmdTypeToStr(scriptInfo.m_cmdType));
			emit signalSendLogInfo(scriptInfo.m_cmdType, logInfo);
			updateCPURunStatus(scriptInfo.m_cmdType, true);
			break;
		}
		case RunOverTime://执行超时
		{
			QString logInfo = QString::fromLocal8Bit("执行%1超时").arg(getCmdTypeToStr(scriptInfo.m_cmdType));
			emit signalSendLogInfo(scriptInfo.m_cmdType, logInfo,2);
			updateCPURunStatus(scriptInfo.m_cmdType, false);
			scriptReslut = false;
			break;
		}
		case RunError://地址解析错误
		{
			QString logInfo = QString::fromLocal8Bit("执行%1错误").arg(getCmdTypeToStr(scriptInfo.m_cmdType));
			emit signalSendLogInfo(scriptInfo.m_cmdType, logInfo, 2);
			updateCPURunStatus(scriptInfo.m_cmdType, false);
			scriptReslut = false;
			break;
		}
		}

		//反馈结果
		emit siganlRunStateFeedback(scriptInfo.m_cmdType, m_cpuFullName, scriptReslut);
	}

	
}

void CPURunControlManager::sendInstruction(const ScriptInfo &scriptInfo, ErrorStatus & runState)
{
	//封装指令进行网口发送
	ElfDataManager *elfDataManager = ElfDataManager::getInstance();

	QElapsedTimer timer;
	QEventLoop loop;

	//发送前设置等待状态
	m_mutex.lock();
	m_isWaitForReceive = true;
	m_mutex.unlock();

	switch (scriptInfo.m_cmdType)
	{
	case CmdRun://开始
	{
		//构型失败不进行下发
		if (m_currentCPURunStatus == CPUStructureFailed)
		{
			QString logInfo = QString::fromLocal8Bit("执行失败，目标:%1，并未完成构型").arg(m_cpuFullName);
			emit signalSendLogInfo(scriptInfo.m_cmdType, logInfo, 2);
			return;
		}

		//发送指令
		QByteArray byteArr = QString("").toUtf8();
		emit signalSendCmdData(scriptInfo.m_cmdType, 0, 0, 0, byteArr);

		//超时300ms,设置为等待状态
		timer.start();
		while (timer.elapsed() < m_waitTime && m_isWaitForReceive)
		{
			loop.processEvents(QEventLoop::AllEvents);
		}
		
		//未接收到返回超时
		if (m_isWaitForReceive)
		{
			m_mutex.lock();
			runState = RunOverTime;
			m_mutex.unlock();
		}

		break;
	}
	case CmdStop://停止
	{
		//发送前设置等待状态
		m_mutex.lock();
		m_isWaitForReceive = true;
		m_mutex.unlock();

		//发送指令
		QByteArray byteArr = QString("").toUtf8();
		emit signalSendCmdData(scriptInfo.m_cmdType, 0, 0, 0, byteArr);

		//超时300ms,设置为等待状态
		timer.start();
		while (timer.elapsed() < m_waitTime && m_isWaitForReceive)
		{
			loop.processEvents(QEventLoop::AllEvents);
		}

		//未接收到返回超时
		if (m_isWaitForReceive)
		{
			m_mutex.lock();
			runState = RunOverTime;
			m_mutex.unlock();
		}

		break;
	}
	case CmdReset://复位
	{
		//发送前设置等待状态
		m_mutex.lock();
		m_isWaitForReceive = true;
		m_mutex.unlock();

		//发送指令
		QByteArray byteArr = QString("").toUtf8();
		emit signalSendCmdData(scriptInfo.m_cmdType, 0, 0, 0, byteArr);

		//超时300ms,设置为等待状态
		timer.start();
		while (timer.elapsed() < m_waitTime && m_isWaitForReceive)
		{
			loop.processEvents(QEventLoop::AllEvents);
		}

		//未接收到返回超时
		if (m_isWaitForReceive)
		{
			m_mutex.lock();
			runState = RunOverTime;
			m_mutex.unlock();
		}
		break;
	}
	case CmdResetAndStop://复位-停止
	{
		//发送前设置等待状态
		m_mutex.lock();
		m_isWaitForReceive = true;
		m_mutex.unlock();

		//发送指令
		QByteArray byteArr = QString("").toUtf8();
		emit signalSendCmdData(scriptInfo.m_cmdType, 0, 0, 0, byteArr);

		//超时300ms,设置为等待状态
		timer.start();
		while (timer.elapsed() < m_waitTime && m_isWaitForReceive)
		{			
			loop.processEvents(QEventLoop::AllEvents);
		}

		//未接收到返回超时
		if (m_isWaitForReceive)
		{
			m_mutex.lock();
			runState = RunOverTime;
			m_mutex.unlock();
		}

		break;
	}
	case CmdTimeElapsed://延时
	{
		setTimeElapsed(scriptInfo.m_parameterInfo.toInt());
		m_mutex.lock();
		runState = RunSuccess;
		m_mutex.unlock();
		
	}
	case CmdStructure:		//构型
	case CmdCancelStructure:	//取消构型（U53，共用 UTF-8 载荷与超时等待）
	{
		
		QByteArray payLoad = scriptInfo.m_parameterInfo.toUtf8();

		//发送数据
		emit signalSendCmdData(scriptInfo.m_cmdType, m_solidifyCurrentFrameCount, m_solidifyTFrameCounts, m_solidifyAddress, payLoad);

		//超时300ms,设置为等待状态
		timer.start();
		while (timer.elapsed() < m_waitTime && m_isWaitForReceive)
		{
			loop.processEvents(QEventLoop::AllEvents);
		}

		//未接收到返回超时
		if (m_isWaitForReceive)
		{
			m_mutex.lock();
			runState = RunOverTime;
			m_mutex.unlock();
		}

		break;
	}
	case CmdSolidify:	//固化
	{
		/* S12：① 优先用二进制负载（m_payloadBytes）—— 表 8 负载含 0x00/≥0x80 字节，
		          走 m_parameterInfo.toUtf8() 会被当文本重组，字节序列改变；
		        ② 把 fragNo / fragTotal / address 真正传下去 —— 原来这里固定发 0,0,0，
		          帧里的"当前包号/总包数/目标地址"永远是 0，目标机无法定位片。 */
		QByteArray payLoad = scriptInfo.m_payloadBytes;
		if (payLoad.isEmpty())
		{
			payLoad = scriptInfo.m_parameterInfo.toUtf8();	// 兼容旧脚本路径
		}

		emit signalSendCmdData(scriptInfo.m_cmdType,
		                       m_solidifyCurrentFrameCount,
		                       m_solidifyTFrameCounts,
		                       m_solidifyAddress,
		                       payLoad);

		//超时300ms,设置为等待状态
		timer.start();
		while (timer.elapsed() < 1000 && m_isWaitForReceive)
		{
			loop.processEvents(QEventLoop::AllEvents);
		}

		//未接收到返回超时
		if (m_isWaitForReceive)
		{
			m_mutex.lock();
			runState = RunOverTime;
			m_mutex.unlock();
		}



		break;
	}
	case CmdAddrQuery:	// S12：0x10 地址查询（回复字段构成待飞控方给出）
	case CmdSpaceInfo:	// S12：0x11 空间信息（同上）
	{
		QByteArray payLoad = scriptInfo.m_payloadBytes;
		if (payLoad.isEmpty())
		{
			payLoad = scriptInfo.m_parameterInfo.toUtf8();
		}

		emit signalSendCmdData(scriptInfo.m_cmdType,
		                       m_solidifyCurrentFrameCount,
		                       m_solidifyTFrameCounts,
		                       m_solidifyAddress,
		                       payLoad);

		/* 查询类命令超时窗口给 500 ms：目标机可能要现算可用空间 */
		timer.start();
		while (timer.elapsed() < 500 && m_isWaitForReceive)
		{
			loop.processEvents(QEventLoop::AllEvents);
		}

		if (m_isWaitForReceive)
		{
			m_mutex.lock();
			runState = RunOverTime;
			m_mutex.unlock();
		}
		break;
	}
	default:
	{
		// 未支持或已停用的测试项：显式失败，避免静默当作成功
		QString logInfo = QString::fromLocal8Bit("测试项[%1]已停用或不受支持")
			.arg(getCmdTypeToStr(scriptInfo.m_cmdType));
		emit signalSendLogInfo(scriptInfo.m_cmdType, logInfo, 2);
		m_mutex.lock();
		m_isWaitForReceive = false;
		m_mutex.unlock();
		runState = RunError;
		break;
	}
	}	
}

void CPURunControlManager::updateCPURunStatus(CmdType cmdType, bool isSuccess)
{
	switch (cmdType)
	{
	case CmdRun:
		isSuccess ? m_currentCPURunStatus = CPURuning : m_currentCPURunStatus = CPUInit;
		break;
	case CmdStop:
		isSuccess ? m_currentCPURunStatus = CPUStop : m_currentCPURunStatus;
		break;
	case CmdReset:
		isSuccess ? m_currentCPURunStatus = CPUReset : m_currentCPURunStatus;
		break;
	case CmdResetAndStop:
		isSuccess ? m_currentCPURunStatus = CPUResetAndStop : m_currentCPURunStatus;
		break;
	case CmdStructure:
		isSuccess ? m_currentCPURunStatus = CPUStructureSuccess : m_currentCPURunStatus = CPUStructureFailed;
		break;
	case CmdCancelStructure:
		if (isSuccess)
		{
			m_currentCPURunStatus = CPUInit;
		}
		break;
	case CmdSolidify:
		isSuccess ? m_currentCPURunStatus = CPUSolidifying : m_currentCPURunStatus = CPUInit;
		break;
	default:
		break;
	}
}

void CPURunControlManager::initThreadWorker()
{
	DataManager* dataManager = DataManager::getInstance();

	// 数据收发线程
	{
		MulticastPortInfo portInfo;
		bool ok = gp_dataManager->getCpuInfo(m_cpuFullName, portInfo);
		if (!ok)
		{
			return;
		}

		/* F-42（S13）：BFCC 无以太网、无操作系统。配置里保留它是为了维持
		   "8 台离散量"的设备归属，但不建收发线程、不开 socket。 */
		if (!portInfo.m_ethernetEnabled)
		{
			Log::info(QString::fromLocal8Bit("%1 无以太网通道，不启动组播收发线程")
				.arg(m_cpuFullName));
			return;
		}

		m_multicastThread = new QThread(this);
		m_threadWorker = new MulticastThreadWork(portInfo.m_id);
		m_threadWorker->moveToThread(m_multicastThread);
		connectThreadWorker(m_multicastThread, m_threadWorker);
		m_multicastThread->start();

		// 打开数据收发线程
		emit signalStartMulticastThreadWorker();
	}
}

void CPURunControlManager::connectThreadWorker(QThread *thread, MulticastThreadWork *worker)
{
	connect(this, &CPURunControlManager::signalStartMulticastThreadWorker, worker, &MulticastThreadWork::slotStart);
	connect(this, &CPURunControlManager::signalStopMulticastThreadWorker, worker, &MulticastThreadWork::slotStop, Qt::BlockingQueuedConnection);// 槽函数绑定为即时性(主线程阻塞直到插槽返回)，防止线程退出函数还未触发线程就已经关闭
	connect(thread, &QThread::finished, worker, &MulticastThreadWork::deleteLater);

	connect(this, &CPURunControlManager::signalSendCmdData, worker, &MulticastThreadWork::slotSendSystemCmd);
	connect(worker, &MulticastThreadWork::signalSystemCmd, this, &CPURunControlManager::slotOperationControlCmdAck);

	// 00c Step 7：配置下发结果 → 补上 CPU 全名后转发给界面（按台记日志、更新状态条）
	connect(worker, &MulticastThreadWork::signalConfigDownloadResult, this,
		[this](int cpuId, bool success, int failReason, int lastFragNo) {
			Q_UNUSED(cpuId);
			emit signalConfigDownloadResult(m_cpuFullName, success, failReason, lastFragNo);
		});

	// S06：配置下发进度 → 同样补上 CPU 全名（状态条显示"下发中 <cpu>（i/N 片）"）
	connect(worker, &MulticastThreadWork::signalConfigDownloadProgress, this,
		[this](int cpuId, int fragNo, int fragCnt) {
			Q_UNUSED(cpuId);
			emit signalConfigDownloadProgress(m_cpuFullName, fragNo, fragCnt);
		});

	// S04（A-2）：0x14 调试状态帧 → 补上 CPU 全名后转给界面
	connect(worker, &MulticastThreadWork::signalDebugStatus, this,
		[this](const DebugStatus &st) {
			emit signalDebugStatus(m_cpuFullName, st);
		});

	//connect(worker, &MulticastThreadWork::signalDataReceive, mp_plotUI, &PlotUI::slotDataReceive);
	//connect(worker, &MulticastThreadWork::signalDataReceive, mp_solidifyUI, &SolidifyUI::slotDataReceive);
	
}

void CPURunControlManager::disconnectThreadWorker(QThread *thread, MulticastThreadWork *worker)
{
	disconnect(this, &CPURunControlManager::signalStartMulticastThreadWorker, worker, &MulticastThreadWork::slotStart);
	disconnect(this, &CPURunControlManager::signalStopMulticastThreadWorker, worker, &MulticastThreadWork::slotStop);
	disconnect(thread, &QThread::finished, worker, &MulticastThreadWork::deleteLater);
}
