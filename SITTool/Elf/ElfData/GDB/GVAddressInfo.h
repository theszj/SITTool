#pragma once

#include <QString>
#include <QList>
#include <QFile>
#include <QDebug>

#include <QtXml>
#include <QDomDocument>
#include <QDomElement>
#include <QDomText>
#include "../../../SITToolForward.h"

/*
	全局变量地址信息
		全局变量名称
			g_int
			g_c.m_b.m_int
			g_c.m_a[2]
		对应的地址
*/
// <VarNameAddress name="g_name_1" address="0x1000000"></VarNameAddress>
class GVAddressItem
{
public:
	GVAddressItem() {}
	GVAddressItem(const QString &varName, const QString &address):
		m_varName(varName), m_varAddress(address) {}

	QString m_varName;		// 全局变量名称
	QString m_varAddress;	// 变量地址，有可能为空（0x10000）
};


/*
	变量地址信息
*/
class GVAddressInfo
{
public:

	QString m_elfFile;	// elfFile
	QList<GVAddressItem> m_gvAddressItemList;	// 变量地址列表

	// 获取变量地址
	QString getVarAddress(const QString &varName) const;
};

class GVAddressInfoXMLManager {
public:
	GVAddressInfoXMLManager() {}
	~GVAddressInfoXMLManager() {}
	static bool parseFromXML(GVAddressInfo &info, const QString &fullName);
	static bool saveToXML(const GVAddressInfo &info, const QString &fullName);
};
