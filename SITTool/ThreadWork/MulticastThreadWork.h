#ifndef MULTICASTTHREADWORK_H
#define MULTICASTTHREADWORK_H

#include <QObject>
#include <QTimer>
#include <QThread>
#include <QUdpSocket>
#include <QHostInfo>

#include "../data/DataManager.h"
#include "../SITToolForward.h"
#include "../SITToolTools.h"
#include "../data/ConfigInfo.h"
#include "../data/debugconfig/DebugStatusMeta.h"	// S04：0x14 状态帧（纯 C++ + 元类型声明）

// 前向声明（ConfigTransmitter.h 含 proto_def.h，不得进入 Q_OBJECT 头）
class ConfigTxAdapter;
class TxFrameReceiver;
class DebugDataBus;

//执行线程与线程的共享内存数据
class SharedMemoryOfRead
{
public:
	bool m_readding = false;
	QMutex * mp_readMutex;
	

	QByteArray getReceieData();
	void setReceieData(QByteArray & receieData);
private:
	QByteArray m_receieData = nullptr;

};

class MulticastThreadWork : public QObject
{
	Q_OBJECT

public:
	// cpuId = 协议 CPU 号（0..7，对应 Multicast_Configs.xml 的 id 属性），非列表下标
	MulticastThreadWork(int cpuId, QObject *parent = nullptr);
	~MulticastThreadWork();


signals:

	void signalDataReceive(short cmdType, short cpuId, int dataNumber, int totalNumber, int checkSum, uint32_t address, QByteArray payload);

	//回复帧
	void signalOperationControlCmdAck(const CmdType &cmdType, const QByteArray & payload, bool isSuccse);		//运行 停止 复位 复位-停止 写入值回复帧
	void signalSystemCmd(const CmdType &cmdType, const QByteArray & payload, bool isSuccse);		// 固化 构型

public slots:
	void slotStart();		// 启动线程
	void slotStop();		// 关闭线程
	void slotReadyRead();	// 组播接收数据
	void slotTimeout();

	//下发数据帧
	void slotSendSystemCmd(const CmdType &cmdType, unsigned int currentFrameCount, unsigned int totalFrameCounts, unsigned int address, const QByteArray & payload);

	// 配置下发（U10b：ConfigTransmitter 信号壳）
	void slotStartConfigDownload(const QByteArray &blob, quint32 seq);
	void slotTxTick();

	/* 00c Step 7：注入本次下发的组表与配置序号（编译成功后由界面层调用）。
	   planBlob 每 6 字节一条：groupId / firstSlot / count（各 u16 大端）。
	   必须在下发前调用——不注入组表，回传解析会因查不到组而丢弃所有帧。 */
	void slotApplyConfigPlan(quint32 seq, const QByteArray &planBlob);

signals:
	// 配置下发进度与结果（U17 状态条可连接）
	// S06：fragNo 是 **1 基**的当前片号（1..fragCnt）；停等重传时同一片会重复上报同一 fragNo，
	// 上层按"文案变化才刷界面"去重即可，不必按次数累加。
	void signalConfigDownloadProgress(int cpuId, int fragNo, int fragCnt);
	void signalConfigDownloadResult(int cpuId, bool success, int failReason, int lastFragNo);
	// U11: 回传配置序号不一致（设备仍在跑旧配置）
	void signalTxConfigMismatch(int cpuId, quint32 sentConfigSeq);
	// U12: 数据桥合并推送（50 Hz 快照，UI 连接此信号后读快照）
	void signalDataSnapshotPushed(int cpuId, quint32 dirtyCount);

	/* S04（A-2）：0x14 调试状态帧已解析成功。
	   st.cpuId 是负载自报的号（与帧头做过交叉校验），sender 仍是本 worker。
	   只在 magic/ver/CPU/CRC 全过时才发 —— 脏帧不上界面，原始 hex 由 worker 写日志。 */
	void signalDebugStatus(const DebugStatus &st);

private:
	// D1: 协议 CPU 号与列表下标分离
	int m_cpuId;					// 协议 CPU 号（0..7），用于帧内 cpuId 字段
	int m_cpuIndex = -1;			// 在 m_portInfoList 中的下标（initMulticast 查表得到）
	MulticastPortInfo m_portInfo;

