#include "MulticastThreadWork.h"
#include "../SITTool.h"
#include "../data/debugconfig/ConfigTxAdapter.h"
#include "../data/debugconfig/RunParams.h"
#include "../data/debugconfig/DebugStatus.h"	// S04：0x14 状态帧负载解析
#include "../data/debugconfig/TxFrameReceiver.h"
#include "../data/debugconfig/DebugDataBus.h"
#include <QNetworkDatagram>
#include <QDateTime>
#include <iostream>
#include <iomanip>

// 协议常量（三路分派用；不直接 include proto_def.h 到 Q_OBJECT 头，故在 cpp 内引用）
#include "../../shared/proto/proto_def.h"

MulticastThreadWork::MulticastThreadWork(int cpuId, QObject *parent /*= nullptr*/)
	: QObject(parent), m_cpuId(cpuId)
{
	initMulticast();
	initTxAdapter();
	initTxReceiver();
	initDataBus();
}

MulticastThreadWork::~MulticastThreadWork()
{
}

void MulticastThreadWork::slotStart()
{
	DataManager* dataManager = DataManager::getInstance();
	ConfigInfo& info = dataManager->m_configInfo;
	
	//组播IP
	QString multicastIP = info.getMulticastIP();

	//获取组播端口
	m_multicastPort = m_portInfo.m_multicastPort;


	QString localIP = info.getLocalIP();
	m_localAddr = QHostAddress(localIP);

	m_multicastAddr = QHostAddress(multicastIP);

	QString portTypeText;
	

	{
		//组播

		// 绑定端口
		if (mp_udpSocket->bind(QHostAddress::AnyIPv4, m_multicastPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint))
		{
			// 加入组播
			if (mp_udpSocket->joinMulticastGroup(m_multicastAddr))
			{

				QString message;
				message = QString::fromLocal8Bit("%1 %2：加入组播success, 本机IP:%3, 网络IP：%4, Port：%5")
					.arg(m_portInfo.m_cpuName).arg(portTypeText).arg(localIP).arg(multicastIP).arg(m_multicastPort);

				Log::info(message);
				//initTimer();
				//加入组播成功后直接开始构型，成功返回信号
			}
			else
			{
				// 组播加入失败
				closeMulticast();

				QString message;
				message = QString::fromLocal8Bit("%1 %2：组播加入error, 本机IP:%3, 网络IP：%4, Port：%5")
					.arg(m_portInfo.m_cpuName).arg(portTypeText).arg(localIP).arg(multicastIP).arg(m_multicastPort);

				Log::warn(message);
			}
		}
		else
		{
			// 组播端口绑定失败
			QString message;
			message = QString::fromLocal8Bit("%1 %2：组播端口绑定失败, 端口号：%3")
				.arg(m_portInfo.m_cpuName).arg(portTypeText).arg(m_multicastPort);
			Log::warn(message);
		}
	}
}

void MulticastThreadWork::slotStop()
{
	closeMulticast();
}


void MulticastThreadWork::slotReadyRead()
{
	while (mp_udpSocket && mp_udpSocket->hasPendingDatagrams())
	{
		QNetworkDatagram datagram = mp_udpSocket->receiveDatagram();
		const QByteArray &data = datagram.data();

		// 解析协议帧
		parseProtocolFrame(data);
	}
}

void MulticastThreadWork::slotTimeout()
{
	/*if (m_curPortType == PT_Send)
	{
		DataManager *dataManager = DataManager::getInstance();

		dataManager->m_sendStatusMapLock.lockForRead();
		SendStatus status = dataManager->m_sendStatusMap.value(m_cpuName);
		dataManager->m_sendStatusMapLock.unlock();

		if (status.m_status)
		{
			for (int i = 0; i < status.m_sendArrayVector.size(); i++)
			{
				mp_udpSocket->writeDatagram(status.m_sendArrayVector.at(i), m_multicastAddr, m_multicastPort);
				emit signalSendData(m_cpuName, m_curPortType, status.m_sendArrayVector.at(i));
			}

			dataManager->m_sendStatusMapLock.lockForWrite();
			status.m_status = false;
			dataManager->m_sendStatusMap.insert(m_cpuName, status);
			dataManager->m_sendStatusMapLock.unlock();
		}
	}*/
}

void MulticastThreadWork::slotSendSystemCmd(const CmdType &cmdType, unsigned int currentFrameCount, unsigned int totalFrameCounts, unsigned int address, const QByteArray & payload)
{
	//组包
	QByteArray data =  PackDataWork::makePackData((unsigned short)cmdType, (unsigned short)m_cpuId, currentFrameCount, totalFrameCounts, address, payload);

	//发送
	if (mp_udpSocket && mp_udpSocket->state() == QUdpSocket::BoundState) 
	{
		mp_udpSocket->writeDatagram(data, m_multicastAddr, m_multicastPort);
	}
}

