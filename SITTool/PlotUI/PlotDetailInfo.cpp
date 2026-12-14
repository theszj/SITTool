#include "PlotDetailInfo.h"

bool ElfTaskDetailInfoXMLManager::parseFromXML(ElfTaskDetailInfo &info, const QString &fullName)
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
	if (!doc.setContent(&file))
	{
		file.close();
		QString log = QString("Parse XML failed. file: %1.")
			.arg(fullName);
		Log::warn(log);
		return false;
	}
	file.close();
		
	// 获取根节点
	QDomElement rootEle = doc.documentElement(); //返回根节点

	// task name ele
	QDomElement taskNameEle = rootEle.firstChildElement("TaskName");
	if (!taskNameEle.isNull())
	{
		info.m_taskName = taskNameEle.text();
	}
	// elf file
	QDomElement elfFileEle = rootEle.firstChildElement("ElfFile");
	if (!elfFileEle.isNull())
	{
		info.m_elfFile = elfFileEle.text();
	}

	// m_ruleNameList
	QDomElement ruleNameListEle = rootEle.firstChildElement("RuleNameList");
	if (!ruleNameListEle.isNull())
	{
		QDomNodeList list = ruleNameListEle.childNodes();
		for (int i = 0; i < list.size(); ++i)
		{
			QDomNode node = list.at(i);
			if (node.isElement())
			{
				QDomElement itemEle = node.toElement();
				QString ruleName = itemEle.text();
				info.m_ruleNameList.append(ruleName);
			}
		}
	}

	// m_generalGraphList
	QDomElement generalGraphListEle = rootEle.firstChildElement("GeneralGraphList");
	if (!generalGraphListEle.isNull())
	{
		QDomNodeList list = generalGraphListEle.childNodes();
		for (int i = 0; i < list.size(); ++i)
		{
			QDomNode node = list.at(i);
			if (node.isElement())
			{
				QDomElement itemEle = node.toElement();
				ElfGraphItem item;
				item.m_varName = itemEle.attribute("varname");
				item.m_varType = itemEle.attribute("vartype");
				info.m_generalGraphList.append(item);
			}
		}
	}

	// m_compareGraphList
	QDomElement compareGraphListEle = rootEle.firstChildElement("CompareGraphList");
	if (!compareGraphListEle.isNull())
	{
		QDomNodeList compareList = compareGraphListEle.childNodes();
		for (int i = 0; i < compareList.size(); ++i)
		{
			QDomNode compareNode = compareList.at(i);
			if (compareNode.isElement())
			{
				QList<ElfGraphItem> compareItem;
				QDomNodeList itemList = compareNode.toElement().childNodes();
				for (int j = 0; j < itemList.size(); ++j)
				{
					QDomNode itemNode = itemList.at(j);
					if (itemNode.isElement())
					{
						QDomElement itemEle = itemNode.toElement();
						ElfGraphItem item;
						item.m_varName = itemEle.attribute("varname");
						item.m_varType = itemEle.attribute("vartype");
						compareItem.append(item);
					}
				}
				info.m_compareGraphList.append(compareItem);
			}
		}
	}
	
	// m_mccGraphList
	QDomElement mccGraphListEle = rootEle.firstChildElement("MCCGraphList");
	if (!mccGraphListEle.isNull())
	{
		QDomNodeList list = mccGraphListEle.childNodes();
		for (int i = 0; i < list.size(); ++i)
		{
			QDomNode node = list.at(i);
			if (node.isElement())
			{
				QDomElement itemEle = node.toElement();
				ElfMCCItem item;
				item.m_hasA = itemEle.attribute("hasa").toUInt();
				item.m_varNameA = itemEle.attribute("varnamea");
				item.m_varTypeA = itemEle.attribute("vartypea");

				item.m_hasB = itemEle.attribute("hasb").toUInt();
				item.m_varNameB = itemEle.attribute("varnameb");
				item.m_varTypeB = itemEle.attribute("vartypeb");

				item.m_hasC = itemEle.attribute("hasc").toUInt();
				item.m_varNameC = itemEle.attribute("varnamec");
				item.m_varTypeC = itemEle.attribute("vartypec");

				item.m_hasD = itemEle.attribute("hasd").toUInt();
				item.m_varNameD = itemEle.attribute("varnamed");
				item.m_varTypeD = itemEle.attribute("vartyped");
				info.m_mccGraphList.append(item);
			}
		}
	}

	return true;
}

