#ifndef MULTICASTTHREADWORK_H
#define MULTICASTTHREADWORK_H

#include <QObject>
#include <QTimer>
#include <QThread>
#include <QUdpSocket>
#include <QHostInfo>

#include "../data/DataManager.h"
#include "../UMSimConvertForward.h"
#include "../UMSimConvertTools.h"
#include "../data/enumMacro.h"

class MulticastThreadWork : public QObject
{
	Q_OBJECT

public:
	MulticastThreadWork(int multicastPort, DataType dataType, QObject *parent = nullptr);
	~MulticastThreadWork();

	DataType getCurDataType() { return m_curDataType; }	//获取当前数据类型

signals:

public slots:
	void slotStart();		// 启动线程
	void slotStop();		// 关闭线程
	void slotReadyRead();	// 组播接收数据
	void slotTimeout();

private:
	// 当前数据类型
	DataType m_curDataType;

	//初始化组播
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
};

#endif // MULTICASTTHREADWORK_H
