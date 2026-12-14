#include "ConfigInfo.h"
#include "SolidifyPresetIo.h"
#include "../../shared/proto/proto_def.h"

#include <QDir>
#include <QFileInfo>

ConfigInfo::ConfigInfo()
{

}

ConfigInfo::~ConfigInfo()
{

}

QString ConfigInfo::getMulticastIP()
{
	return m_multicastConfigInfo.m_multicastIP;
}

QString ConfigInfo::getLocalIP()
{
	return m_multicastConfigInfo.m_localIP;
}

ConfigInfo getConfigInfo()
{
	ConfigInfo info;

	// 解析组播配置(XML)
	QString filePath = QString("%1/%2").arg(ApplicationTools::getConfigPath()).arg(MulticastFileName);
	ConfigInfoXMLManager::parseFromMulticastInfoXML(info, filePath);

	return info;
}

bool saveConfigInfo(const ConfigInfo &info)
{
	return true;
}

int doChecksum(QByteArray byteArray)
{
	int checkSum = 0;
	for (int i = 0; i < byteArray.length(); i++)
	{
		checkSum ^= (unsigned char)byteArray.at(i);
	}
	return checkSum;
}

bool ConfigInfoXMLManager::parseFromMulticastInfoXML(ConfigInfo &configInfo, const QString &fullName)
{
	QFile file(fullName);
	if (!file.open(QFile::ReadOnly))
	{
		QString log = QString("Open file failed. file: %1.").arg(fullName);
		Log::error(log);
		return false;
	}

	QDomDocument doc;
	if (!doc.setContent(&file))
	{
		file.close();
		QString log = QString("Parse XML failed. file: %1.").arg(fullName);
		Log::error(log);
		return false;
	}
	file.close();

	MulticastConfigInfo &multicastInfo = configInfo.m_multicastConfigInfo;

	// 获取根节点
	QDomElement rootEle = doc.documentElement(); // 返回根节点

												 // Local IP
	{
		QDomElement localIPEle = rootEle.firstChildElement("LocalIP");
		if (!localIPEle.isNull())
		{
			QString localIP = localIPEle.text().trimmed();
			multicastInfo.m_localIP = localIP;
		}
	}

	// Multicast IP
	{
		QDomElement multicastIPEle = rootEle.firstChildElement("MulticastIP");
		if (!multicastIPEle.isNull())
		{
			QString multicastIP = multicastIPEle.text().trimmed();
			multicastInfo.m_multicastIP = multicastIP;
		}
	}

	// FCSData Port
	{
		QDomElement portInfoEle = rootEle.firstChildElement("MulticastPort");
		if (!portInfoEle.isNull())
		{
			QDomNodeList listEle = portInfoEle.childNodes();
			for (int i = 0; i < listEle.size(); ++i)
			{
				QDomNode node = listEle.at(i);
				if (node.isElement())
				{
					MulticastPortInfo portInfo;
					QDomElement infoEle = node.toElement();
					portInfo.m_fccName = infoEle.attribute("FCCName");
					if (!infoEle.hasAttribute("id"))
					{
						QString log = QString("PortInfo missing id attribute. FCCName: %1").arg(portInfo.m_fccName);
						Log::error(log);
						return false;
					}
					portInfo.m_id = (unsigned char)infoEle.attribute("id").toInt();

					// F-42（S13）：可选 ethernet 属性。BFCC 无以太网、无操作系统，
					// 配置里保留它是为了维持"8 台离散量"的设备归属，但不建收发线程。
					if (infoEle.hasAttribute("ethernet"))
					{
						portInfo.m_ethernetEnabled =
							(infoEle.attribute("ethernet").compare("false", Qt::CaseInsensitive) != 0);
					}

					if (!infoEle.isNull())
					{
						// PortNumber
						{
							QDomElement portNumberEle = infoEle.firstChildElement("PortNumber");
							if (!portNumberEle.isNull())
							{
								portInfo.m_multicastPort = portNumberEle.text().toInt();
							}
						}

						// PortDataType
						{
							QDomElement dataTypeEle = infoEle.firstChildElement("DataType");
							if (!dataTypeEle.isNull())
							{
								portInfo.m_cpuName = dataTypeEle.text();
							}
						}

						multicastInfo.m_portInfoList.append(portInfo);
					}
				}
			}
		}
	}

	// D1 validation: CPU ID must be unique and within 0..SIT_CPU_COUNT-1
	{
		bool seen[SIT_CPU_COUNT] = { false };
		for (int i = 0; i < multicastInfo.m_portInfoList.size(); i++)
		{
			unsigned char id = multicastInfo.m_portInfoList.at(i).m_id;
			if (id >= SIT_CPU_COUNT)
			{
				QString log = QString("PortInfo id out of range: %1 (expected 0..%2). FCCName: %3")
					.arg(id).arg(SIT_CPU_COUNT - 1).arg(multicastInfo.m_portInfoList.at(i).m_fccName);
				Log::error(log);
				return false;
			}
			if (seen[id])
			{
				QString log = QString("Duplicate PortInfo id: %1. FCCName: %2")
					.arg(id).arg(multicastInfo.m_portInfoList.at(i).m_fccName);
				Log::error(log);
				return false;
			}
			seen[id] = true;
		}
	}

	return true;
}

