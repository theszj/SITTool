#include "TestRunConfigInfo.h"


bool TestRunConfigInfoXMLManager::parseFromScriptXML(QList<ScriptInfo> &scriptInfos, const QString &fullName)
{
	QFile file(fullName);
	if (!file.open(QFile::ReadOnly))
	{
		QString log = QString("Open file failed. file: %1. Error: %2(%3)")
			.arg(fullName).arg(file.errorString()).arg(file.error());
		Log::warn(log);
		return false;
	}

	QDomDocument doc;
	QString errorMsg;
	int errorRow;
	int errorCol;
	if (!doc.setContent(&file, true, &errorMsg, &errorRow, &errorCol))
	{
		file.close();
		QString log = QString("Parse XML failed. file: %1.   ErrorMsg:%2.   ErrorRow:%3. ErrorCol:%4.")
			.arg(fullName).arg(errorMsg).arg(QString::number(errorRow)).arg(QString::number(errorCol));
		Log::warn(log);
		return false;
	}
	file.close();

	// 获取根节点
	QDomElement rootEle = doc.documentElement(); //返回根节点

	QDomNodeList childEleList = rootEle.childNodes();
	for (int chiCount = 0; chiCount < childEleList.size(); ++chiCount)
	{
		QDomElement dom = childEleList.at(chiCount).toElement();
		if (!dom.isNull())
		{
			ScriptInfo scriptInfo;
			scriptInfo.m_index = chiCount;
			scriptInfo.m_cmdType = (CmdType)dom.attribute("cmdType").toInt();
			scriptInfo.m_cpuName = dom.attribute("cpuName");
			scriptInfo.m_elfName = dom.attribute("elfName");
			scriptInfo.m_varName = dom.attribute("varName");
			scriptInfo.m_parameterInfo = dom.attribute("parameterInfo");
			scriptInfos.append(scriptInfo);
		}
	}
	
	return true;
}

bool TestRunConfigInfoXMLManager::saveToScriptXML(const QList<ScriptInfo> &scriptInfos, const QString &fullName)
{
	QFile file(fullName);
	if (!file.open(QFile::WriteOnly | QFile::Truncate))
	{
		QString log = QString("Open file failed. file: %1. Error: %2(%3)")
			.arg(fullName).arg(file.errorString()).arg(file.error());
		Log::warn(log);
		return false;
	}

	// write head
	QDomDocument doc;
	QDomProcessingInstruction instruction = doc.createProcessingInstruction("xml", "version=\"1.0\" encoding=\"UTF-8\"");
	doc.appendChild(instruction);

	// add root
	QDomElement rootEle = doc.createElement("ScriptInfo");
	doc.appendChild(rootEle);

	for (int infoRow = 0; infoRow < scriptInfos.size(); ++infoRow)
	{
		const ScriptInfo &scriptInfo = scriptInfos.at(infoRow);
		QDomElement childEle = doc.createElement("Info");
		rootEle.appendChild(childEle);

		childEle.setAttribute("cpuName", scriptInfo.m_cpuName);
		childEle.setAttribute("elfName", scriptInfo.m_elfName);
		childEle.setAttribute("cmdType", (unsigned short)scriptInfo.m_cmdType);
		childEle.setAttribute("varName", scriptInfo.m_varName);
		childEle.setAttribute("parameterInfo", scriptInfo.m_parameterInfo);
	}

	QTextStream out_stream(&file);
	doc.save(out_stream, 4); //缩进4格
	file.close();

	return true;
}

QString getCmdTypeToStr(CmdType cmdType)
{
	QString cmdTypeStr;
	switch (cmdType)
	{
	case CmdRun:
		cmdTypeStr = QString::fromLocal8Bit("运行");
		break;
	case CmdStop:
		cmdTypeStr = QString::fromLocal8Bit("停止");
		break;
	case CmdReset:
		cmdTypeStr = QString::fromLocal8Bit("复位");
		break;
	case CmdResetAndStop:
		cmdTypeStr = QString::fromLocal8Bit("复位-停止");
		break;
	case CmdReadData:
		cmdTypeStr = QString::fromLocal8Bit("读取内存");
		break;
	case CmdWriteData:
		cmdTypeStr = QString::fromLocal8Bit("写入内存");
		break;
	case CmdTimeElapsed:
		cmdTypeStr = QString::fromLocal8Bit("延时");
		break;
	case CmdStructure:
		cmdTypeStr = QString::fromLocal8Bit("构型");
		break;
	case CmdSolidify:
		cmdTypeStr = QString::fromLocal8Bit("固化");
		break;
	case CmdAddrQuery:
		cmdTypeStr = QString::fromLocal8Bit("地址查询");
		break;
	case CmdSpaceInfo:
		cmdTypeStr = QString::fromLocal8Bit("空间信息");
		break;
	case CmdCfgDownload:
		cmdTypeStr = QString::fromLocal8Bit("配置下发");
		break;
	case CmdCfgAck:
		cmdTypeStr = QString::fromLocal8Bit("配置回执");
		break;
	case CmdDebugStatus:
		cmdTypeStr = QString::fromLocal8Bit("调试状态");
		break;
	case CmdCancelStructure:
		cmdTypeStr = QString::fromLocal8Bit("取消构型");
		break;
	default:
		cmdTypeStr = QString::fromLocal8Bit("未知命令");
		break;
	}

	return cmdTypeStr;
}

CmdType QstringTotypeName(const QString &typeName)
{
	//显示文本可能带"（已停用）"后缀（历史脚本里已停用的测试项），先剥离再匹配
	QString name = typeName;
	name.remove(QString::fromLocal8Bit("（已停用）"));

	CmdType cmdType = CmdRun;	//兜底：未识别的文本按运行处理（沿用既有行为）
	if (name == QString::fromLocal8Bit("读取内存"))
	{
		cmdType = CmdReadData;
	}
	else if (name == QString::fromLocal8Bit("写入内存"))
	{
		cmdType = CmdWriteData;
	}
	else if (name == QString::fromLocal8Bit("运行"))
	{
		cmdType = CmdRun;
	}
	else if (name == QString::fromLocal8Bit("停止"))
	{
		cmdType = CmdStop;
	}
	else if (name == QString::fromLocal8Bit("复位"))
	{
		cmdType = CmdReset;
	}
	else if (name == QString::fromLocal8Bit("复位-停止"))
	{
		cmdType = CmdResetAndStop;
	}
	else if (name == QString::fromLocal8Bit("延时"))
	{
		cmdType = CmdTimeElapsed;
	}
	else if (name == QString::fromLocal8Bit("构型"))
	{
		cmdType = CmdStructure;
	}
	else if (name == QString::fromLocal8Bit("固化"))
	{
		cmdType = CmdSolidify;
	}
	else if (name == QString::fromLocal8Bit("地址查询"))
	{
		cmdType = CmdAddrQuery;
	}
	else if (name == QString::fromLocal8Bit("空间信息"))
	{
		cmdType = CmdSpaceInfo;
	}
	else if (name == QString::fromLocal8Bit("配置下发"))
	{
		cmdType = CmdCfgDownload;
	}
	else if (name == QString::fromLocal8Bit("配置回执"))
	{
		cmdType = CmdCfgAck;
	}
	else if (name == QString::fromLocal8Bit("调试状态"))
	{
		cmdType = CmdDebugStatus;
	}
	else if (name == QString::fromLocal8Bit("取消构型"))
	{
		cmdType = CmdCancelStructure;
	}
	return cmdType;
}

bool isDeprecatedScriptCmd(CmdType cmdType)
{
	return (cmdType == CmdReadData || cmdType == CmdWriteData);
}