void MulticastThreadWork::initMulticast()
{
	//获取端口信息（D1: 按协议 CPU 号查表，而非列表下标）
	const ConfigInfo& info = gp_dataManager->m_configInfo;
	const MulticastConfigInfo& multicastInfo = info.m_multicastConfigInfo;

	m_cpuIndex = -1;
	for (int i = 0; i < multicastInfo.m_portInfoList.size(); i++)
	{
		if ((int)multicastInfo.m_portInfoList[i].m_id == m_cpuId)
		{
			m_portInfo = multicastInfo.m_portInfoList[i];
			m_cpuIndex = i;
			break;
		}
	}
	if (m_cpuIndex < 0)
	{
		QString message;
		message = QString::fromLocal8Bit("MulticastThreadWork: 协议 CPU 号 %1 未在 Multicast_Configs.xml 中登记，通信初始化失败").arg(m_cpuId);
		Log::error(message);
		return;
	}

	//初始化udp
	mp_udpSocket = new QUdpSocket(this);
	mp_udpSocket->setSocketOption(QAbstractSocket::MulticastTtlOption, 1);
	connect(mp_udpSocket, &QUdpSocket::readyRead, this, &MulticastThreadWork::slotReadyRead);
}

void MulticastThreadWork::closeMulticast()
{
	mp_udpSocket->leaveMulticastGroup(m_multicastAddr);  //退出组播
	mp_udpSocket->abort();                               //解除绑定
}

void MulticastThreadWork::initTimer()
{
	if (mp_timer == nullptr)
	{
		mp_timer = new QTimer(this);
		connect(mp_timer, &QTimer::timeout, this, &MulticastThreadWork::slotTimeout);
	}

	mp_timer->start(15);
}

void MulticastThreadWork::parseProtocolFrame(const QByteArray &payload)
{
	// 三路分派（03 §3.4.1）：按帧头 2 字节判断
	if (payload.size() < 2)
	{
		m_unknownFrameCount++;
		logUnknownFrameRateLimited(0x0000);
		return;
	}

	const quint16 head = (quint16(quint8(payload.at(0))) << 8) | quint16(quint8(payload.at(1)));

	if (head == SIT_HEAD_CMD_ACK)
	{
		// 路 1: 既有请求-应答帧（0x44AA）
		m_cmdAckCount++;
		parseCmdAckFrame(payload);
	}
	else if (head == SIT_HEAD_TX_FRAME)
	{
		// 路 2: 周期回传帧（H-P0-1：U11 校验 bit7 + 组表后同源喂给 U12 数据桥）
		m_txFrameCount++;
		const uint64_t nowMs = uint64_t(QDateTime::currentMSecsSinceEpoch());

		if (mp_txReceiver)
		{
			bool acceptedForBus = false;
			TxFrameView f;
			mp_txReceiver->onTxFrame(
				reinterpret_cast<const uint8_t *>(payload.constData()),
				size_t(payload.size()), (uint8_t)m_cpuId, nowMs,
				&acceptedForBus, &f);

			if (acceptedForBus && mp_dataBus)
			{
				mp_dataBus->onFrameReceived(
					(uint8_t)m_cpuId, f.groupId, f.flags, f.pktSeq,
					f.payload, f.payloadLen, nowMs);
			}
		}
	}
	else if (head == SIT_HEAD_CMD_REQ)
	{
		// H-P1-2：本机发出的 0x33AA 命令帧经组播回环返回，静默忽略，避免误计未知帧头
		return;
	}
	else
	{
		// 路 3: 未知帧头 → 计数 + 10 s 限流告警
		m_unknownFrameCount++;
		logUnknownFrameRateLimited(head);
	}
}

void MulticastThreadWork::logUnknownFrameRateLimited(quint16 head)
{
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	if (now - m_lastUnknownWarnMs < 10000)
		return;
	m_lastUnknownWarnMs = now;

	QString message;
	message = QString::fromLocal8Bit("%1：未知帧头 0x%2，累计 %3 帧")
		.arg(m_portInfo.m_cpuName).arg(head, 4, 16, QChar('0')).arg(m_unknownFrameCount);
	Log::warn(message);
}

