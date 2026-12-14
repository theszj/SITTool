#pragma once

#include <QMap>
#include <QString>
#include <QDomDocument>

#include "../SITToolForward.h"

/*
组播端口信息
*/
class MulticastPortInfo
{
public:
	MulticastPortInfo() {}

	unsigned short m_multicastPort = 0;			// 组播端口
	QString m_cpuName;							// CPU名称
	QString m_fccName;							// FCC名称
	unsigned char m_id;							// cpuID
	bool m_ethernetEnabled = true;				// 是否有以太网通道（BFCC 无以太网，F-42）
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
	bool m_status = false;					// 发送状态
	QVector<QByteArray> m_sendArrayVector;	// 发送数据
};

/*
组播信息 XML管理器
*/
class ConfigInfoXMLManager {
public:
	ConfigInfoXMLManager() {}
	~ConfigInfoXMLManager() {}

	static bool saveToMulticastInfoXML(ConfigInfo &configInfo, const QString &fullName);
	static bool parseFromMulticastInfoXML(ConfigInfo &configInfo, const QString &fullName);
private:

};

/*
Elf路径信息 xml管理器
*/
class ElfInfoXMLManager {
public:
	ElfInfoXMLManager() {}
	~ElfInfoXMLManager() {}

	static bool parseFromXmlToElfMap(QMap<QString, QString> &cpuElfMap);
	static bool saveElfMapToXML(QMap<QString, QString> &cpuElfMap);
};

/*
Bin路径信息 xml管理器
*/
class BinInfoXMLManager {
public:
	BinInfoXMLManager() {}
	~BinInfoXMLManager() {}

	static bool parseFromXmlToBinMap(QMap<QString, QString> &binElfMap);
	static bool saveBinMapToXML(QMap<QString, QString> &binElfMap);
};

/*
固化配置表信息管理器（v2：CPU → bin 路径 + 固化地址）

v1 旧格式是“bin路径>>地址”，没有 CPU 归属，无法可靠迁移：
解析时跳过并计数，由调用方告警。
*/
struct SolidifyPreset
{
	QString binPath;
	QString addrText;
};

class SolidifyTabManager {
public:
	SolidifyTabManager() {}
	~SolidifyTabManager() {}

	static bool parseFromTxtToMap(QMap<QString, SolidifyPreset> &presetMap, int *skippedOld = NULL);
	static bool saveMapToTxt(const QMap<QString, SolidifyPreset> &presetMap);
};


/*
	帧解析结果：用于上位机侧异常分类（03 号文 3.7），
	成功时也写 ParseOk，便于调用方统一取值。
*/
enum ParseResult
{
	ParseOk = 0,		// 解析成功
	ParseErrTooShort,	// 帧长不足固定开销
	ParseErrHead,		// 帧头不匹配
	ParseErrLength,		// 包长字段与实际长度不符
	ParseErrPayload,	// 负载长度越界或读取不足
	ParseErrChecksum,	// 校验位错误
	ParseErrTail		// 帧尾错误
};

/*
数据包信息 组包解析
*/
class PackDataWork {
public:
	PackDataWork() {}
	~PackDataWork() {}

	//用于指令		帧头 命令类型 目标cpu号 当前包号 总包数 目标地址 负载 校验位 帧尾
	static QByteArray makePackData(unsigned short cmdType, unsigned  short cpuId, unsigned  int dataNumber, unsigned int totalNumber, unsigned int address, const QByteArray &payload);
	static bool parsePackData(unsigned short &cmdType, unsigned  short &cpuId, unsigned  int &dataNumber, unsigned int &totalNumber, unsigned int &address, QByteArray &payload, unsigned int &checkSum, const QByteArray &data, ParseResult *parseResult = nullptr);

private:

};

// ConfigInfo文件
const QString MulticastFileName = QStringLiteral("Multicast_Configs.xml");

ConfigInfo getConfigInfo();
bool saveConfigInfo(const ConfigInfo &info);

//计算校验位
int doChecksum(QByteArray byteArray);