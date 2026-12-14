#include "DataSaveWorker.h"

DataSaveWorker::DataSaveWorker(QObject * parent /*= Q_NULLPTR*/)
	:QObject(parent)
{
}

DataSaveWorker::~DataSaveWorker()
{

}


void DataSaveWorker::setSaveInfo(const QString &savePath, const QString &saveFileNamePrefix)
{
	m_savePath = savePath;
	m_saveFileNamePrefix = saveFileNamePrefix;
}

void DataSaveWorker::slotStartSave()
{
	m_saveFileName = QString("%1_%2.fti").arg(m_saveFileNamePrefix).arg(QDateTime::currentDateTime().toString("yyyy-MM-dd_hhmmss"));
	QString log = QString::fromLocal8Bit("开始记录数据。存储路径：%1。文件名称：%2").arg(m_savePath).arg(m_saveFileName);
	Log::info(log);

	m_isSaving = true;
}

void DataSaveWorker::slotStopSave()
{
	QString fullName = QString("%1/%2").arg(m_savePath).arg(m_saveFileName);

	if (!QFile::exists(fullName))
	{
		QFile tempFile(fullName);
		tempFile.open(QIODevice::WriteOnly);
		tempFile.close();
	}
	mp_file = new QFile(fullName);
	mp_file->open(QIODevice::Append);

	for (QByteArray data : m_dataList)
	{
		mp_file->write(data);
	}

	if (mp_file)
	{
		QString log = QString::fromLocal8Bit("结束记录数据。存储路径：%1。文件名称：%2").arg(m_savePath).arg(m_saveFileName);
		Log::info(log);
		mp_file->flush();
		mp_file->close();
		mp_file = nullptr;
	}
	m_isSaving = false;
}

void DataSaveWorker::slotAutoStopSave()
{
	slotStopSave();
	emit signalAutoStop();
}

void DataSaveWorker::slotDataSave(const QByteArray &data)
{
	if (!m_isSaving)
	{
		return;
	}

	if (m_saveDataTimer == nullptr)
	{
		m_saveDataTimer = new QTimer(nullptr);
		m_saveDataTimer->setTimerType(Qt::PreciseTimer);
		connect(m_saveDataTimer, &QTimer::timeout, this, &DataSaveWorker::slotAutoStopSave);
	}
	m_saveDataTimer->start(m_maxSaveTimerMS);

	if (mp_file)
	{
#ifdef FrameDataAddTimestamp
		// 写入时间戳
		qint64 timestamp = QDateTime::currentMSecsSinceEpoch();
		mp_file->write((char*)&timestamp, sizeof(timestamp));
#endif 

		// 写帧数据
		mp_file->write(data);
	}
}