	// 初始化组播
	QUdpSocket* mp_udpSocket = nullptr;
	QHostAddress m_localAddr;		// 本机IP
	QHostAddress m_multicastAddr;	// 组播IP
	int m_multicastPort = 0;		// 组播端口
	void initMulticast();

	//退出组播
	void closeMulticast();

	//定时发送
	int m_sendTime = 0;	// 发送周期
	QTimer *mp_timer = nullptr;
	void initTimer();

	//接收数据解析（三路分派）
	void parseProtocolFrame(const QByteArray &payload);
	void parseCmdAckFrame(const QByteArray &payload);	// 0x44AA 请求-应答解析（原 parseProtocolFrame 主体）
	void logUnknownFrameRateLimited(quint16 head);		// 未知帧限流告警（10 s 一条）

	// 三路分派计数器（判据：三分支计数正确）
	quint32 m_cmdAckCount = 0;
	quint32 m_txFrameCount = 0;
	quint32 m_unknownFrameCount = 0;
	qint64  m_lastUnknownWarnMs = 0;
	qint64  m_lastDbgStatusWarnMs = 0;	// S04：0x14 解析失败告警限流（10 s 一条）
	qint64  m_lastAckParseWarnMs = 0;	// 0x44AA 组包解析失败告警限流（10 s 一条）

	// U10b: ConfigTransmitter 适配器
	ConfigTxAdapter *mp_txAdapter = nullptr;
	QTimer *mp_txTickTimer = nullptr;	// 50 ms tick 驱动
	void initTxAdapter();
	static void txSendFragmentBridge(void *ctx, uint8_t cpuId, uint16_t fragIdx,
	                                  const uint8_t *data, size_t len);

	// U11: 回传帧接收器
	TxFrameReceiver *mp_txReceiver = nullptr;
	void initTxReceiver();

	// U12: 数据桥
	DebugDataBus *mp_dataBus = nullptr;
	QTimer *mp_dataBusTimer = nullptr;	// 20 ms 合并推送
	void initDataBus();
	static void dataBusPushBridge(void *ctx, uint8_t cpuId, uint32_t dirtyCount);

public:
	/* S01：把数据桥交给界面读快照。
	   生命周期由本对象持有（线程结束时随 worker 一起销毁），界面只在收到
	   signalDataSnapshotPushed 之后读一次，不能缓存指针跨停止使用。
	   读法与 DebugDataBus.h 声明的一致：UI 线程单次读，不加锁。 */
	const DebugDataBus *dataBus() const { return mp_dataBus; }

	/* S05：本 CPU 最近一次收到回传帧的时刻（ms，0 = 从未收到）。
	   用于状态条的"在线数 / 数据中断"判定 —— 不靠 UI 自己计时，以数据桥的收包时刻为准。 */
	quint64 lastRxMs() const;

	/* S05：回传统计里的两个计数（丢包率 = gapPackets / (totalFrames + gapPackets)）。
	   只取两个整数、不把 TxRecvStats 引进本头文件（保持"proto_def.h 不进 Q_OBJECT 头"的约定）。
	   返回 false = 接收器还没建好。 */
	bool txPacketStats(quint32 &totalFrames, quint32 &gapPackets) const;

	/* S07：最后收到的回传包序号（0 = 还没收到过），异常日志的"包号"栏用。 */
	quint16 lastPktSeq() const;

	/* S09：配置序号不一致的累计帧数（flags.bit7 与本次下发 seq 不符）。
	   注意：这是进程内累计值，只增不减；记录门控已改用 0x14 生效 seq 与
	   txLastFrameConfigMatched()，本值保留用于统计/自动记录兜底基线。 */
	quint32 txConfigMismatchCount() const;

	/* 记录门控修复：最近一帧合法回传的配置序号是否与本次下发一致（非粘滞）。
	   接收器还没建好时返回 true（与累计计数返回 0 同口径，不拦截）。 */
	bool txLastFrameConfigMatched() const;
};

#endif // MULTICASTTHREADWORK_H
