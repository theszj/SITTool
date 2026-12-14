#include "MulticastThreadWork.h"
#include "../UMSimConvertTools.h"

#include <iostream>
#include <iomanip>

MulticastThreadWork::MulticastThreadWork(int multicastPort, DataType dataType, QObject *parent /*= nullptr*/)
	: QObject(parent), m_multicastPort(multicastPort), m_curDataType(dataType)
{
	initMulticast();
}

MulticastThreadWork::~MulticastThreadWork()
{
}

void MulticastThreadWork::slotStart()
{
	DataManager* dataManager = DataManager::getInstance();
	ConfigInfo& info = dataManager->m_configInfo;
	
	QString multicastIP = info.getMulticastIP();

	QString localIP = info.getLocalIP();
	m_localAddr = QHostAddress(localIP);

	m_multicastAddr = QHostAddress(multicastIP);

	QString multicastName;
	switch (m_curDataType)
	{
	case DT_CC1CPU1:
		multicastName = QString::fromLocal8Bit("FCC1CPU1");
		break;
	case DT_CC1CPU2:
		multicastName = QString::fromLocal8Bit("FCC1CPU2");
		break;
	case DT_CC2CPU1:
		multicastName = QString::fromLocal8Bit("FCC2CPU1");
		break;
	case DT_CC2CPU2:
		multicastName = QString::fromLocal8Bit("FCC2CPU2");
		break;
	case DT_CC3CPU1:
		multicastName = QString::fromLocal8Bit("FCC3CPU1");
		break;
	case DT_CC3CPU2:
		multicastName = QString::fromLocal8Bit("FCC3CPU2");
		break;
	case DT_CC4CPU1:
		multicastName = QString::fromLocal8Bit("BFCCCPU1");
		break;
	case DT_CC4CPU2:
		multicastName = QString::fromLocal8Bit("BFCCCPU2");
		break;
	default:
		break;
	}
	{
		//组播

		// 绑定端口
		if (mp_udpSocket->bind(QHostAddress::AnyIPv4, m_multicastPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint))
		{
			// 加入组播
			if (mp_udpSocket->joinMulticastGroup(m_multicastAddr))
			{

				QString message;
				if (dataManager->m_languageStatus)
				{
					message = QString::fromLocal8Bit("%1：加入组播成功, 本机IP:%3, 网络IP：%4, Port：%5")
						.arg(multicastName).arg(localIP).arg(multicastIP).arg(m_multicastPort);
				}
				else
				{
					message = QString::fromLocal8Bit("%1：join multicast success, localIP:%3, multicastIP：%4, Port：%5")
						.arg(multicastName).arg(localIP).arg(multicastIP).arg(m_multicastPort);
				}

				Log::info(message);
				initTimer();
			}
			else
			{
				// 组播加入失败
				closeMulticast();

				QString message;
				if (dataManager->m_languageStatus)
				{
					message = QString::fromLocal8Bit("%1：组播加入失败, 本机IP:%3, 网络IP：%4, Port：%5")
						.arg(multicastName).arg(localIP).arg(multicastIP).arg(m_multicastPort);
				}
				else
				{
					message = QString::fromLocal8Bit("%1：join multicast failed, 本机IP:%3, 网络IP：%4, Port：%5")
						.arg(multicastName).arg(localIP).arg(multicastIP).arg(m_multicastPort);
				}
				Log::warn(message);
			}
		}
		else
		{
			// 组播端口绑定失败
			QString message;
			if (dataManager->m_languageStatus)
			{
				message = QString::fromLocal8Bit("%1：组播端口绑定失败, 端口号：%3")
					.arg(multicastName).arg(m_multicastPort);
			}
			else
			{
				message = QString::fromLocal8Bit("%1：multicast port bind failed, IP：%3, Port：%4")
					.arg(multicastName).arg(multicastIP).arg(m_multicastPort);
			}
			Log::warn(message);
		}
	}

	//// 绑定端口
	//if (mp_udpSocket->bind(QHostAddress::AnyIPv4, m_multicastPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint))
	//{
	//	QString message;
	//	if (dataManager->m_languageStatus)
	//	{
	//		message = QString::fromLocal8Bit("%1 %2：加入组播成功, 本机IP:%3, 网络IP：%4, Port：%5")
	//			.arg(multicastName).arg(portTypeText).arg(localIP).arg(multicastIP).arg(m_multicastPort);
	//		initTimer();
	//	}
	//	else
	//	{
	//		message = QString::fromLocal8Bit("%1 %2：join multicast success, localIP:%3, multicastIP：%4, Port：%5")
	//			.arg(multicastName).arg(portTypeText).arg(localIP).arg(multicastIP).arg(m_multicastPort);
	//	}

	//	Log::info(message);
	//}
	//else
	//{
	//	// 组播端口绑定失败
	//	QString message;
	//	if (dataManager->m_languageStatus)
	//	{
	//		message = QString::fromLocal8Bit("%1 %2：组播端口绑定失败, 端口号：%3")
	//			.arg(multicastName).arg(portTypeText).arg(m_multicastPort);
	//	}
	//	else
	//	{
	//		message = QString::fromLocal8Bit("%1 %2：multicast port bind failed, IP：%3, Port：%4")
	//			.arg(multicastName).arg(portTypeText).arg(multicastIP).arg(m_multicastPort);
	//	}
	//	Log::warn(message);
	//}
}