bool ConfigInfoXMLManager::saveToMulticastInfoXML(ConfigInfo &configInfo, const QString &fullName)
{
	bool result = true;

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
	QDomElement rootEle = doc.createElement("Multicast");
	doc.appendChild(rootEle);

	const MulticastConfigInfo &info = configInfo.m_multicastConfigInfo;

	//LocalIP
	QDomElement localIpEle = doc.createElement("LocalIP");
	//localIpEle.setNodeValue(info.m_localIP);
	QDomText elementValue = doc.createTextNode(info.m_localIP);
	localIpEle.appendChild(elementValue);
	rootEle.appendChild(localIpEle);

	//MulticastIP
	QDomElement multicastIpEle = doc.createElement("MulticastIP");
	elementValue = doc.createTextNode(info.m_multicastIP);
	multicastIpEle.appendChild(elementValue);
	rootEle.appendChild(multicastIpEle);


	QDomElement MulticastPortEle = doc.createElement("MulticastPort");
	//PortInfo
	for (int i = 0; i < info.m_portInfoList.size(); i++)
	{
		const MulticastPortInfo &portInfo = info.m_portInfoList.at(i);

		QDomElement PortInfoEle = doc.createElement("PortInfo");
		PortInfoEle.setAttribute("FCCName", portInfo.m_fccName);
		PortInfoEle.setAttribute("id", portInfo.m_id);
		if (!portInfo.m_ethernetEnabled)
		{
			PortInfoEle.setAttribute("ethernet", "false");
		}

		QDomElement portNumberEle = doc.createElement("PortNumber");
		elementValue = doc.createTextNode(QString::number(portInfo.m_multicastPort));
		portNumberEle.appendChild(elementValue);

		QDomElement dataTypeEle = doc.createElement("DataType");
		elementValue = doc.createTextNode(portInfo.m_cpuName);
		dataTypeEle.appendChild(elementValue);

		PortInfoEle.appendChild(portNumberEle);
		PortInfoEle.appendChild(dataTypeEle);

		MulticastPortEle.appendChild(PortInfoEle);
	}
	rootEle.appendChild(MulticastPortEle);

	QTextStream out_stream(&file);
	doc.save(out_stream, 4); //缩进4格
	file.close();

	return result;
}


bool ElfInfoXMLManager::parseFromXmlToElfMap(QMap<QString, QString> &cpuElfMap)
{
	QString fullName = ApplicationTools::getConfigPath() + "/ElfConfigs.xml";
	cpuElfMap.clear();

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

												 // ElfInfo
	QDomNodeList cpuElfList = rootEle.childNodes();
	for (int i = 0; i < cpuElfList.size(); ++i)
	{
		/* 只处理元素节点：配置里允许写 <!-- 说明 -->，childNodes() 也会把注释和
		   空白文本节点一起返回，toElement() 对它们返回空元素 -> 会插进一个 "" 键 */
		if (!cpuElfList.at(i).isElement())
		{
			continue;
		}
		const QDomElement ele = cpuElfList.at(i).toElement();

		//添加路径信息
		QString cpuName = ele.attribute("cpuName");
		if (cpuName.isEmpty())
		{
			continue;
		}
		cpuElfMap.insert(cpuName, ele.attribute("elfPath"));
	}
	return true;
}

