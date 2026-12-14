#ifndef DATAMANAGER_H
#define DATAMANAGER_H

#include <QObject>
#include "UMSimConvertForward.h"
#include "ConfigInfo.h"

class DataManager : public QObject
{
	Q_OBJECT

public:
	static DataManager *getInstance() { return &m_instance; }
	~DataManager();

	// 配置信息
	ConfigInfo m_configInfo;
	void initConfigInfo();
	void saveConfigInfo();


	bool m_languageStatus = false;	//中文：true    英文：false（中英文切换）

	QReadWriteLock m_sendStatusMapLock;
	QHash<DataType, SendStatus> m_sendStatusMap;		//key:CPU名		value:发送结构体（发送状态，发送数据）

														/*
														CC1CPU1接收数据（循环队列）
														*/
	QReadWriteLock m_cc1Cpu1DataMapLock;
	CircularQueue<QByteArray, 1024> m_receiveQueueCC1Cpu1CircularQueue;

	/*
	CC1CPU2接收数据
	*/
	QReadWriteLock m_cc1Cpu2DataMapLock;
	CircularQueue<QByteArray, 1024> m_receiveQueueCC1Cpu2CircularQueue;

	/*
	CC2CPU1接收数据（循环队列）
	*/
	QReadWriteLock m_cc2Cpu1DataMapLock;
	CircularQueue<QByteArray, 1024> m_receiveQueueCC2Cpu1CircularQueue;

	/*
	CC2CPU2接收数据
	*/
	QReadWriteLock m_CC2Cpu2DataMapLock;
	CircularQueue<QByteArray, 1024> m_receiveQueueCC2Cpu2CircularQueue;

	/*
	CC3CPU1接收数据
	*/
	QReadWriteLock m_CC3Cpu1DataMapLock;
	CircularQueue<QByteArray, 1024> m_receiveQueueCC3Cpu1CircularQueue;

	/*
	CC3CPU2接收数据
	*/
	QReadWriteLock m_CC3Cpu2DataMapLock;
	CircularQueue<QByteArray, 1024> m_receiveQueueCC3Cpu2CircularQueue;

	/*
	CC4CPU1接收数据
	*/
	QReadWriteLock m_CC4Cpu1DataMapLock;
	CircularQueue<QByteArray, 1024> m_receiveQueueCC4Cpu1CircularQueue;

	/*
	CC4CPU2接收数据
	*/
	QReadWriteLock m_CC4Cpu2DataMapLock;
	CircularQueue<QByteArray, 1024> m_receiveQueueCC4Cpu2CircularQueue;
private:
	DataManager(QObject *parent = nullptr);
	static DataManager m_instance;



};

#endif // DATAMANAGER_H
