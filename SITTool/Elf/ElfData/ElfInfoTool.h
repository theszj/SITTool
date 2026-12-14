#pragma once

/*
	Task 工具
*/

#include <QString>
#include <QDir>
#include <QFile>
#include <QList>
#include <QFileInfo>

#include "../../SITToolTools.h"
#include "../../PlotUI/PlotDetailInfo.h"
#include "GlobalVarInfo.h"

// 存储TaskDetailInfo.xml文件名称
const QString TaskDetailInfoFileName = QStringLiteral("TaskDetailInfo.xml");

/*
	ELF
		Task
			{TaskName}
				rawdata/{elfFile}/{yyyy-MM-dd}.data
				TaskDetailInfo.txt
	ICD
		Task
			{TaskName}
				rawdata/{PacketName}/{yyyy-MM-dd}.data
				TaskDetailInfo.txt
*/
const QString getTaskBaseDir(const QString &type); // type: elf, icd
const QString getTaskPath(const QString &type, const QString &taskName);
const QString getTaskRawdataPath(const QString &type, const QString &tastName);  // {taskDir}/rawdata
const QString getTaskDetailInfoFilePath(const QString &type, const QString &taskName); // type: elf, icd

QList<QString> getTaskNameList(const QString &type); // type: elf, icd
bool deleteTaskName(const QString &type, const QString &taskName);	// 删除任务（整个任务目录）

/*
	ElfGraphItem <->GVNameType
*/
QList<ElfGraphItem> gvNameTypeToElfGraphItem(const QList<GVNameType> &typeList);
QList<GVNameType> elfGraphItemToGVNameType(const QList<ElfGraphItem> &itemList);


// 获取此Elf任务所涉及的全局变量名称(去重了的)
const QList<QString> getElfAllVarName(const ElfTaskDetailInfo &elfTaskInfo);