void MulticastThreadWork::slotStop()
{
	closeMulticast();
}


void MulticastThreadWork::slotReadyRead()
{
	while (mp_udpSocket->hasPendingDatagrams())
	{
		QByteArray dataGram;
		dataGram.resize(mp_udpSocket->pendingDatagramSize());
		QHostAddress peerAddr;
		quint16 peerPort;
		mp_udpSocket->readDatagram(dataGram.data(), dataGram.size(), &peerAddr, &peerPort);

		DataManager* dataManager = DataManager::getInstance();
		switch (m_curDataType)
		{
		case DT_CC1CPU1:
			dataManager->m_receiveQueueCC1Cpu1CircularQueue.enqueue(dataGram);
			break;
		case DT_CC1CPU2:
			dataManager->m_receiveQueueCC1Cpu2CircularQueue.enqueue(dataGram);
			break;
		case DT_CC2CPU1:
			dataManager->m_receiveQueueCC2Cpu1CircularQueue.enqueue(dataGram);
			break;
		case DT_CC2CPU2:
			dataManager->m_receiveQueueCC2Cpu2CircularQueue.enqueue(dataGram);
			break;
		case DT_CC3CPU1:
			dataManager->m_receiveQueueCC3Cpu1CircularQueue.enqueue(dataGram);
			break;
		case DT_CC3CPU2:
			dataManager->m_receiveQueueCC3Cpu2CircularQueue.enqueue(dataGram);
			break;
		case DT_CC4CPU1:
			dataManager->m_receiveQueueCC4Cpu1CircularQueue.enqueue(dataGram);
			break;
		case DT_CC4CPU2:
			dataManager->m_receiveQueueCC4Cpu2CircularQueue.enqueue(dataGram);
			break;
		}
	}
}

void MulticastThreadWork::slotTimeout()
{
	DataManager *dataManager = DataManager::getInstance();

	dataManager->m_sendStatusMapLock.lockForRead();
	SendStatus status = dataManager->m_sendStatusMap.value(m_curDataType);
	dataManager->m_sendStatusMapLock.unlock();

	if (status.m_status)
	{
		for (int i = 0; i < status.m_sendArrayVector.size(); i++)
		{
			mp_udpSocket->writeDatagram(status.m_sendArrayVector.at(i), m_multicastAddr, m_multicastPort);
		}
		status.m_status = false;
		status.m_sendArrayVector.clear();

		dataManager->m_sendStatusMapLock.lockForWrite();
		dataManager->m_sendStatusMap.insert(m_curDataType, status);
		dataManager->m_sendStatusMapLock.unlock();
	}
}

void MulticastThreadWork::initMulticast()
{
	mp_udpSocket = new QUdpSocket(this);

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

	mp_timer->start(10);
}

