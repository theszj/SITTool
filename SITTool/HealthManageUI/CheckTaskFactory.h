#pragma once
#include <QRunnable>
#include <QThreadPool>
#include <QList>
#include <QDebug>
//任务
class CheckTask : public QObject, public QRunnable
{
	Q_OBJECT
public:
	CheckTask(QObject *object, const QString &finishFunName, unsigned int checkItemID);
	virtual ~CheckTask() {}
	virtual void run() {}

	QObject *mp_object = nullptr;
	QString m_finishFunName;
	unsigned int m_checkItemID;
	QStringList m_checkName;
};

/*
	软件运行环境检查
*/
class SoftWareInfoTask : public CheckTask
{
	Q_OBJECT
public:
	SoftWareInfoTask(QObject *object, const QString &finishFunName, unsigned int checkItemID) : CheckTask(object, finishFunName, checkItemID)
	{
	}
	void run() override;
};


/*
	以太网连通信
*/
class UDPConnectivityTask : public CheckTask
{
	Q_OBJECT
public:
	UDPConnectivityTask(QObject *object, const QString &finishFunName, unsigned int checkItemID) : CheckTask(object, finishFunName, checkItemID)
	{
	}
	void run() override;
};

/*
	板卡连通信检查
*/
class CardConnectivityTask : public CheckTask
{
	Q_OBJECT
public:
	CardConnectivityTask(QObject *object, const QString &finishFunName, unsigned int checkItemID) : CheckTask(object, finishFunName, checkItemID)
	{
	}
	void run() override;
};



//测试任务工厂类
enum TaskType
{
	TN_SoftWareInfo,			//软件信息
	TN_CardConnectivity,		//板卡连通性
	TN_UDPConnectivity,			//网络连通性
};

class CheckTaskFactory
{
public:
	static CheckTask* createCheckTask(TaskType type, QObject *object, const QString &finishFunName, unsigned int checkItemID)
	{
		CheckTask* task = nullptr;
		switch (type)
		{
		case TN_SoftWareInfo:
			task =  new SoftWareInfoTask(object, finishFunName, checkItemID);
			break;
		case TN_CardConnectivity:
			task = new CardConnectivityTask(object, finishFunName, checkItemID);
			break;
		case TN_UDPConnectivity:
			task = new UDPConnectivityTask(object, finishFunName, checkItemID);
			break;
		default:
			break;
		}
		return task;
	}
};