#pragma once

#include <QMap>
#include <QString>
#include <QDomDocument>

#include "../UMSimConvertForward.h"
#include "enumMacro.h"
#include <QReadWriteLock>

/*
	组播端口信息
*/
class MulticastPortInfo
{
public:
	MulticastPortInfo() {}

	unsigned short m_multicastPort = 0;			// 组播端口
	DataType m_dataType = DT_NA;				// 组播数据类型
};

/*
	组播配置信息
*/
class MulticastConfigInfo
{
public:
	MulticastConfigInfo() {}

	QString m_localIP;							// 本机IP
	QString m_multicastIP;						// 组播IP
	QList<MulticastPortInfo> m_portInfoList;	// 组播端口列表
};

/*
	软件配置信息
*/
class ConfigInfo {

public:
	ConfigInfo();
	~ConfigInfo();

	MulticastConfigInfo m_multicastConfigInfo;	// 组播配置信息
	QString getMulticastIP();					// 获取组播网络IP
	QString getLocalIP();						// 获取本机网络IP
};


/*
组播发送结构体
*/
class SendStatus
{
public:
	bool m_status = false;				// 发送状态
	QVector<QByteArray> m_sendArrayVector;				// 发送数据
};

/*
	配置信息 XML管理器
*/
class ConfigInfoXMLManager {
public:
	ConfigInfoXMLManager() {}
	~ConfigInfoXMLManager() {}

	static bool saveToMulticastInfoXML(ConfigInfo &configInfo, const QString &fullName);
	static bool parseFromMulticastInfoXML(ConfigInfo &configInfo, const QString &fullName);
private:

};

// ConfigInfo文件
const QString MulticastFileName = QStringLiteral("Multicast_Configs.xml");

ConfigInfo getConfigInfo();
bool saveConfigInfo(const ConfigInfo &info);

//计算校验位
int doChecksum(QByteArray byteArray);

/*
数据包信息 组包解析
*/
class PackDataWork {
public:
	PackDataWork() {}
	~PackDataWork() {}

	//用于指令		帧头 命令类型 目标cpu号 当前包号 总包数 目标地址 负载 校验位 帧尾
	static QByteArray makePackData(short cmdType, short cpuId, int dataNumber, int totalNumber, uint32_t address, const QByteArray &payload, int checkSum);
	static bool parsePackData(short &cmdType, short &cpuId, int &dataNumber, int &totalNumber, uint32_t &address, QByteArray &payload, int &checkSum, const QByteArray &data);

private:

};