bool ElfTaskDetailInfoXMLManager::saveToXML(const ElfTaskDetailInfo &info, const QString &fullName)
{
	bool result = false;

	QFile file(fullName);
	if (!file.open(QFile::WriteOnly))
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
	QDomElement rootEle = doc.createElement("ElfTaskDetailInfo");
	doc.appendChild(rootEle);

	// taskName
	QDomElement taskNameEle = doc.createElement("TaskName");
	rootEle.appendChild(taskNameEle);
	QDomText taskNameText = doc.createTextNode(info.m_taskName);
	taskNameEle.appendChild(taskNameText);

	// elf file
	QDomElement elfFileEle = doc.createElement("ElfFile");
	rootEle.appendChild(elfFileEle);
	QDomText elfFileText = doc.createTextNode(info.m_elfFile);
	elfFileEle.appendChild(elfFileText);

	// m_ruleNameList
	QDomElement ruleNameListEle = doc.createElement("RuleNameList");
	rootEle.appendChild(ruleNameListEle);
	for (int i = 0; i < info.m_ruleNameList.size(); ++i)
	{
		const QString &ruleName = info.m_ruleNameList[i];
		QDomElement itemEle = doc.createElement("RuleName");
		QDomText itemText = doc.createTextNode(ruleName);
		itemEle.appendChild(itemText);
		ruleNameListEle.appendChild(itemEle);
	}

	// m_generalGraphList
	QDomElement generalGraphListEle = doc.createElement("GeneralGraphList");
	rootEle.appendChild(generalGraphListEle);
	for (int i = 0; i < info.m_generalGraphList.size(); ++i)
	{
		const ElfGraphItem &item = info.m_generalGraphList[i];
		QDomElement itemEle = doc.createElement("ElfGraphItem");
		itemEle.setAttribute("varname", item.m_varName);
		itemEle.setAttribute("vartype", item.m_varType);
		generalGraphListEle.appendChild(itemEle);
	}

	// m_compareGraphList
	QDomElement compareGraphListEle = doc.createElement("CompareGraphList");
	rootEle.appendChild(compareGraphListEle);
	for (int i = 0; i < info.m_compareGraphList.size(); ++i)
	{
		const QList<ElfGraphItem> &compareItem = info.m_compareGraphList[i];
		QDomElement compareItemEle = doc.createElement("CompareGraph");
		compareGraphListEle.appendChild(compareItemEle);

		for (int j = 0; j < compareItem.size(); ++j)
		{
			const ElfGraphItem &item = compareItem[j];
			QDomElement itemEle = doc.createElement("ElfGraphItem");
			itemEle.setAttribute("varname", item.m_varName);
			itemEle.setAttribute("vartype", item.m_varType);
			compareItemEle.appendChild(itemEle);
		}
	}

	// m_mccGraphList
	QDomElement mccGraphListEle = doc.createElement("MCCGraphList");
	rootEle.appendChild(mccGraphListEle);
	for (int i = 0; i < info.m_mccGraphList.size(); ++i)
	{		
		const ElfMCCItem &item = info.m_mccGraphList[i];
		QDomElement itemEle = doc.createElement("ElfMCCItem");
		itemEle.setAttribute("hasa", item.m_hasA);
		itemEle.setAttribute("varnamea", item.m_varNameA);
		itemEle.setAttribute("vartypea", item.m_varTypeA);

		itemEle.setAttribute("hasb", item.m_hasB);
		itemEle.setAttribute("varnameb", item.m_varNameB);
		itemEle.setAttribute("vartypeb", item.m_varTypeB);

		itemEle.setAttribute("hasc", item.m_hasC);
		itemEle.setAttribute("varnamec", item.m_varNameC);
		itemEle.setAttribute("vartypec", item.m_varTypeC);

		itemEle.setAttribute("hasd", item.m_hasD);
		itemEle.setAttribute("varnamed", item.m_varNameD);
		itemEle.setAttribute("vartyped", item.m_varTypeD);
		
		mccGraphListEle.appendChild(itemEle);
	}

	QTextStream out_stream(&file);
	doc.save(out_stream, 4); //缩进4格
	file.close();

	result = true;
	return result;
}

