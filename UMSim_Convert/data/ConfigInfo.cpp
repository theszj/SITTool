#include "ConfigInfo.h"
#include <QTextStream>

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
								QString text = dataTypeEle.text();
								if (text == QString("FCC1CPU1"))
								{
									portInfo.m_dataType = DataType::DT_CC1CPU1;
								}
								else if (text == QString("FCC1CPU2"))
								{
									portInfo.m_dataType = DataType::DT_CC1CPU2;
								}
								else if (text == QString("FCC2CPU1"))
								{
									portInfo.m_dataType = DataType::DT_CC2CPU1;
								}
								else if (text == QString("FCC2CPU2"))
								{
									portInfo.m_dataType = DataType::DT_CC2CPU2;
								}
								else if (text == QString("FCC3CPU1"))
								{
									portInfo.m_dataType = DataType::DT_CC3CPU1;
								}
								else if (text == QString("FCC3CPU2"))
								{
									portInfo.m_dataType = DataType::DT_CC3CPU2;
								}
								else if (text == QString("BFCCCPU1"))
								{
									portInfo.m_dataType = DataType::DT_CC4CPU1;
								}
								else if (text == QString("BFCCCPU2"))
								{
									portInfo.m_dataType = DataType::DT_CC4CPU2;
								}
								else
								{
									portInfo.m_dataType = DataType::DT_NA;
								}
							}
						}

						multicastInfo.m_portInfoList.append(portInfo);
					}
				}
			}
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
		QDomElement PortInfoEle = doc.createElement("PortInfo");

		const MulticastPortInfo &portInfo = info.m_portInfoList.at(i);

	
		QDomElement portNumberEle = doc.createElement("PortNumber");
		elementValue = doc.createTextNode(QString::number(portInfo.m_multicastPort));
		portNumberEle.appendChild(elementValue);

		QDomElement dataTypeEle = doc.createElement("DataType");
		QString dataType;
		switch (portInfo.m_dataType)
		{
		case DT_CC1CPU1:
			dataType = "FCC1CPU1";
			break;
		case DT_CC1CPU2:
			dataType = "FCC1CPU2";
			break;
		case DT_CC2CPU1:
			dataType = "FCC2CPU1";
			break;
		case DT_CC2CPU2:
			dataType = "FCC2CPU2";
			break;
		case DT_CC3CPU1:
			dataType = "FCC3CPU1";
			break;
		case DT_CC3CPU2:
			dataType = "FCC3CPU2";
			break;
		case DT_CC4CPU1:
			dataType = "BFCCCPU1";
			break;
		case DT_CC4CPU2:
			dataType = "BFCCCPU2";
			break;
		default:
			break;
		}		elementValue = doc.createTextNode(dataType);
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


QByteArray PackDataWork::makePackData(short cmdType, short cpuId, int dataNumber, int totalNumber, uint32_t address, const QByteArray &payload, int checkSum)
{
	QByteArray frame;
	QDataStream stream(&frame, QIODevice::WriteOnly);
	stream.setByteOrder(QDataStream::BigEndian);

	// 帧头 包长 命令类型 目标cpu号 当前包号 总包数 目标地址 负载 校验位 帧尾
	short header = 0x44AA;
	short ender = 0x55AA;
	int length = sizeof(header) + sizeof(length) + sizeof(cmdType) + sizeof(cpuId) + sizeof(dataNumber) + sizeof(totalNumber) + sizeof(address) + payload.length() + sizeof(checkSum) + sizeof(ender);

	stream << header;  // 帧头
	stream << length;  // 包长
	stream << cmdType; // 命令类型
	stream << cpuId;   // 目标cpu号
	stream << dataNumber;  // 当前包号
	stream << totalNumber; // 总包数
	stream << address; // 目标地址

	// 写入负载
	stream.writeRawData(payload.constData(), payload.length());

	// 校验位
	stream << checkSum;

	// 帧尾
	stream << ender;

	return frame;
}

bool PackDataWork::parsePackData(short &cmdType, short &cpuId, int &dataNumber, int &totalNumber, uint32_t &address, QByteArray &payload, int &checkSum, const QByteArray &data)
{
	QByteArray tempData = data;
	QDataStream stream(&tempData, QIODevice::ReadOnly);
	stream.setByteOrder(QDataStream::BigEndian);

	// 读取帧头
	unsigned short header = 0;
	unsigned short ender = 0;
	stream >> header;

	if (header != 0x33AA) {
		return false; 
	}

	// 读取包长
	int dataLength = 0;
	stream >> dataLength;

	// 如果数据长度与实际长度不一致，说明数据包有问题
	if (data.length() != dataLength) {
		return false;
	}

	// 读取命令类型、目标cpu号、当前包号、总包数、目标地址
	unsigned short currentCmdType = 0;
	unsigned short currentCpuId = 0;
	unsigned int currentDataNumber = 0;
	unsigned int currentTotalNumber = 0;
	uint32_t currentAddress = 0;

	stream >> currentCmdType >> currentCpuId >> currentDataNumber >> currentTotalNumber >> currentAddress;
	cmdType = currentCmdType;
	cpuId = currentCpuId;
	dataNumber = currentDataNumber;
	totalNumber = currentTotalNumber;
	address = currentAddress;

	// 计算负载长度，剔除包头、包长、命令类型、CPU号等部分
	int payloadLength = dataLength - sizeof(header) - sizeof(dataLength) - sizeof(cmdType) - sizeof(cpuId) - sizeof(dataNumber) - sizeof(totalNumber) - sizeof(address) - sizeof(checkSum) - sizeof(ender);

	// 读取负载数据
	QByteArray currentData(payloadLength, 0);
	stream.readRawData(currentData.data(), payloadLength);
	payload = currentData;

	// 读取校验位和帧尾
	unsigned int currentCheckSum = 0;
	stream >> currentCheckSum;
	stream >> ender;

	checkSum = currentCheckSum;

	// 校验
	if (doChecksum(payload) != checkSum) {
		return false;  
	}

	// 判断帧尾是否正确
	if (ender != 0x55AA) {
		return false;  
	}

	return true;  
}

