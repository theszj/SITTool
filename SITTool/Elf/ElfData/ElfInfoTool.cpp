#include "ElfInfoTool.h"
#include "../../data/DataManager.h"
#include "../../SITToolForward.h"

const QString getTaskBaseDir(const QString &type)
{
	QString TypeName = "ELF";
	if (type == "icd")
	{
		TypeName = "ICD";
	}
	QString taskDir = QString("%1/%2/%3").arg(ApplicationTools::getDataPath()).arg(TypeName).arg(QString("Task"));
	return taskDir;
}

const QString getTaskPath(const QString &type, const QString &taskName)
{
	QString result = QString("%1/%2").arg(getTaskBaseDir(type)).arg(taskName);
	return result;
}

const QString getTaskRawdataPath(const QString &type, const QString &tastName)
{
	QString result = QString("%1/rawdata").arg(getTaskPath(type, tastName));
	return result;
}

const QString getTaskDetailInfoFilePath(const QString &type, const QString &taskName)
{
	QString result = QString("%1/%2/%3").arg(getTaskBaseDir(type)).arg(taskName).arg(TaskDetailInfoFileName);
	return result;
}

QList<QString> getTaskNameList(const QString &type)
{
	QList<QString> taskNameList;

	QDir dir(getTaskBaseDir(type));
	QList<QFileInfo> fileInfoList = dir.entryInfoList(QDir::AllDirs | QDir::NoDotAndDotDot, QDir::Name);
	for (int i = 0; i < fileInfoList.size(); ++i)
	{
		const QFileInfo &fileInfo = fileInfoList[i];
		if (fileInfo.isDir())
		{
			QString detailInfoPath = QString("%1/%2").arg(fileInfo.absoluteFilePath()).arg(TaskDetailInfoFileName);
			if (QFile::exists(detailInfoPath))
			{
				taskNameList.append(fileInfo.fileName());
			}
		}
	}

	return taskNameList;
}

bool deleteTaskName(const QString &type, const QString &taskName)
{
	QString taskPath = QString("%1/%2").arg(getTaskBaseDir(type)).arg(taskName);
	return ApplicationTools::deleteFile(taskPath);	
}

QList<ElfGraphItem> gvNameTypeToElfGraphItem(const QList<GVNameType> &typeList)
{
	QList<ElfGraphItem> result;

	for (int i = 0; i < typeList.size(); ++i)
	{
		const GVNameType &type = typeList[i];
		result.append(ElfGraphItem(type.m_varName, type.m_varType));
	}

	return result;
}

QList<GVNameType> elfGraphItemToGVNameType(const QList<ElfGraphItem> &itemList)
{
	QList<GVNameType> result;

	for (int i = 0; i < itemList.size(); ++i)
	{
		const ElfGraphItem &item = itemList[i];
		result.append(GVNameType(item.m_varName, item.m_varType));
	}

	return result;
}

const QList<QString> getElfAllVarName(const ElfTaskDetailInfo &elfTaskInfo)
{
	QList<QString> varNameList;

	DataManager *dataManager = DataManager::getInstance();

	/*
		规则
		普通绘图
		多变量比较绘图
		多通道比较绘图
	*/

	// 规则
	for (int i = 0; i < elfTaskInfo.m_ruleNameList.size(); ++i)
	{
		const QString &ruleName = elfTaskInfo.m_ruleNameList[i];
		/*if (dataManager->m_curRuleNameRuleInfoMap.contains(ruleName))
		{
			const RuleInfo &ruleInfo = dataManager->m_curRuleNameRuleInfoMap[ruleName];
			QList<QString> tempList = ruleInfo.getAllElfVarName();
			for (int j = 0; j < tempList.size(); ++j)
			{
				if (!varNameList.contains(tempList[j]))
				{
					varNameList.append(tempList[j]);
				}
			}
		}*/
	}

	// 普通绘图, 多变量比较绘图, 多通道比较绘图
	for (int i = 0; i < elfTaskInfo.m_generalGraphList.size(); ++i)
	{
		const QString &varName = elfTaskInfo.m_generalGraphList[i].m_varName;
		if (!varNameList.contains(varName))
		{
			varNameList.append(varName);
		}
	}
	for (int i = 0; i < elfTaskInfo.m_compareGraphList.size(); ++i)
	{
		const QList<ElfGraphItem> list = elfTaskInfo.m_compareGraphList[i];
		for (int j = 0; j < list.size(); ++j)
		{
			const QString &varName = list[j].m_varName;
			if (!varNameList.contains(varName))
			{
				varNameList.append(varName);
			}
		}		
	}
	for (int i = 0; i < elfTaskInfo.m_mccGraphList.size(); ++i)
	{
		const ElfMCCItem &mccItem = elfTaskInfo.m_mccGraphList[i];
		if (mccItem.m_hasA)
		{
			const QString &varName = mccItem.m_varNameA;
			if (!varNameList.contains(varName))
			{
				varNameList.append(varName);
			}
		}
		if (mccItem.m_hasB)
		{
			const QString &varName = mccItem.m_varNameB;
			if (!varNameList.contains(varName))
			{
				varNameList.append(varName);
			}
		}
		if (mccItem.m_hasC)
		{
			const QString &varName = mccItem.m_varNameC;
			if (!varNameList.contains(varName))
			{
				varNameList.append(varName);
			}
		}
		if (mccItem.m_hasD)
		{
			const QString &varName = mccItem.m_varNameD;
			if (!varNameList.contains(varName))
			{
				varNameList.append(varName);
			}
		}
	}

	return varNameList;
}