void MulticastThreadWork::parseCmdAckFrame(const QByteArray &payload)
{
	// 命令类型、当前包号、总包数、校验位
	unsigned int dataNumber, totalNumber, checkSum = 0;
	unsigned short cmdTypeNum, cpuId = 0;			// 通道号
	uint32_t address = 0;
	QByteArray parseDataGram;
	bool ok = PackDataWork::parsePackData(cmdTypeNum, cpuId, dataNumber, totalNumber, address, parseDataGram, checkSum, payload);

	if (!ok)
	{
		/* 以前这里直接 return，帧被静默丢弃 —— 现场只会看到"设备没反应"。
		   0x14 联调时这一行是唯一能区分"没发过来"和"发过来但没解对"的证据。
		   10 s 限流：真协议对不上时每帧都会失败，不能刷屏。 */
		const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
		if (nowMs - m_lastAckParseWarnMs >= 10000)
		{
			m_lastAckParseWarnMs = nowMs;
			Log::warn(QString::fromLocal8Bit("%1：0x44AA 帧解析失败（长度 %2），原始 %3")
				.arg(m_portInfo.m_cpuName)
				.arg(payload.size())
				.arg(QString::fromLatin1(payload.left(64).toHex(' '))));
		}
		return;
	}

	/* H-P0-3：过滤非本实例 CPU 号的 0x44AA 应答，防止误投递到本机 0x13/0x14 状态机 */
	if (int(cpuId) != m_cpuId)
	{
		return;
	}

	// U10b: CfgAck 路由 —— cmdType==0x13 的负载交给 ConfigTxAdapter 解析
	if (cmdTypeNum == SIT_CMD_CFG_ACK)
	{
		if (mp_txAdapter)
		{
			mp_txAdapter->onCfgAck(
				reinterpret_cast<const uint8_t *>(parseDataGram.constData()),
				size_t(parseDataGram.size()),
				uint32_t(QDateTime::currentMSecsSinceEpoch()));
		}
		return;
	}

	//根据命令类型解析
	CmdType cmdType = (CmdType)cmdTypeNum;

	switch (cmdType)
	{
	case CmdRun:
	case CmdStop:
	case CmdReset:
	case CmdResetAndStop:
	case CmdTimeElapsed:
	case CmdStructure:
	case CmdCancelStructure:
	{
		QString parseDataStr = parseDataGram;
		bool isSuccse = false;
		if (parseDataStr.trimmed().contains("OK", Qt::CaseInsensitive))
		{
			isSuccse = true;
		}
		emit signalSystemCmd(cmdType, parseDataGram, isSuccse);
		break;
	}
	case CmdSolidify:
	{
		QString parseDataStr = parseDataGram;
		bool isSuccse = false;
		if (parseDataStr.trimmed().contains("success", Qt::CaseInsensitive))
		{
			isSuccse = true;
		}
		emit signalSystemCmd(cmdType, parseDataGram, isSuccse);
		break;
	}
	case CmdAddrQuery:	// S12：0x10 地址查询（回复格式待飞控方，原样上抛）
	case CmdSpaceInfo:	// S12：0x11 空间信息（同上）
	{
		/* TS14：目标机按提案回二进制（count+addr[] / base+capacity），
		   二进制里不会有 "OK" —— 用"有没有回复"判成功，别把正常回包当失败。 */
		const bool isSuccse = !parseDataGram.isEmpty();
		emit signalSystemCmd(cmdType, parseDataGram, isSuccse);
		break;
	}
	case CmdDebugStatus:	// S04（A-2）：0x14 调试状态帧（U40 提案 v1，29 B 负载）
	{
		DebugStatus st;
		const DbgStatusParseResult pr = dbgStatusParse(
			reinterpret_cast<const uint8_t *>(parseDataGram.constData()),
			size_t(parseDataGram.size()), m_cpuId, st);

		if (pr == DBG_ST_OK)
		{
			emit signalDebugStatus(st);
			break;
		}

		/* 解不了就只留原始 hex，且 10 s 限流 —— 飞控方还没实现 0x14 时，
		   每帧一条告警会把控制台刷满，反而盖住真正有用的日志。 */
		const qint64 now = QDateTime::currentMSecsSinceEpoch();
		if (now - m_lastDbgStatusWarnMs >= 10000)
		{
			m_lastDbgStatusWarnMs = now;
			Log::warn(QString::fromLocal8Bit("%1：0x14 状态帧解析失败（%2），原始负载 %3")
				.arg(m_portInfo.m_cpuName)
				.arg(QString::fromLocal8Bit(dbgStatusParseText(pr)))
				.arg(QString::fromLatin1(parseDataGram.toHex(' '))));
		}
		break;
	}
	default:
		break;
	}

}

// ==================== U10b: ConfigTransmitter 接线 ====================

