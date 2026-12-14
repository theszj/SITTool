#pragma once

#include <QString>
#include <QList>
#include <QFile>
#include <QDebug>
#include <QDateTime>

#include <QDomDocument>
#include <QDomElement>
#include <QDomText>

#include "SITToolForward.h"

// 三种类型：普通绘图、比较绘图、多通道比较绘图

// ICD绘图项
class ICDGraphItem
{
public:
	ICDGraphItem(): m_messageIdInt(0), m_tbIndex(0), m_tbNumber(0) {}
	ICDGraphItem(const QString &packetName, const QString &messageId, unsigned int messageIdInt,
		int tbIndex, int tbNumber, const QString &signalId, const QString &signalName, const QString &type)
	{
		m_packetName = packetName;
		m_messageId = messageId;
		m_messageIdInt = messageIdInt;

		m_tbIndex = tbIndex;
		m_tbNumber = tbNumber;
		m_signalId = signalId;
		m_signalName = signalName;
		m_type = type;
	}

	QString m_packetName;	// 包名称
	QString m_messageId;	// messageId
	unsigned int m_messageIdInt;	// messageId int

	int m_tbIndex;			// tb索引
	int m_tbNumber;			// tb号

	QString m_signalId;		// 信号id
	QString m_signalName;	// 信号名称
	QString m_type;			// 对应的类型
};

inline bool operator==(const ICDGraphItem &e1, const ICDGraphItem &e2)
{
	return e1.m_packetName == e2.m_packetName &&
		e1.m_messageIdInt == e2.m_messageIdInt &&
		e1.m_tbNumber == e2.m_tbNumber &&
		e1.m_signalId == e2.m_signalId
		;
}


// Elf绘图项
class ElfGraphItem
{
public:
	ElfGraphItem() {}
	ElfGraphItem(const QString &varName, const QString &varType) :
		m_varName(varName), m_varType(varType)
	{}
		
	QString m_varName;		// 变量名称
	QString m_varType;		// 变量类型
};

// ICD多通道比较项
class ICDMCCItem
{
public:

	QString m_packetName;	// 包名称
	QString m_messageId;	// messageId
	unsigned int m_messageIdInt = 0;	// messageId int
	int m_tbIndex = 0;			// tb索引
	int m_tbNumber = 0;			// tb号

	bool m_hasA = false;	// 是否有A
	QString m_signalIdA;	// A通道信号id
	QString m_typeA;		// A通道变量类型
	bool m_hasB = false;	// 是否有B
	QString m_signalIdB;	// B通道信号id
	QString m_typeB;		// B通道变量类型
	bool m_hasC = false;	// 是否有C
	QString m_signalIdC;	// C通道信号id
	QString m_typeC;		// C通道变量类型
	bool m_hasD = false;	// 是否有D
	QString m_signalIdD;	// D通道信号id
	QString m_typeD;		// D通道变量类型

	QList<QString> existSignalIdList() const;
};


// Elf多通道比较项
class ElfMCCItem
{
public:
	bool m_hasA = false;	// 是否有A
	QString m_varNameA;		// A通道变量名称
	QString m_varTypeA;		// A通道变量类型

	bool m_hasB = false;	// 是否有B
	QString m_varNameB;		// B通道变量名称
	QString m_varTypeB;		// B通道变量类型

	bool m_hasC = false;	// 是否有C
	QString m_varNameC;		// C通道变量名称
	QString m_varTypeC;		// C通道变量类型

	bool m_hasD = false;	// 是否有D
	QString m_varNameD;		// D通道变量名称
	QString m_varTypeD;		// D通道变量类型
};

/*
	ICD任务详细信息
*/
class ICDTaskDetailInfo
{
public:
	QString m_taskName;		// 任务名称
	QList<QString> m_packetNameList;	// 包名称列表
	QList<QString> m_ruleNameList;	// rule名称列表

	// 普通绘图
	QList<ICDGraphItem> m_generalGraphList;	// 普通绘图

	// 比较绘图（内层：需要比较的绘图项）
	QList<QList<ICDGraphItem>> m_compareGraphList;	// 比较绘图

	// 多通道比较绘图
	QList<ICDMCCItem> m_mccGraphList;	// 多通道比较绘图	
};

/*
	Elf任务详细信息
*/
class ElfTaskDetailInfo
{
public:
	ElfTaskDetailInfo() {}
	ElfTaskDetailInfo(const QString &taskName, const QString &elfFile)
	: m_taskName(taskName), m_elfFile(elfFile)
	{}

	QString m_taskName;		// 任务名称
	QString m_elfFile;		// elf file

	QList<QString> m_ruleNameList;	// rule名称列表

	// 普通绘图
	QList<ElfGraphItem> m_generalGraphList;	// 普通绘图

	// 比较绘图（内层：需要比较的绘图项）
	QList<QList<ElfGraphItem>> m_compareGraphList;	// 比较绘图

	// 多通道比较绘图
	QList<ElfMCCItem> m_mccGraphList;	// 多通道比较绘图	
		
};

class ElfTaskDetailInfoXMLManager {
public:
	ElfTaskDetailInfoXMLManager() {}
	~ElfTaskDetailInfoXMLManager() {}
	static bool parseFromXML(ElfTaskDetailInfo &info, const QString &fullName);
	static bool saveToXML(const ElfTaskDetailInfo &info, const QString &fullName);
};

class ICDTaskDetailInfoXMLManager {
public:
	ICDTaskDetailInfoXMLManager() {}
	~ICDTaskDetailInfoXMLManager() {}
	static bool parseFromXML(ICDTaskDetailInfo &info, const QString &fullName);
	static bool saveToXML(const ICDTaskDetailInfo &info, const QString &fullName);
};
