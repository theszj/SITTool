#include "SymbolTableInfo.h"

#include <QSet>

bool SymbolItem::fromString(const QString &line)
{
	/*
		28: 0000000000000000     0 SECTION LOCAL  DEFAULT   28
		44: 00000000000009cc     0 OBJECT  LOCAL  DEFAULT   18 __FRAME_END__
	*/
	QList<QString> splits = line.split(" ", QString::SkipEmptyParts);
	if (splits.size() < 7)
	{
		return false;
	}
	
	bool ok;
	int index = 0;

	// m_number
	QString temp = splits[index];
	if (!temp.endsWith(":"))
	{
		return false;
	}
	temp = temp.mid(0, temp.size() - 1);
	m_number = temp.toInt(&ok);
	if (!ok)
	{
		return false;
	}

	// m_address
	index++;
	temp = splits[index];
	m_address = temp.toUInt(&ok, 16);
	if (!ok)
	{
		return false;
	}

	// m_size
	index++;
	temp = splits[index];
	int base = 10;
	if (temp.startsWith("0x", Qt::CaseInsensitive))
	{
		base = 16;
	}
	m_size = temp.toUInt(&ok, base);
	if (!ok)
	{
		return false;
	}

	// m_type
	index++;
	temp = splits[index];
	m_type = temp;

	// m_bind
	index++;
	temp = splits[index];
	m_bind = temp;

	// m_vis
	index++;
	temp = splits[index];
	m_vis = temp;

	// m_ndx
	index++;
	temp = splits[index];
	m_ndx = temp;

	// m_name
	if (splits.size() >= 8)
	{
		index++;
		temp = splits[index].trimmed();
		m_name = temp;
	}
	return true;
}

QString SymbolItem::toString() const
{
	QString str = QString("%1:%2 %3 %4 %5 %6 %7 %7")
		.arg(m_number).arg(m_address, 0, 16).arg(m_size).arg(m_type).arg(m_bind).arg(m_vis).arg(m_ndx).arg(m_name);
	return str;
}

QList<QString> SymbolTableInfo::getGVNameList(ElfSymbolFilterStat *stat) const
{
	QList<QString> gvNameList;

	/*
		筛选规则在 ElfSymbolFilter.h（纯 C++，可独立单测），这里只负责：
			① 把 SymbolItem 转成"纯 C 视图"交给规则层
			② 维护"同名去重"的集合（规则层看不到上下文）
			③ 按分支累计计数

		readelf 输出全是 ASCII，toLatin1 不改变字节；用局部 QByteArray 保证 const char*
		在 elfClassifySymbol 调用期间有效（不能直接写 item.m_name.toLatin1().constData()）。
	*/
	ElfSymbolFilterStat localStat;
	QSet<QString> seenNameSet;

	for (int i = 0; i < m_symbolItemList.size(); ++i)
	{
		const SymbolItem &item = m_symbolItemList[i];

		const QByteArray typeBytes = item.m_type.toLatin1();
		const QByteArray bindBytes = item.m_bind.toLatin1();
		const QByteArray ndxBytes = item.m_ndx.toLatin1();
		const QByteArray nameBytes = item.m_name.toLatin1();

		ElfSymbolView symbol;
		symbol.type = typeBytes.constData();
		symbol.bind = bindBytes.constData();
		symbol.ndx = ndxBytes.constData();
		symbol.name = nameBytes.constData();
		symbol.address = item.m_address;
		symbol.size = item.m_size;

		ElfSymbolClass symbolClass = elfClassifySymbol(symbol);

		/* 同名去重放在规则层之外：static 变量跨编译单元会重名，保留第一个并计数 */
		if (symbolClass == ElfSymKeep)
		{
			if (seenNameSet.contains(item.m_name))
			{
				symbolClass = ElfSymSkipDuplicate;
			}
			else
			{
				seenNameSet.insert(item.m_name);
			}
		}

		elfCountSymbolClass(localStat, symbolClass);

		if (symbolClass == ElfSymKeep)
		{
			gvNameList.append(item.m_name);
		}
	}

	if (stat != nullptr)
	{
		*stat = localStat;
	}

	return gvNameList;
}

void SymbolTableInfo::clear()
{
	m_fullFileName.clear();
	m_symbolItemList.clear();
}

