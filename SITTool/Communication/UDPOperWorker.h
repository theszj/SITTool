#pragma once

/*
	UDPOperWorker —— UDP 通信工作线程（项目内文件）

	从原 common/MLFT_Tools/Communication/UDPOperWorker.h 移入本项目（SITTool），
	与 MLFT_Tools 项目彻底解耦。

	用途：SynchroDebugManagerUI 的子系统 UDP 通信（运行在独立 QThread）。
*/

#include <QObject>
#include <QThread>
#include <QUdpSocket>

/* 软件类型枚举（原 MLFT_Tools 定义，此处本地化） */
enum SoftWareType
{
	MonitoringSoftware = 0,	// 监控软件
	SoftWare = 1,			// 被测软件
};

class UDPOperWorker : public QObject
{
	Q_OBJECT

public:
	explicit UDPOperWorker(int softwareType = MonitoringSoftware,
	                       int targetSoftware = SoftWare,
	                       QObject *parent = nullptr);
	~UDPOperWorker();

signals:
	void signalDataReceived(const QByteArray &data);

public slots:
	void slotStartDeal();
	void slotStopDeal();

private:
	int m_softwareType;
	int m_targetSoftware;
	bool m_running = false;

	QUdpSocket *mp_udpSocket = nullptr;
};