bool ElfInfoXMLManager::saveElfMapToXML(QMap<QString, QString> &cpuElfMap)
{
	QString fullName = ApplicationTools::getConfigPath() + "/ElfConfigs.xml";
	bool result = false;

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
	QDomElement rootEle = doc.createElement("ElfConfigs");
	doc.appendChild(rootEle);

	for (auto it = cpuElfMap.begin(); it != cpuElfMap.end(); it++)
	{
		QDomElement ElfInfoEle = doc.createElement("ElfInfo");
		rootEle.appendChild(ElfInfoEle);

		ElfInfoEle.setAttribute("cpuName", it.key());
		ElfInfoEle.setAttribute("elfPath", it.value());
	}

	QTextStream out_stream(&file);
	doc.save(out_stream, 4);	//缩进4格
	file.close();

	result = true;
	return result;
}



bool BinInfoXMLManager::parseFromXmlToBinMap(QMap<QString, QString> &binElfMap)
{
	QString fullName = ApplicationTools::getConfigPath() + "/BinConfigs.xml";
	binElfMap.clear();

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

												 // BinInfo
	QDomNodeList cpuElfList = rootEle.childNodes();
	for (int i = 0; i < cpuElfList.size(); ++i)
	{
		/* 同 parseFromXmlToElfMap：跳过注释/文本节点，否则会插进一个 "" 键，
		   下次保存时又被写成一个 cpuName="" 的空条目 */
		if (!cpuElfList.at(i).isElement())
		{
			continue;
		}
		const QDomElement ele = cpuElfList.at(i).toElement();

		//添加路径信息
		QString cpuName = ele.attribute("cpuName");
		if (cpuName.isEmpty())
		{
			continue;
		}
		binElfMap.insert(cpuName, ele.attribute("binPath"));
	}
	return true;
}

/*
	Q-06：写盘前把"安装目录内"的绝对路径转成相对 configs 的路径。

	固化页用 QFileDialog 选出来的一定是绝对路径，原样写回等于把这台机器的盘符焊进配置
	（运行目录那份 BinConfigs.xml 就写着 F:/Project/...，换台机器必然失效）。
	判据：转成相对路径后不会跑到上两级，就认为它随安装目录整体搬迁。
*/
static QString toStoredBinPath(const QString &path)
{
	const QString cleanPath = QDir::cleanPath(path.trimmed());
	if (cleanPath.isEmpty())
	{
		return cleanPath;
	}
	if (!QFileInfo(cleanPath).isAbsolute())
	{
		return cleanPath;	// 已经是相对路径，原样保存
	}

	const QString relativePath = QDir(ApplicationTools::getConfigPath()).relativeFilePath(cleanPath);
	if (relativePath.startsWith(QStringLiteral("../..")) || relativePath.startsWith(QStringLiteral("..\\..")))
	{
		return cleanPath;	// 已经出了安装目录，保持绝对，不猜
	}
	return relativePath;
}

bool BinInfoXMLManager::saveBinMapToXML(QMap<QString, QString> &binElfMap)
{
	QString fullName = ApplicationTools::getConfigPath() + "/BinConfigs.xml";
	bool result = false;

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
	QDomElement rootEle = doc.createElement("BinConfigs");
	doc.appendChild(rootEle);

	for (auto it = binElfMap.begin(); it != binElfMap.end(); it++)
	{
		QDomElement BinInfoEle = doc.createElement("BinInfo");
		rootEle.appendChild(BinInfoEle);

		BinInfoEle.setAttribute("cpuName", it.key());
		BinInfoEle.setAttribute("binPath", toStoredBinPath(it.value()));
	}

	QTextStream out_stream(&file);
	doc.save(out_stream, 4);	//缩进4格
	file.close();

	result = true;
	return result;
}

