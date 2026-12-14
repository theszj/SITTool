#include "GVAddressInfo.h"
#include <QFileInfo>

bool GVAddressInfoXMLManager::parseFromXML(GVAddressInfo &info, const QString &fullName)
{
	/* 文件不存在 = 首次运行（还没解析过地址），不是错误 —— 直接返回 false 让调用方去解析 ELF。
	   原实现把它和"文件被占用/权限不足"混在一起报 WARN，结果每次启动 7 台各刷一行
	   "Open file failed ... GlobalVarNameAddress.xml"，看着像故障（2026-11-10 现场反馈）。 */
	if (!QFileInfo(fullName).exists())
	{
		return false;
	}

	QFile file(fullName);
	if (!file.open(QFile::ReadOnly))
	{
		QString log = QString("Open file failed. file: %1. Warning: %2(%3)")
			.arg(fullName).arg(file.errorString()).arg(file.error());
		Log::warn(log);
		return false;
	}

	QDomDocument doc;
	if (!doc.setContent(&file))
	{
		file.close();
		QString log = QString("Parse XML failed. file: %1.").arg(fullName);
		Log::warn(log);
		return false;
	}
	file.close();

	info.m_gvAddressItemList.clear();

	// 获取根节点
	QDomElement root = doc.documentElement(); //返回根节点

	// 任务名称
	QDomElement elfFileEle = root.firstChildElement("ElfFile");
	if (!elfFileEle.isNull())
	{
		info.m_elfFile = elfFileEle.text();
	}

	// 变量名称列表
	QDomElement varAddressListEle = root.firstChildElement("VarNameAddressList");
	if (!varAddressListEle.isNull())
	{
		QDomNodeList list = varAddressListEle.childNodes();
		for (int i = 0; i < list.size(); ++i)
		{
			QDomNode node = list.at(i);
			if (node.isElement())
			{
				QDomElement varAddressEle = node.toElement();
				GVAddressItem item;
				item.m_varName = varAddressEle.attribute("name");
				item.m_varAddress = varAddressEle.attribute("address");
				info.m_gvAddressItemList.append(item);
			}
		}
	}
		
	return true;
}

bool GVAddressInfoXMLManager::saveToXML(const GVAddressInfo &info, const QString &fullName)
{
	bool result = false;

	QFile file(fullName);
	if (!file.open(QFile::WriteOnly | QFile::Truncate))
	{
		QString log = QString("Open file failed. file: %1. Error: %2(%3)")
			.arg(fullName).arg(file.errorString()).arg(file.error());
		Log::warn(log);
		return false;
	}

	/*
		1、写入头
		2、添加root
		3、添加变量地址列表
	*/

	// write head
	QDomDocument doc;
	QDomProcessingInstruction instruction = doc.createProcessingInstruction("xml", "version=\"1.0\" encoding=\"UTF-8\"");
	doc.appendChild(instruction);
		
	// add root
	QDomElement root = doc.createElement("GVAddress");
	doc.appendChild(root);

	// 任务名称
	{
		QDomElement elfFileEle = doc.createElement("ElfFile");
		root.appendChild(elfFileEle);
		QDomText elfFileText = doc.createTextNode(info.m_elfFile);
		elfFileEle.appendChild(elfFileText);
	}

	// 添加变量地址列表
	{
		QDomElement varAddressListEle = doc.createElement("VarNameAddressList");
		root.appendChild(varAddressListEle);

		for (int i = 0; i < info.m_gvAddressItemList.size(); ++i)
		{
			const GVAddressItem &item = info.m_gvAddressItemList[i];
			QDomElement varAddressEle = doc.createElement("VarNameAddress");
			varAddressListEle.appendChild(varAddressEle);

			varAddressEle.setAttribute("name", item.m_varName);
			varAddressEle.setAttribute("address", item.m_varAddress);
		}
	}

	QTextStream out_stream(&file);
	doc.save(out_stream, 4); //缩进4格
	file.close();

	result = true;
	return result;
}

QString GVAddressInfo::getVarAddress(const QString &varName) const
{
	QString result;

	for (int i = 0; i < m_gvAddressItemList.size(); ++i)
	{
		if (varName == m_gvAddressItemList[i].m_varName)
		{
			result = m_gvAddressItemList[i].m_varAddress;
			break;
		}
	}

	return result;
}