void MulticastThreadWork::initTxAdapter()
{
	mp_txAdapter = new ConfigTxAdapter();
	mp_txAdapter->setCpuId((uint8_t)m_cpuId);
	mp_txAdapter->setSender(&MulticastThreadWork::txSendFragmentBridge, this);

	/* A-5：下发超时按 configs/RunParams.xml 取值（启动时读一次，见 SITTool::initUI）。
	   文件缺失时 rpCurrent() 就是出厂默认 200 / 2000，行为与引入配置前一致。 */
	const RunParamsValues &rp = rpCurrent();
	mp_txAdapter->setTimeouts(rp.fragTimeoutMs, rp.commitTimeoutMs);

	// tick 定时器（50 ms，仅在下载中启动）
	mp_txTickTimer = new QTimer(this);
	connect(mp_txTickTimer, &QTimer::timeout, this, &MulticastThreadWork::slotTxTick);
}

void MulticastThreadWork::txSendFragmentBridge(void *ctx, uint8_t cpuId, uint16_t fragIdx,
                                                const uint8_t *data, size_t len)
{
	MulticastThreadWork *self = static_cast<MulticastThreadWork *>(ctx);
	if (!self || !self->mp_udpSocket)
		return;

	// 从 FragHeader 读 fragCnt / fragOff（大端，U09 口径；H-P0-4 必须校验完整 16 B 头避免越界）
	uint16_t fragCnt = 0;
	uint32_t fragOff = 0;
	if (len >= sizeof(sit_frag_header_t))
	{
		fragCnt = (uint16_t(data[8]) << 8) | uint16_t(data[9]);
		fragOff = (uint32_t(data[10]) << 24) | (uint32_t(data[11]) << 16) |
		          (uint32_t(data[12]) << 8)  |  uint32_t(data[13]);
	}

	// 包 0x33AA 命令帧（cmdType=0x12），FragHeader+数据放负载
	QByteArray payload(reinterpret_cast<const char *>(data), int(len));
	QByteArray frame = PackDataWork::makePackData(
		SIT_CMD_CFG_DOWNLOAD, (unsigned short)cpuId,
		(unsigned int)fragIdx, (unsigned int)fragCnt, (unsigned int)fragOff, payload);

	if (self->mp_udpSocket->state() == QUdpSocket::BoundState)
	{
		self->mp_udpSocket->writeDatagram(frame, self->m_multicastAddr, self->m_multicastPort);
	}
}

void MulticastThreadWork::slotStartConfigDownload(const QByteArray &blob, quint32 seq)
{
	if (!mp_txAdapter || blob.isEmpty())
		return;

	std::vector<uint8_t> vec(blob.constData(), blob.constData() + blob.size());
	const uint32_t nowMs = uint32_t(QDateTime::currentMSecsSinceEpoch());

	if (mp_txAdapter->start(vec, seq, nowMs))
	{
		if (mp_txTickTimer && !mp_txTickTimer->isActive())
			mp_txTickTimer->start(50);
	}
}

void MulticastThreadWork::slotApplyConfigPlan(quint32 seq, const QByteArray &planBlob)
{
	// 00c Step 7：把编译产物里的 group → {firstSlot, count} 交给回传解析与数据桥。
	// 不注入这张表，TxFrameReceiver / DebugDataBus 的查表永远失败，回传帧会被整帧丢弃。
	std::vector<TxGroupRange> txGroups;
	std::vector<DbusGroupRange> dbusGroups;

	const int count = planBlob.size() / 6;
	txGroups.reserve(size_t(count));
	dbusGroups.reserve(size_t(count));

	for (int i = 0; i < count; ++i)
	{
		const unsigned char *p =
			reinterpret_cast<const unsigned char *>(planBlob.constData()) + i * 6;

		const uint16_t groupId   = uint16_t((p[0] << 8) | p[1]);
		const uint16_t firstSlot = uint16_t((p[2] << 8) | p[3]);
		const uint16_t slotCount  = uint16_t((p[4] << 8) | p[5]);

		TxGroupRange tx;
		tx.groupId = groupId;
		tx.firstSlot = firstSlot;
		tx.count = slotCount;
		tx.valid = true;
		txGroups.push_back(tx);

		DbusGroupRange dbus;
		dbus.groupId = groupId;
		dbus.firstSlot = firstSlot;
		dbus.count = slotCount;
		dbus.valid = true;
		dbusGroups.push_back(dbus);
	}

	if (mp_txReceiver != nullptr)
	{
		mp_txReceiver->setGroupTable((uint8_t)m_cpuId, txGroups);
		mp_txReceiver->setSentConfigSeq(seq);
	}
	if (mp_dataBus != nullptr)
	{
		mp_dataBus->setGroupTable((uint8_t)m_cpuId, dbusGroups);
	}
}

