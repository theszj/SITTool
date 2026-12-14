#ifndef PARSEDATAWORKER_H
#define PARSEDATAWORKER_H

#include <QObject>
#include <QTimer>
#include <QHash>

#include "../data/DataManager.h"
#include "../data/ConfigInfo.h"
#include "../UMSimConvertForward.h"
#include "../UMSimConvertTools.h"

class ParseDataWorker : public QObject
{
	Q_OBJECT

public:
	ParseDataWorker(DataType type, QObject *parent = Q_NULLPTR);
	~ParseDataWorker();

public slots:
	void slotStart();
	void slotStop();
	void slotParseTimeout();

signals:
	void signalFinishParseData();
	void signalStructureOk(DataType type);

private:
	int m_parseTimeInMS;
	QTimer *mp_parseTimer = nullptr;
	void initParseTimer();

	DataType m_curDataType;
	void doParseData(CircularQueue<QByteArray, 1024> &dataCircularQueue, QReadWriteLock& mapLock, DataType type);

	DataManager *mp_dataManager = nullptr;
	void initDataManager();

	double m_var = 2000;
	double m_var1 = 1000;
	int gint = 1000;

	QFile m_file;
};

#endif // PARSEDATAWORKER_H