bool SolidifyTabManager::parseFromTxtToMap(QMap<QString, SolidifyPreset> &presetMap, int *skippedOld)
{
	QString solidifyTabFilePath = QString("%1/%2.txt").arg(ApplicationTools::getConfigPath()).arg("SolidifyTab");

	QFile file(solidifyTabFilePath);
	if (!file.open(QIODevice::ReadOnly))
	{
		Log::error(QString::fromLocal8Bit("打开固化表配置文件%1失败").arg(solidifyTabFilePath));
		return false;
	}

	const QByteArray raw = file.readAll();
	const std::string text(raw.constData(), (size_t)raw.size());

	std::vector<ts::SolidifyPresetEntry> entries;
	int skipped = 0;
	ts::parseSolidifyPresetText(text, entries, &skipped);

	presetMap.clear();
	for (size_t i = 0; i < entries.size(); i++)
	{
		SolidifyPreset preset;
		preset.binPath = QString::fromUtf8(entries[i].binPath.c_str());
		preset.addrText = QString::fromUtf8(entries[i].addrText.c_str());
		presetMap.insert(QString::fromUtf8(entries[i].cpu.c_str()), preset);
	}

	if (skippedOld != NULL)
	{
		*skippedOld = skipped;
	}
	if (skipped > 0)
	{
		Log::warn(QString::fromLocal8Bit("固化配置表：跳过 %1 行旧格式/坏行（每行需为 CPU>>路径>>地址）").arg(skipped));
	}
	return true;
}

bool SolidifyTabManager::saveMapToTxt(const QMap<QString, SolidifyPreset> &presetMap)
{
	QString solidifyTabFilePath = QString("%1/%2.txt").arg(ApplicationTools::getConfigPath()).arg("SolidifyTab");
	QFile file(solidifyTabFilePath);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
	{
		Log::error(QString::fromLocal8Bit("打开固化表配置文件%1失败").arg(solidifyTabFilePath));
		return false;
	}

	std::vector<ts::SolidifyPresetEntry> entries;
	for (QMap<QString, SolidifyPreset>::const_iterator it = presetMap.constBegin();
		 it != presetMap.constEnd(); ++it)
	{
		ts::SolidifyPresetEntry entry;
		entry.cpu = it.key().toUtf8().constData();
		entry.binPath = it.value().binPath.toUtf8().constData();
		entry.addrText = it.value().addrText.toUtf8().constData();
		entries.push_back(entry);
	}

	const std::string text = ts::buildSolidifyPresetText(entries);
	file.write(text.data(), (qint64)text.size());
	return true;
}

QByteArray PackDataWork::makePackData(unsigned short cmdType, unsigned short cpuId, unsigned int dataNumber, unsigned int totalNumber, unsigned int address, const QByteArray &payload)
{
	// 帧结构：帧头 包长 命令类型 目标cpu号 当前包号 总包数 目标地址 负载 校验位 帧尾
	// 字段宽度与偏移全部取自 proto_def.h；本文件内禁止出现魔数，也不得按字段宽度自行推导偏移
	const int payloadLen = payload.size();
	const int frameLen = int(SIT_CMD_FRAME_FIXED) + payloadLen;

	QByteArray frame;
	frame.reserve(frameLen);

	QDataStream stream(&frame, QIODevice::WriteOnly);
	stream.setByteOrder(QDataStream::BigEndian);

	stream << quint16(SIT_HEAD_CMD_REQ);			// 帧头，SIT_OFF_HEAD，2B
	stream << quint32(quint32(frameLen));			// 包长，SIT_OFF_LEN，4B，值 = 整帧字节数

#if SIT_W_CMD_TYPE == 1
	stream << quint8(quint8(cmdType & 0xFF));		// 命令类型，SIT_OFF_CMD，1B
#else
	stream << quint16(cmdType);						// 命令类型，SIT_OFF_CMD，2B
#endif

#if SIT_W_CPU_ID == 1
	stream << quint8(quint8(cpuId & 0xFF));			// 目标cpu号，SIT_OFF_CPU，1B
#else
	stream << quint16(cpuId);						// 目标cpu号，SIT_OFF_CPU，2B
#endif

	stream << quint32(dataNumber);					// 当前包号，SIT_OFF_PKT_NO
	stream << quint32(totalNumber);					// 总包数，SIT_OFF_PKT_TOTAL
	stream << quint32(address);						// 目标地址，SIT_OFF_ADDR

	stream.writeRawData(payload.constData(), payloadLen);	// 负载，SIT_OFF_PAYLOAD

	stream << quint32(quint32(doChecksum(payload)));		// 校验位，负载异或（现网口径）
	stream << quint16(SIT_TAIL_CMD);						// 帧尾

	Q_ASSERT(frame.size() == frameLen);
	return frame;
}