void MulticastThreadWork::slotTxTick()
{
	if (!mp_txAdapter)
		return;

	const uint32_t nowMs = uint32_t(QDateTime::currentMSecsSinceEpoch());
	mp_txAdapter->tick(nowMs);

	const TxState st = mp_txAdapter->state();
	const int fragCnt = int(mp_txAdapter->fragCount());

	/* S06：发射进度信号（03 §3.2.4 黄「下发中（i/N 片）」）。
	   本槽 50 ms 一拍，只有"发片中 / 等整包回执"这两种状态有进度可言；
	   fragNo 取 1 基（第几片），界面直接显示 i/N。 */
	if (fragCnt > 0 && (st == TX_SENDING || st == TX_WAIT_COMMIT))
	{
		emit signalConfigDownloadProgress(m_cpuId, int(mp_txAdapter->currentFragIdx()) + 1, fragCnt);
	}

	// 检查是否结束
	if (st == TX_DONE || st == TX_FAILED)
	{
		if (mp_txTickTimer && mp_txTickTimer->isActive())
			mp_txTickTimer->stop();

		const bool ok = (st == TX_DONE);
		const int reason = int(mp_txAdapter->failReason());

		// 成功时把进度补到 N/N：停等最后一拍的 ack 与状态切换在同一拍里发生，
		// 上面那句来不及发末片进度，状态条会停在 (N-1)/N。
		if (ok && fragCnt > 0)
		{
			emit signalConfigDownloadProgress(m_cpuId, fragCnt, fragCnt);
		}

		emit signalConfigDownloadResult(m_cpuId, ok, reason,
			(fragCnt > 0) ? int(mp_txAdapter->currentFragIdx()) + 1 : 0);
	}
}

// ==================== U11: TxFrameReceiver ====================

void MulticastThreadWork::initTxReceiver()
{
	mp_txReceiver = new TxFrameReceiver();
	// 组表与 sentConfigSeq 由上层（U12/U17）通过 setGroupTable / setSentConfigSeq 注入
}

// ==================== U12: DebugDataBus ====================

void MulticastThreadWork::initDataBus()
{
	mp_dataBus = new DebugDataBus();
	mp_dataBus->setPushCallback(&MulticastThreadWork::dataBusPushBridge, this);

	// 20 ms 合并推送定时器
	mp_dataBusTimer = new QTimer(this);
	connect(mp_dataBusTimer, &QTimer::timeout, this, [this]() {
		if (mp_dataBus) mp_dataBus->tick();
	});
	mp_dataBusTimer->start(20);
}

void MulticastThreadWork::dataBusPushBridge(void *ctx, uint8_t cpuId, uint32_t dirtyCount)
{
	MulticastThreadWork *self = static_cast<MulticastThreadWork *>(ctx);
	if (self)
		emit self->signalDataSnapshotPushed(int(cpuId), dirtyCount);
}

/* ==================== S05：状态条统计出口 ==================== */

quint64 MulticastThreadWork::lastRxMs() const
{
	// 数据桥在 onFrameReceived 里记 lastRxMs；没建好或没收到过都返回 0
	if (mp_dataBus == nullptr)
	{
		return 0;
	}
	return quint64(mp_dataBus->lastRxMs((uint8_t)m_cpuId));
}

bool MulticastThreadWork::txPacketStats(quint32 &totalFrames, quint32 &gapPackets) const
{
	totalFrames = 0;
	gapPackets = 0;

	if (mp_txReceiver == nullptr)
	{
		return false;
	}

	const TxRecvStats stat = mp_txReceiver->stats((uint8_t)m_cpuId);
	totalFrames = stat.totalFrames;
	gapPackets = stat.gapPackets;
	return true;
}

quint16 MulticastThreadWork::lastPktSeq() const
{
	if (mp_txReceiver == nullptr)
	{
		return 0;
	}
	return quint16(mp_txReceiver->lastPktSeq((uint8_t)m_cpuId));
}

quint32 MulticastThreadWork::txConfigMismatchCount() const
{
	if (mp_txReceiver == nullptr)
	{
		return 0;
	}
	return quint32(mp_txReceiver->stats((uint8_t)m_cpuId).configMismatch);
}

bool MulticastThreadWork::txLastFrameConfigMatched() const
{
	if (mp_txReceiver == nullptr)
	{
		return true;
	}
	return mp_txReceiver->lastFrameConfigMatched((uint8_t)m_cpuId);
}

