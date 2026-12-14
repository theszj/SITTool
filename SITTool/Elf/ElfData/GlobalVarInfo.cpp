#include "GlobalVarInfo.h"

bool GlobalVarInfoXMLManager::parseFromXML(GVInfo &gvInfo, const QString &fullName)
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

	gvInfo.m_gvNameInfoList.clear();
	gvInfo.m_varTypeInfoList.clear();

	// 获取根节点
	QDomElement root = doc.documentElement(); //返回根节点
	eleToGVInfo(root, gvInfo);	
	
	return true;
}

bool GlobalVarInfoXMLManager::saveToXML(const GVInfo &gvInfo, const QString &fullName)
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
		写入头
		添加root
		添加宏列表
		添加变量名称列表
		添加类型列表
	*/

	// write head
	QDomDocument doc;
	QDomProcessingInstruction instruction = doc.createProcessingInstruction("xml", "version=\"1.0\" encoding=\"UTF-8\"");
	doc.appendChild(instruction);
		
	// add root
	QDomElement root = gvInfoToEle(doc, gvInfo);
	doc.appendChild(root);
	
	QTextStream out_stream(&file);
	doc.save(out_stream, 4); //缩进4格
	file.close();

	result = true;
	return result;
}

QDomElement varTypeInfoToEle(QDomDocument &doc, const VarTypeInfo &typeInfo)
{
	QDomElement varTypeEle = doc.createElement("VarType");

	varTypeEle.setAttribute("name", typeInfo.m_typeName);
	varTypeEle.setAttribute("varname", typeInfo.m_varName);
	varTypeEle.setAttribute("flag", typeInfo.m_flag);
	varTypeEle.setAttribute("arraydim", typeInfo.m_arrayDim);
	varTypeEle.setAttribute("arraysizestr", typeInfo.m_arraySizeStr);
	varTypeEle.setAttribute("pointerdim", typeInfo.m_pointerDim);

	varTypeEle.setAttribute("isbitfield", typeInfo.m_isBitField);
	varTypeEle.setAttribute("startbitfield", typeInfo.m_startBitField);
	varTypeEle.setAttribute("bitfieldsize", typeInfo.m_bitFieldSize);

	varTypeEle.setAttribute("isfun", typeInfo.m_isFun);
	varTypeEle.setAttribute("funprototype", typeInfo.m_funPrototype);

	varTypeEle.setAttribute("enumlabellist", typeInfo.enumLabelListToString());
	varTypeEle.setAttribute("enumvaluelist", typeInfo.enumValueListToString());

	for (int i = 0; i < typeInfo.m_childList.size(); ++i)
	{
		const VarTypeInfo &info = typeInfo.m_childList[i];
		QDomElement childEle = varTypeInfoToEle(doc, info);
		varTypeEle.appendChild(childEle);
	}
	return varTypeEle;
}

bool eleToVarTypeInfo(const QDomElement &ele, VarTypeInfo &typeInfo)
{
	typeInfo.m_typeName = ele.attribute("name");
	typeInfo.m_varName = ele.attribute("varname");
	typeInfo.m_flag = ele.attribute("flag").toInt();
	typeInfo.m_arrayDim = ele.attribute("arraydim").toInt();
	typeInfo.m_arraySizeStr = ele.attribute("arraysizestr");
	typeInfo.toArraySizeList();
	typeInfo.m_pointerDim = ele.attribute("pointerdim").toInt();

	typeInfo.m_isBitField = ele.attribute("isbitfield").toInt();
	typeInfo.m_startBitField = ele.attribute("startbitfield").toInt();
	typeInfo.m_bitFieldSize = ele.attribute("bitfieldsize").toInt();
		
	typeInfo.m_isFun = ele.attribute("isfun").toInt();
	typeInfo.m_funPrototype = ele.attribute("funprototype");

	QString labelStr = ele.attribute("enumlabellist");
	typeInfo.enumLabelListFromString(labelStr);
	QString valueStr = ele.attribute("enumvaluelist");
	typeInfo.enumValueListFromString(labelStr);

	QDomNodeList list = ele.childNodes();
	for (int i = 0; i < list.count(); i++) //遍历子元素
	{
		QDomNode node = list.at(i);
		if (node.isElement())
		{
			QDomElement childEle = node.toElement(); 
			VarTypeInfo childInfo;
			bool result = eleToVarTypeInfo(childEle, childInfo);
			if (!result)
			{
				return result;
			}
			typeInfo.m_childList.append(childInfo);
		}
	}
	return true;
}