bool ICDTaskDetailInfoXMLManager::parseFromXML(ICDTaskDetailInfo &info, const QString &fullName)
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
	if (!doc.setContent(&file))
	{
		file.close();
		QString log = QString("Parse XML failed. file: %1.")
			.arg(fullName);
		Log::warn(log);
		return false;
	}
	file.close();
	info.m_packetNameList.clear();
	info.m_ruleNameList.clear();
	info.m_generalGraphList.clear();
	info.m_compareGraphList.clear();
	info.m_mccGraphList.clear();

	// 获取根节点
	QDomElement rootEle = doc.documentElement(); //返回根节点

	// task name ele
	QDomElement taskNameEle = rootEle.firstChildElement("TaskName");
	if (!taskNameEle.isNull())
	{
		info.m_taskName = taskNameEle.text();
	}

	// packetNameList
	QDomElement packetNameListEle = rootEle.firstChildElement("PacketNameList");
	if (!packetNameListEle.isNull())
	{
		QDomNodeList list = packetNameListEle.childNodes();
		for (int i = 0; i < list.size(); ++i)
		{
			QDomNode node = list.at(i);
			if (node.isElement())
			{
				QDomElement itemEle = node.toElement();
				QString packetName = itemEle.text();
				info.m_packetNameList.append(packetName);
			}
		}
	}

	// m_ruleNameList
	QDomElement ruleNameListEle = rootEle.firstChildElement("RuleNameList");
	if (!ruleNameListEle.isNull())
	{
		QDomNodeList list = ruleNameListEle.childNodes();
		for (int i = 0; i < list.size(); ++i)
		{
			QDomNode node = list.at(i);
			if (node.isElement())
			{
				QDomElement itemEle = node.toElement();
				QString ruleName = itemEle.text();
				info.m_ruleNameList.append(ruleName);
			}
		}
	}

	// m_generalGraphList
	QDomElement generalGraphListEle = rootEle.firstChildElement("GeneralGraphList");
	if (!generalGraphListEle.isNull())
	{
		QDomNodeList list = generalGraphListEle.childNodes();
		for (int i = 0; i < list.size(); ++i)
		{
			QDomNode node = list.at(i);
			if (node.isElement())
			{
				QDomElement itemEle = node.toElement();
				ICDGraphItem item;
				item.m_packetName= itemEle.attribute("packetname");
				item.m_messageId = itemEle.attribute("messageid");
				item.m_messageIdInt = itemEle.attribute("messageidint").toUInt();
				item.m_tbIndex = itemEle.attribute("tbindex").toInt();
				item.m_tbNumber = itemEle.attribute("tbnumber").toInt();
				item.m_signalId = itemEle.attribute("signalid");
				item.m_signalName = itemEle.attribute("signalname");
				item.m_type = itemEle.attribute("type");
				info.m_generalGraphList.append(item);
			}
		}
	}

	// m_compareGraphList
	QDomElement compareGraphListEle = rootEle.firstChildElement("CompareGraphList");
	if (!compareGraphListEle.isNull())
	{
		QDomNodeList compareList = compareGraphListEle.childNodes();
		for (int i = 0; i < compareList.size(); ++i)
		{
			QDomNode compareNode = compareList.at(i);
			if (compareNode.isElement())
			{
				QList<ICDGraphItem> compareItem;
				QDomNodeList itemList = compareNode.toElement().childNodes();
				for (int j = 0; j < itemList.size(); ++j)
				{
					QDomNode itemNode = itemList.at(j);
					if (itemNode.isElement())
					{
						QDomElement itemEle = itemNode.toElement();
						ICDGraphItem item;
						item.m_packetName = itemEle.attribute("packetname");
						item.m_messageId = itemEle.attribute("messageid");
						item.m_messageIdInt = itemEle.attribute("messageidint").toUInt();
						item.m_tbIndex = itemEle.attribute("tbindex").toInt();
						item.m_tbNumber = itemEle.attribute("tbnumber").toInt();
						item.m_signalId = itemEle.attribute("signalid");
						item.m_signalName = itemEle.attribute("signalname");
						item.m_type = itemEle.attribute("type");
						compareItem.append(item);
					}
				}
				info.m_compareGraphList.append(compareItem);
			}
		}
	}

	// m_mccGraphList
	QDomElement mccGraphListEle = rootEle.firstChildElement("MCCGraphList");
	if (!mccGraphListEle.isNull())
	{
		QDomNodeList list = mccGraphListEle.childNodes();
		for (int i = 0; i < list.size(); ++i)
		{
			QDomNode node = list.at(i);
			if (node.isElement())
			{
				QDomElement itemEle = node.toElement();
				ICDMCCItem item;
				item.m_packetName = itemEle.attribute("packetname");
				item.m_messageId = itemEle.attribute("messageid");
				item.m_messageIdInt = itemEle.attribute("messageidint").toUInt();
				item.m_tbIndex = itemEle.attribute("tbindex").toUInt();
				item.m_tbNumber = itemEle.attribute("tbnumber").toUInt();

				item.m_hasA = itemEle.attribute("hasa").toUInt();
				item.m_signalIdA = itemEle.attribute("signalida");
				item.m_typeA = itemEle.attribute("typea");

				item.m_hasB = itemEle.attribute("hasb").toUInt();
				item.m_signalIdB = itemEle.attribute("signalidb");
				item.m_typeB = itemEle.attribute("typeb");

				item.m_hasC = itemEle.attribute("hasc").toUInt();
				item.m_signalIdC = itemEle.attribute("signalidc");
				item.m_typeC = itemEle.attribute("typec");

				item.m_hasD = itemEle.attribute("hasd").toUInt();
				item.m_signalIdD = itemEle.attribute("signalidd");
				item.m_typeD = itemEle.attribute("typed");
				info.m_mccGraphList.append(item);
			}
		}
	}

	return true;
}