bool PackDataWork::parsePackData(unsigned short &cmdType, unsigned short &cpuId, unsigned int &dataNumber, unsigned int &totalNumber, unsigned int &address, QByteArray &payload, unsigned int &checkSum, const QByteArray &data, ParseResult *parseResult)
{
#define SIT_SET_PARSE_RESULT(v) do { if (parseResult != nullptr) { *parseResult = (v); } } while (0)

	// 最短帧（无负载）也要能装下固定开销
	if (data.size() < int(SIT_CMD_FRAME_FIXED))
	{
		SIT_SET_PARSE_RESULT(ParseErrTooShort);
		return false;
	}

	QByteArray tempData = data;
	QDataStream stream(&tempData, QIODevice::ReadOnly);
	stream.setByteOrder(QDataStream::BigEndian);

	// 帧头
	quint16 header = 0;
	stream >> header;
	if (header != quint16(SIT_HEAD_CMD_ACK))
	{
		SIT_SET_PARSE_RESULT(ParseErrHead);
		return false;
	}

	// 包长（值 = 整帧字节数）
	quint32 frameLen = 0;
	stream >> frameLen;
	if (quint32(data.size()) != frameLen)
	{
		SIT_SET_PARSE_RESULT(ParseErrLength);
		return false;
	}

	// 命令类型、目标cpu号、当前包号、总包数、目标地址
	unsigned short currentCmdType = 0;
	unsigned short currentCpuId = 0;
#if SIT_W_CMD_TYPE == 1
	quint8 cmd8 = 0;
	stream >> cmd8;
	currentCmdType = (unsigned short)cmd8;
#else
	quint16 cmd16 = 0;
	stream >> cmd16;
	currentCmdType = (unsigned short)cmd16;
#endif
#if SIT_W_CPU_ID == 1
	quint8 cpu8 = 0;
	stream >> cpu8;
	currentCpuId = (unsigned short)cpu8;
#else
	quint16 cpu16 = 0;
	stream >> cpu16;
	currentCpuId = (unsigned short)cpu16;
#endif

	quint32 currentDataNumber = 0;
	quint32 currentTotalNumber = 0;
	quint32 currentAddress = 0;
	stream >> currentDataNumber >> currentTotalNumber >> currentAddress;

	// 负载长度 = 整帧长度 - 固定开销
	const int payloadLen = int(frameLen) - int(SIT_CMD_FRAME_FIXED);
	if (payloadLen < 0 || payloadLen > int(SIT_CMD_FRAME_MAX_PAYLOAD))
	{
		SIT_SET_PARSE_RESULT(ParseErrPayload);
		return false;
	}

	payload.resize(payloadLen);
	if (payloadLen > 0 && stream.readRawData(payload.data(), payloadLen) != payloadLen)
	{
		SIT_SET_PARSE_RESULT(ParseErrPayload);
		return false;
	}

	// 校验位与帧尾
	quint32 currentCheckSum = 0;
	quint16 ender = 0;
	stream >> currentCheckSum;
	stream >> ender;

	if (quint32(doChecksum(payload)) != currentCheckSum)
	{
		SIT_SET_PARSE_RESULT(ParseErrChecksum);
		return false;
	}

	if (ender != quint16(SIT_TAIL_CMD))
	{
		SIT_SET_PARSE_RESULT(ParseErrTail);
		return false;
	}

	// 全部校验通过后才写出参，避免调用方拿到半新半旧的值
	cmdType = currentCmdType;
	cpuId = currentCpuId;
	dataNumber = currentDataNumber;
	totalNumber = currentTotalNumber;
	address = currentAddress;
	checkSum = currentCheckSum;

	SIT_SET_PARSE_RESULT(ParseOk);
	return true;

#undef SIT_SET_PARSE_RESULT
}