bool SymbolTableInfo::parseFromReadelfResult(const QString &result)
{
	m_symbolItemList.clear();

	QList<QString> lineList = result.split("\n", QString::SkipEmptyParts);

	int symtabIndex = -1;
	for (int i = 0; i < lineList.size(); ++i)
	{
		if (lineList[i].contains("'.symtab'"))
		{ 
			symtabIndex = i;
			break;
		}
	}
	if (symtabIndex < 0)
	{
		QString log = QString("Can not find '.symtab'.");
		Log::warn(log);
		return false;
	}
	
	// 删除0-symtabIndex+1('.symtab' 后一行)
	for (int i = 0; i <= symtabIndex + 1; ++i)
	{
		lineList.removeAt(0);
	}

	// 解析每一行
	SymbolItem item;
	for (int i = 0; i < lineList.size(); ++i)
	{
		const QString &line = lineList[i];
		bool ok = item.fromString(line);
		if (!ok)
		{
			QString log = QString("Parse symbol item error. Line: %1").arg(line);
			Log::warn(log);
		}
		else
		{
			m_symbolItemList.append(item);
		}
	}
	return true;
}

bool SymbolTableInfoXMLManager::parseFromXML(SymbolTableInfo &symbolTable, const QString &fullName)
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

	eleToSymbolTableInfo(rootEle, symbolTable);

	return true;
}

bool SymbolTableInfoXMLManager::saveToXML(const SymbolTableInfo &symbolTable, const QString &fullName)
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

	QDomElement rootEle = symbolTableInfoToEle(doc, symbolTable);
	doc.appendChild(rootEle);

	QTextStream out_stream(&file);
	doc.save(out_stream, 4); //缩进4格
	file.close();

	return true;
}

QDomElement symbolTableInfoToEle(QDomDocument &doc, const SymbolTableInfo &info)
{
	QDomElement symbolTableEle = doc.createElement("SymbolTable");

	// fullFileName
	{
		QDomElement fullFileNameEle = doc.createElement("FullFileName");
		symbolTableEle.appendChild(fullFileNameEle);
		QDomText fullFileNameText = doc.createTextNode(info.m_fullFileName);
		fullFileNameEle.appendChild(fullFileNameText);
	}

	// symbolItemList
	{
		QDomElement symbolItemListEle = doc.createElement("SymbolItemList");
		symbolTableEle.appendChild(symbolItemListEle);

		for (int i = 0; i < info.m_symbolItemList.size(); ++i)
		{
			const SymbolItem &item = info.m_symbolItemList[i];
			QDomElement itemEle = doc.createElement("SymbolItem");
			symbolItemListEle.appendChild(itemEle);

			itemEle.setAttribute("number", item.m_number);
			itemEle.setAttribute("address", item.m_address);
			itemEle.setAttribute("size", item.m_size);

			itemEle.setAttribute("type", item.m_type);
			itemEle.setAttribute("bind", item.m_bind);
			itemEle.setAttribute("vis", item.m_vis);
			itemEle.setAttribute("ndx", item.m_ndx);
			itemEle.setAttribute("name", item.m_name);
		}
	}
	
	return symbolTableEle;
}

bool eleToSymbolTableInfo(const QDomElement &ele, SymbolTableInfo &info)
{
	// fullFileName ele
	QDomElement fullFileNameEle = ele.firstChildElement("FullFileName");
	if (!fullFileNameEle.isNull())
	{
		info.m_fullFileName = fullFileNameEle.text();
	}

	// SymbolItemList ele
	QDomElement symbolItemListEle = ele.firstChildElement("SymbolItemList");
	if (!symbolItemListEle.isNull())
	{
		QDomNodeList list = symbolItemListEle.childNodes();
		for (int i = 0; i < list.size(); ++i)
		{
			QDomNode node = list.at(i);
			if (node.isElement())
			{
				QDomElement itemEle = node.toElement();
				SymbolItem item;

				item.m_number = itemEle.attribute("number").toInt();
				item.m_address = itemEle.attribute("address").toUInt();
				item.m_size = itemEle.attribute("size").toInt();

				item.m_type = itemEle.attribute("type");
				item.m_bind = itemEle.attribute("bind");
				item.m_vis = itemEle.attribute("vis");
				item.m_ndx = itemEle.attribute("ndx");
				item.m_name = itemEle.attribute("name");

				info.m_symbolItemList.append(item);
			}
		}
	}
	return true;
}