bool ICDTaskDetailInfoXMLManager::saveToXML(const ICDTaskDetailInfo &info, const QString &fullName)
{
	bool result = false;

	QFile file(fullName);
	if (!file.open(QFile::WriteOnly))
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
	QDomElement rootEle = doc.createElement("ICDTaskDetailInfo");
	doc.appendChild(rootEle);

	// taskName
	QDomElement taskNameEle = doc.createElement("TaskName");
	rootEle.appendChild(taskNameEle);
	QDomText taskNameText = doc.createTextNode(info.m_taskName);
	taskNameEle.appendChild(taskNameText);

	// packetNameList
	QDomElement packetNameListEle = doc.createElement("PacketNameList");
	rootEle.appendChild(packetNameListEle);
	for (int i = 0; i < info.m_packetNameList.size(); ++i)
	{
		const QString &packetName = info.m_packetNameList[i];
		QDomElement itemEle = doc.createElement("PacketName");
		QDomText itemText = doc.createTextNode(packetName);
		itemEle.appendChild(itemText);
		packetNameListEle.appendChild(itemEle);
	}

	// m_ruleNameList
	QDomElement ruleNameListEle = doc.createElement("RuleNameList");
	rootEle.appendChild(ruleNameListEle);
	for (int i = 0; i < info.m_ruleNameList.size(); ++i)
	{
		const QString &ruleName = info.m_ruleNameList[i];
		QDomElement itemEle = doc.createElement("RuleName");
		QDomText itemText = doc.createTextNode(ruleName);
		itemEle.appendChild(itemText);
		ruleNameListEle.appendChild(itemEle);
	}

	// m_generalGraphList
	QDomElement generalGraphListEle = doc.createElement("GeneralGraphList");
	rootEle.appendChild(generalGraphListEle);
	for (int i = 0; i < info.m_generalGraphList.size(); ++i)
	{
		const ICDGraphItem &item = info.m_generalGraphList[i];
		QDomElement itemEle = doc.createElement("ICDGraphItem");
		itemEle.setAttribute("packetname", item.m_packetName);
		itemEle.setAttribute("messageid", item.m_messageId);
		itemEle.setAttribute("messageidint", item.m_messageIdInt);
		itemEle.setAttribute("tbindex", item.m_tbIndex);
		itemEle.setAttribute("tbnumber", item.m_tbNumber);
		itemEle.setAttribute("signalid", item.m_signalId);
		itemEle.setAttribute("signalname", item.m_signalName);
		itemEle.setAttribute("type", item.m_type);
		generalGraphListEle.appendChild(itemEle);
	}

	// m_compareGraphList
	QDomElement compareGraphListEle = doc.createElement("CompareGraphList");
	rootEle.appendChild(compareGraphListEle);
	for (int i = 0; i < info.m_compareGraphList.size(); ++i)
	{
		const QList<ICDGraphItem> &compareItem = info.m_compareGraphList[i];
		QDomElement compareItemEle = doc.createElement("CompareGraph");
		compareGraphListEle.appendChild(compareItemEle);

		for (int j = 0; j < compareItem.size(); ++j)
		{
			const ICDGraphItem &item = compareItem[j];
			QDomElement itemEle = doc.createElement("ICDGraphItem");
			itemEle.setAttribute("packetname", item.m_packetName);
			itemEle.setAttribute("messageid", item.m_messageId);
			itemEle.setAttribute("messageidint", item.m_messageIdInt);
			itemEle.setAttribute("tbindex", item.m_tbIndex);
			itemEle.setAttribute("tbnumber", item.m_tbNumber);
			itemEle.setAttribute("signalid", item.m_signalId);
			itemEle.setAttribute("signalname", item.m_signalName);
			itemEle.setAttribute("type", item.m_type);
			compareItemEle.appendChild(itemEle);
		}
	}

	// m_mccGraphList
	QDomElement mccGraphListEle = doc.createElement("MCCGraphList");
	rootEle.appendChild(mccGraphListEle);
	for (int i = 0; i < info.m_mccGraphList.size(); ++i)
	{
		const ICDMCCItem &item = info.m_mccGraphList[i];
		QDomElement itemEle = doc.createElement("ICDMCCItem");
		itemEle.setAttribute("packetname", item.m_packetName);
		itemEle.setAttribute("messageid", item.m_messageId);
		itemEle.setAttribute("messageidint", item.m_messageIdInt);
		itemEle.setAttribute("tbindex", item.m_tbIndex);
		itemEle.setAttribute("tbnumber", item.m_tbNumber);

		itemEle.setAttribute("hasa", item.m_hasA);
		itemEle.setAttribute("signalida", item.m_signalIdA);
		itemEle.setAttribute("typea", item.m_typeA);

		itemEle.setAttribute("hasb", item.m_hasB);
		itemEle.setAttribute("signalidb", item.m_signalIdB);
		itemEle.setAttribute("typeb", item.m_typeB);

		itemEle.setAttribute("hasc", item.m_hasC);
		itemEle.setAttribute("signalidc", item.m_signalIdC);
		itemEle.setAttribute("typec", item.m_typeC);

		itemEle.setAttribute("hasd", item.m_hasD);
		itemEle.setAttribute("signalidd", item.m_signalIdD);
		itemEle.setAttribute("typed", item.m_typeD);

		mccGraphListEle.appendChild(itemEle);
	}

	QTextStream out_stream(&file);
	doc.save(out_stream, 4); //缩进4格
	file.close();

	result = true;
	return result;
}

QList<QString> ICDMCCItem::existSignalIdList() const
{
	QList<QString> list;

	if (m_hasA)
	{
		list.append(m_signalIdA);
	}
	if (m_hasB)
	{
		list.append(m_signalIdB);
	}
	if (m_hasC)
	{
		list.append(m_signalIdC);
	}
	if (m_hasD)
	{
		list.append(m_signalIdD);
	}

	return list;
}