QDomElement gvInfoToEle(QDomDocument &doc, const GVInfo &gvInfo)
{
	QDomElement gvInfoEle = doc.createElement("GVInfo");

	// 添加变量名称列表
	{
		QDomElement nameListEle = doc.createElement("VarNameList");
		gvInfoEle.appendChild(nameListEle);

		for (int i = 0; i < gvInfo.m_gvNameInfoList.size(); ++i)
		{
			const VarNameInfo &info = gvInfo.m_gvNameInfoList[i];
			QDomElement varNameEle = doc.createElement("VarName");
			nameListEle.appendChild(varNameEle);

			varNameEle.setAttribute("name", info.m_varName);
			varNameEle.setAttribute("type", info.m_varType);
			varNameEle.setAttribute("arraydim", info.m_arrayDim);
			varNameEle.setAttribute("arraysizestr", info.m_arraySizeStr);
			varNameEle.setAttribute("pointerdim", info.m_pointerDim);
		}
	}

	// 添加类型列表
	{
		QDomElement typeListEle = doc.createElement("VarTypeList");
		gvInfoEle.appendChild(typeListEle);

		for (int i = 0; i < gvInfo.m_varTypeInfoList.size(); ++i)
		{
			const VarTypeInfo &info = gvInfo.m_varTypeInfoList[i];
			QDomElement varNameEle = varTypeInfoToEle(doc, info);
			typeListEle.appendChild(varNameEle);
		}
	}

	return gvInfoEle;
}

bool eleToGVInfo(const QDomElement &ele, GVInfo &gvInfo)
{
	// 变量名称列表
	QDomElement varNameListEle = ele.firstChildElement("VarNameList");
	if (!varNameListEle.isNull())
	{
		QDomNodeList list = varNameListEle.childNodes();
		for (int i = 0; i < list.size(); ++i)
		{
			QDomNode node = list.at(i);
			if (node.isElement())
			{
				QDomElement varNameEle = node.toElement();
				VarNameInfo varNameInfo;
				varNameInfo.m_varName = varNameEle.attribute("name");
				varNameInfo.m_varType = varNameEle.attribute("type");
				varNameInfo.m_arrayDim = varNameEle.attribute("arraydim").toInt();
				varNameInfo.m_arraySizeStr = varNameEle.attribute("arraysizestr");
				varNameInfo.toArraySizeList();
				varNameInfo.m_pointerDim = varNameEle.attribute("pointerdim").toInt();
				gvInfo.m_gvNameInfoList.append(varNameInfo);
			}
		}
	}

	// 变量类型列表
	QDomElement varTypeListEle = ele.firstChildElement("VarTypeList");
	if (!varTypeListEle.isNull())
	{
		QDomNodeList list = varTypeListEle.childNodes();
		for (int i = 0; i < list.size(); ++i)
		{
			QDomNode node = list.at(i);
			if (node.isElement())
			{
				QDomElement varTypeEle = node.toElement();
				VarTypeInfo typeInfo;
				bool r = eleToVarTypeInfo(varTypeEle, typeInfo);
				if (!r)
				{
					return r;
				}
				gvInfo.m_varTypeInfoList.append(typeInfo);
			}
		}
	}
	return true;
}

bool VarNameInfo::toArraySizeList()
{
	bool result = false;

	m_arraySizeList.clear();
	QList<QString> splits = m_arraySizeStr.split(",", QString::SkipEmptyParts);
	for (int i = 0; i < splits.size(); ++i)
	{
		int temp = splits[i].toInt();
		m_arraySizeList.append(temp);
	}
	if (m_arraySizeList.size() != m_arrayDim)
	{
		return result;
	}

	result = true;
	return result;
}

bool VarNameInfo::fromArraySizeList()
{
	bool result = true;

	m_arraySizeStr.clear();
	for (int i = 0; i < m_arraySizeList.size(); ++i)
	{
		if (i == 0)
		{
			m_arraySizeStr.append(QString("%1").arg(m_arraySizeList[i]));
		}
		else
		{
			m_arraySizeStr.append(QString(",%1").arg(m_arraySizeList[i]));
		}
	}

	return result;
}

QString VarTypeInfo::enumLabelListToString() const
{
	QString str = m_enumLabelList.join(",");
	return str;
}

void VarTypeInfo::enumLabelListFromString(const QString &lableStr)
{
	m_enumLabelList = lableStr.split(",");
}

QString VarTypeInfo::enumValueListToString() const
{
	QString str = m_enumValueList.join(",");
	return str;
}

void VarTypeInfo::enumValueListFromString(const QString &valueStr)
{
	m_enumValueList = valueStr.split(",");
}

bool VarTypeInfo::toArraySizeList()
{
	bool result = false;

	m_arraySizeList.clear();
	QList<QString> splits = m_arraySizeStr.split(",", QString::SkipEmptyParts);
	for (int i = 0; i < splits.size(); ++i)
	{
		int temp = splits[i].toInt();
		m_arraySizeList.append(temp);
	}
	if (m_arraySizeList.size() != m_arrayDim)
	{
		return result;
	}

	result = true;
	return result;
}

bool VarTypeInfo::fromArraySizeList()
{
	bool result = true;

	m_arraySizeStr.clear();
	for (int i = 0; i < m_arraySizeList.size(); ++i)
	{
		if (i == 0)
		{
			m_arraySizeStr.append(QString("%1").arg(m_arraySizeList[i]));
		}
		else
		{
			m_arraySizeStr.append(QString(",%1").arg(m_arraySizeList[i]));
		}
	}

	return result;
}
