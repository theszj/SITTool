#pragma once

#include <QString>
#include <QList>
#include <QFile>
#include <QDebug>
#include <QDateTime>
#include <QThread>
#include <QFile>
#include <QFileInfo>

#include "SITToolForward.h"
#include "SITToolTools.h"
#include "DataManager.h"

/*
	数据存储的Worker
		从DataOperWorker接收数据
		存储到对应的二进制文件中
		是否在每一帧添加时间戳，由FrameDataAddTimestamp决定

	存储路径
	elf:
		{app}/data/ELF/Task
			{taskName}/rawdata/{elffile}/{yyyy-MM-dd}.data
	icd:
		{app}/data/ICD/Task
			{taskName}/rawdata/{packetName}/{yyyy-MM-dd}.data
*/
class DataSaveWorker :public QObject
{
	Q_OBJECT

public:
	DataSaveWorker(QObject * parent = Q_NULLPTR);
	~DataSaveWorker();

	void setSaveInfo(const QString &savePath, const QString &saveFileNamePrefix);


signals:
	void signalAutoStop();

public slots:
	void slotStartSave();
	void slotStopSave();

	void slotAutoStopSave();

	void slotDataSave(const QByteArray &data);

private:
	bool m_isSaving = false;			// 是否正在存储

	// FTI
	QFile* mp_file = nullptr;			// 保存QFile*的列表
	QString m_savePath;					// 存储的路径
	QString m_saveFileNamePrefix;		// 存储文件的前缀
	QString m_saveFileName;				// 存储文件名称

	QList<QByteArray> m_dataList; //存储数据
	QTimer *m_saveDataTimer = nullptr;
	int m_maxSaveTimerMS = 900000;
};
