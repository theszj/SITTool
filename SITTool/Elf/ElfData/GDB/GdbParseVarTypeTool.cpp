#include "GdbParseVarTypeTool.h"

GdbParseVarTypeTool::GdbParseVarTypeTool(QObject *parent)
	: QObject(parent)
{
	initProcess();
}

GdbParseVarTypeTool::~GdbParseVarTypeTool()
{

}

void GdbParseVarTypeTool::start()
{
	m_aborted = false;
	m_gvInfo.m_gvNameInfoList.clear();
	m_gvInfo.m_varTypeInfoList.clear();
	clearDatas();

	/* S15：统计清零，候选数 = 符号表筛完的个数 */
	m_requestCount = m_gvNameList.size();
	m_parsedCount = 0;
	m_skippedFuncCount = 0;
	m_failedNameList.clear();

	m_stage = GPTSNone;
	QString cmd = m_gdbPath;

#if defined(Q_OS_WIN)
	QFileInfo fileInfo(cmd);

	// 设置环境变量
	{
		QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
		env.insert("PATH", QString("%1;%2").arg(fileInfo.absolutePath()).arg(env.value("PATH")));
		mp_process->setProcessEnvironment(env);
	}
#endif
	
	QList<QString> args;
	args << m_elfFilePath;
		
	m_stage = GPTSGlobalVar;
	m_curGVNameIndex = -1;
	mp_process->start(cmd, args);
}

void GdbParseVarTypeTool::slotProcessFinished(int exitCode, QProcess::ExitStatus exitStatus)
{	
	/* abort() 的 kill 也会走到这里：这时 m_gvInfo 是半截数据，绝不能当解析结果发出去 */
	if (m_aborted)
	{
		return;
	}

	m_stage = GPTSFinished;
	emit signalProcFinished();
}

void GdbParseVarTypeTool::abort()
{
	m_aborted = true;
	if (mp_process != nullptr && mp_process->state() != QProcess::NotRunning)
	{
		mp_process->kill();
	}
}

void GdbParseVarTypeTool::slotReadStandardError()
{
	QString log = mp_process->readAllStandardError();
	Log::warn(log);
}

void GdbParseVarTypeTool::slotReadStandardOutput()
{
	/* 中止后不再推进解析状态机：进程被 kill 时还可能吐最后一点输出 */
	if (m_aborted)
	{
		return;
	}

	bool ok;
	QString log;
	QByteArray data = mp_process->readAllStandardOutput();
	m_gdbRemainOutput.append(data);
	QString temp = QString(m_gdbRemainOutput).trimmed();

	// 没有接收完，则继续等数据
	if (!temp.endsWith("(gdb)"))
	{
		return;
	}

	// 解析全局变量信息
	if (m_stage == GPTSGlobalVar)
	{
		// 解析gdb输出
		if (m_curGVNameIndex >= 0 && m_curGVNameIndex < m_gvNameList.size())
		{
			QString gvName = m_gvNameList[m_curGVNameIndex];
			VarNameInfo varNameInfo;
			int type = 0;
			ok = parseGVNameInfo(gvName, m_gdbRemainOutput, type, varNameInfo);
			
			// 全局变量
			if (ok && type == 0)
			{
				m_gvInfo.m_gvNameInfoList.append(varNameInfo);
				m_parsedCount++;
			}
			else if (type == 1)
			{
				/* 函数：readelf 已经按 OBJECT 筛过，正常不该出现；出现就记一笔，不刷日志 */
				m_skippedFuncCount++;
			}
			else
			{
				/* S15：失败的候选必须计数 + 留名字，否则"符号 4178 / 可用 82"这种差值
				   没法解释。（失败原因通常是 `no debug info` 或名字被 readelf 截断） */
				m_failedNameList.append(gvName);

				QString log = QString::fromLocal8Bit("Parse global name info failed. GVName: %1. Data: %2").arg(gvName).arg(QString(m_gdbRemainOutput));
				Log::warn(log);
			}
		}
		
		m_gdbRemainOutput.clear();
		m_curGVNameIndex++;
		if (m_curGVNameIndex == m_gvNameList.size())
		{
			// 下一步：获取类型
			m_stage = GPTSType;

			// 根据类型数据，初始m_typeNameTypeDataMap
			dealGVNameTypeDataMap();

			// 将原始类型添加进去
			{
				QList<QString> pTypeList = g_ptNameInfoMap.keys();
				for (int i = 0; i < pTypeList.size(); ++i)
				{
					const QString &typeName = pTypeList[i];
					m_typeNameTypeDataMap.insert(typeName, typeName);
				}
			}
			initNeedGDBTypeNameList();
		}
		else
		{
			QString gvName = m_gvNameList[m_curGVNameIndex];
			QString cmd = QString("ptype %1\n").arg(gvName);
			mp_process->write(cmd.toLocal8Bit());
		}
	}

	// 解析类型
	if (m_stage == GPTSType)
	{
		// 存储gdb输出内容
		if (!m_gdbRemainOutput.isEmpty())
		{
			QString typeName = m_needGDBTypeNameList.first();
			QString typeData;
			ok = parseTypeDataWithGDBOutput(m_gdbRemainOutput, typeData);
			if (!ok)
			{
				log = QString("Parse gdb output error. Type name: %1. Data: %2").arg(typeName).arg(QString(m_gdbRemainOutput));
				Log::warn(log);
				m_errorTypeNameSet.insert(typeName);
			}
			else
			{
				m_typeNameTypeDataMap.insert(typeName, typeData);

				// 0：其他；3：struct；5：enum；6：union
				int type = parseTypeWithTypeData(typeData);
				if (type == 3 || type == 6)
				{
					QList<QString> fieldList;
					parseFieldTypeListWithTypeData(typeData, fieldList);
					for (int i = 0; i < fieldList.size(); ++i)
					{
						const QString &fieldTypeName = fieldList[i];
						if (isPrimitiveType(fieldTypeName) || m_typeNameTypeDataMap.contains(fieldTypeName))
						{
							continue;
						}
						if (!m_needGDBTypeNameList.contains(fieldTypeName))
						{
							m_needGDBTypeNameList.prepend(fieldTypeName);
						}
					}
				}
			}

			predealNeedGDBTypeNameList();
		}		
		
		m_gdbRemainOutput.clear();
		
		// 所有类型获取完成
		if (m_needGDBTypeNameList.isEmpty())
		{
			// 添加所有的原始类型
			{
				QList<QString> ptList = g_ptNameInfoMap.keys();
				for (int i = 0; i < ptList.size(); ++i)
				{
					const QString &typeName = ptList[i];
					VarTypeInfo typeInfo;
					typeInfo.m_typeName = typeName;
					typeInfo.m_flag = 0;
					m_validTypeNameTypeInfoMap.insert(typeInfo.m_typeName, typeInfo);
				}
			}


			dealAllTypeData();
			m_gvInfo.m_varTypeInfoList = m_validTypeNameTypeInfoMap.values();

			/* S15：把"候选 → 成功 → 最终可用"这条差值链打进日志。
			   候选 - 成功 = 无符号/无调试信息；成功 - 最终 = 类型建不出来（如无名 struct）。
			   三个数字与对话框顶部"符号 / 候选 / 可用"一一对应，出问题不用再靠猜。 */
			{
				QString summary = QString::fromLocal8Bit(
					"ELF 变量解析完成：候选 %1，取到类型 %2，失败 %3（函数 %4），最终可用 %5")
					.arg(m_requestCount).arg(m_parsedCount).arg(m_failedNameList.size())
					.arg(m_skippedFuncCount).arg(m_gvInfo.m_gvNameInfoList.size());
				Log::info(summary);

				if (!m_failedNameList.isEmpty())
				{
					QString failedNames = m_failedNameList.mid(0, 10).join(QString(", "));
					if (m_failedNameList.size() > 10)
					{
						failedNames += QString::fromLocal8Bit(" …（共 %1 个）").arg(m_failedNameList.size());
					}
					Log::warn(QString::fromLocal8Bit("ELF 变量解析失败的符号（无调试信息或被 readelf 截断）：%1")
						.arg(failedNames));
				}
			}
			
			/*
				退出QProcess
				解析所有类型信息
			*/
			QByteArray cmd = "quit\n";
			mp_process->write(cmd);		

			return;
		}
		
		QString nextVarType = m_needGDBTypeNameList.first();
		QString cmd = QString("ptype %1\n").arg(nextVarType);
		mp_process->write(cmd.toLocal8Bit());
	}
}

void GdbParseVarTypeTool::initProcess()
{
	mp_process = new QProcess(this);
	connect(mp_process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, &GdbParseVarTypeTool::slotProcessFinished);
	connect(mp_process, &QProcess::readyReadStandardError, this, &GdbParseVarTypeTool::slotReadStandardError);
	connect(mp_process, &QProcess::readyReadStandardOutput, this, &GdbParseVarTypeTool::slotReadStandardOutput);
}

void GdbParseVarTypeTool::clearDatas()
{
	m_gvNameTypeDataMap.clear();
	m_gvNameTypeNameMap.clear();
	m_typeNameTypeDataMap.clear();

	m_structNoNameTypeDataSet.clear();
	m_structNoNameTypeDataTypeNameMap.clear();
	m_unionNoNameTypeDataSet.clear();
	m_unionNoNameTypeDataTypeNameMap.clear();
	m_enumNoNameTypeDataSet.clear();
	m_enumNoNameTypeDataTypeNameMap.clear();

	m_validTypeNameTypeInfoMap.clear();
	m_needGDBTypeNameList.clear();
	m_errorTypeNameSet.clear();
}

void GdbParseVarTypeTool::dealGVNameTypeDataMap()
{
	/*
		处理m_gvNameTypeDataMap	
			根据变量名称，获取变量类型
			是否只有struct
			是否只有union
	*/

	auto iter = m_gvNameTypeDataMap.begin();
	for (; iter != m_gvNameTypeDataMap.end(); ++iter)
	{
		const QString &gvName = iter.key();
		const QString &typeData = iter.value();
		
		if (!m_gvNameTypeNameMap.contains(gvName))
		{
			continue;
		}

		const QString &typeName = m_gvNameTypeNameMap[gvName];
		if (typeName == QString("struct"))
		{
			m_structNoNameTypeDataSet.insert(typeData);
		}
		else if (typeName == QString("union"))
		{
			m_unionNoNameTypeDataSet.insert(typeData);
		}
		else if (typeName == QString("enum"))
		{
			m_enumNoNameTypeDataSet.insert(typeData);
		}
		else
		{
			if (m_typeNameTypeDataMap.contains(typeName))
			{
				continue;
			}
			m_typeNameTypeDataMap.insert(typeName, typeData);
		}
	}
}

int GdbParseVarTypeTool::parseTypeWithTypeData(const QString &typeData)
{
	// 0：其他；3：struct；5：enum；6：union
	int type = -1;
	if (typeData.startsWith(QString("struct ")))
	{
		type = 3;
	}
	else if (typeData.startsWith(QString("union ")))
	{
		type = 6;
	}
	else if (typeData.startsWith(QString("enum ")))
	{
		type = 5;
	}
	else
	{
		type = 0;
	}

	return type;
}

bool GdbParseVarTypeTool::parseFieldTypeListWithTypeData(const QString &typeData, QList<QString> &fieldList)
{
	fieldList.clear();
	bool result = false;

	int leftIndex = typeData.indexOf("{");
	int rightIndex = typeData.indexOf("}", leftIndex);
	QString temp = typeData.mid(leftIndex + 1, rightIndex - leftIndex - 1).trimmed();

	QList<QString> lineList = temp.split("\n", QString::SkipEmptyParts);
	for (int i = 0; i < lineList.size(); ++i)
	{
		QString line = lineList[i];
		if (line.contains(QString("<no data fields>")))
		{
			fieldList.clear();
			break;
		}

		// 是否有:
		if (line.contains(":"))
		{
			line = line.split(":", QString::SkipEmptyParts).first().trimmed();
		}

		QList<QString> splits = line.split(" ", QString::SkipEmptyParts);
		splits.pop_back();
		QString fieldType = splits.join(" ");
		fieldList.append(fieldType);
	}	

	result = true;
	return result;
}

bool GdbParseVarTypeTool::parseEnumLabelValueWithTypeData(const QString &typeData, QList<QString> &enumLabelList, QList<QString> &enumValueList)
{
	/*
		xxx {
		x1,x2,x3
		}
	*/
	enumLabelList.clear();
	enumValueList.clear();

	bool result = false;

	int leftIndex = typeData.indexOf("{");
	int rightIndex = typeData.indexOf("}", leftIndex);
	QString temp = typeData.mid(leftIndex + 1, rightIndex - leftIndex - 1);
	temp.remove("\n");
	QList<QString> splits = temp.split(",", QString::SkipEmptyParts);

	for (int i = 0; i < splits.size(); ++i)
	{
		QString labelValue = splits[i].trimmed();
		QList<QString> equalList = labelValue.split("=", QString::SkipEmptyParts);
		QString label = equalList[0].trimmed();
		QString value;
		if (equalList.size() == 2)
		{
			value = equalList[1].trimmed();
		}
		enumLabelList.append(label);
		enumValueList.append(value);
	}

	result = true;
	return result;
}

void GdbParseVarTypeTool::initNeedGDBTypeNameList()
{
	m_needGDBTypeNameList.clear();
	/*
		m_typeNameTypeDataMap
		m_structNoNameTypeDataSet
		m_unionNoNameTypeDataSet
	*/

	for (auto iter = m_typeNameTypeDataMap.begin(); iter != m_typeNameTypeDataMap.end(); ++iter)
	{
		const QString &typeName = iter.key();
		const QString &typeData = iter.value();

		if (isPrimitiveType(typeName))
		{
			continue;
		}
		// 0：其他；3：struct；5：enum；6：union
		int type = parseTypeWithTypeData(typeData);
		if (type == 3 || type == 6)
		{
			QList<QString> fieldList;
			parseFieldTypeListWithTypeData(typeData, fieldList);
			for (int i = 0; i < fieldList.size(); ++i)
			{
				const QString &fieldTypeName = fieldList[i];
				if (isPrimitiveType(fieldTypeName) || m_typeNameTypeDataMap.contains(fieldTypeName))
				{
					continue;
				}
				if (!m_needGDBTypeNameList.contains(fieldTypeName))
				{
					m_needGDBTypeNameList.append(fieldTypeName);
				}
			}
		}
	}

	for (auto iter = m_structNoNameTypeDataSet.begin(); iter != m_structNoNameTypeDataSet.end(); ++iter)
	{
		const QString &typeData = *iter;

		// 0：其他；3：struct；5：enum；6：union
		int type = parseTypeWithTypeData(typeData);
		if (type == 3 || type == 6)
		{
			QList<QString> fieldList;
			parseFieldTypeListWithTypeData(typeData, fieldList);
			for (int i = 0; i < fieldList.size(); ++i)
			{
				const QString &fieldTypeName = fieldList[i];
				if (isPrimitiveType(fieldTypeName) || m_typeNameTypeDataMap.contains(fieldTypeName))
				{
					continue;
				}
				if (!m_needGDBTypeNameList.contains(fieldTypeName))
				{
					m_needGDBTypeNameList.append(fieldTypeName);
				}
			}
		}
	}

	for (auto iter = m_unionNoNameTypeDataSet.begin(); iter != m_unionNoNameTypeDataSet.end(); ++iter)
	{
		const QString &typeData = *iter;

		// 0：其他；3：struct；5：enum；6：union
		int type = parseTypeWithTypeData(typeData);
		if (type == 3 || type == 6)
		{
			QList<QString> fieldList;
			parseFieldTypeListWithTypeData(typeData, fieldList);
			for (int i = 0; i < fieldList.size(); ++i)
			{
				const QString &fieldTypeName = fieldList[i];
				if (isPrimitiveType(fieldTypeName) || m_typeNameTypeDataMap.contains(fieldTypeName))
				{
					continue;
				}
				if (!m_needGDBTypeNameList.contains(fieldTypeName))
				{
					m_needGDBTypeNameList.append(fieldTypeName);
				}
			}
		}
	}

}

bool GdbParseVarTypeTool::parseTypeDataWithGDBOutput(const QByteArray &gdbData, QString &typeData)
{
	QList<QString> splits = QString(gdbData).split("\n", QString::SkipEmptyParts);

	// 去掉首尾空格
	{
		for (int i = 0; i < splits.size(); ++i)
		{
			splits[i] = splits[i].trimmed();
		}
	}
	// 去掉最后一行 (gdb)
	splits.removeLast();

	if (splits.isEmpty())
	{
		return false;
	}

	if (!splits[0].startsWith("type ="))
	{
		return false;
	}
	splits[0] = splits[0].remove("type =").trimmed();

	// 如果是enum需要单独处理
	/*
		将gdb output 转成
		enum x {
		x1,x2=2,x3,x4,x5
		}
	*/
	if (splits[0].startsWith("enum "))
	{
		int leftBracketIndex = splits[0].indexOf("{");
		QString typeName = splits[0].mid(0, leftBracketIndex).trimmed();
		
		QString temp = splits.join("");
		temp.remove(" ");

		leftBracketIndex = temp.indexOf("{");
		int rightBracketIndex = temp.indexOf("}");
		splits.clear();
		
		splits.append(QString("%1 {").arg(typeName));
		splits.append(temp.mid(leftBracketIndex + 1, rightBracketIndex - leftBracketIndex - 1));
		splits.append(QString("}"));
	}

	typeData = splits.join("\n");	
	return true;
}

void GdbParseVarTypeTool::predealNeedGDBTypeNameList()
{
	// 预处理变量类型

	while (true)
	{
		if (m_needGDBTypeNameList.isEmpty())
		{
			return;
		}

		QString typeName = m_needGDBTypeNameList.first();
		if (m_typeNameTypeDataMap.contains(typeName))
		{
			m_needGDBTypeNameList.removeAt(0);
			continue;
		}

		if (m_errorTypeNameSet.contains(typeName))
		{
			m_needGDBTypeNameList.removeAt(0);
			continue;
		}
		break;
	}
}

void GdbParseVarTypeTool::dealAllTypeData()
{	
	/*
		解析所有类型信息
		处理m_structNoNameTypeDataSet，m_unionNoNameTypeDataSet，m_enumNoNameTypeDataSet
	*/
	QString log;
	bool ok;
	QList<QString> needDealTypeNameList = m_typeNameTypeDataMap.keys();
	while (!needDealTypeNameList.isEmpty())
	{
		const QString &typeName = needDealTypeNameList.first();
		
		if (!m_typeNameTypeDataMap.contains(typeName))
		{
			m_errorTypeNameSet.insert(typeName);
			needDealTypeNameList.removeAt(0);
			continue;
		}

		if (m_validTypeNameTypeInfoMap.contains(typeName))
		{
			needDealTypeNameList.removeAt(0);
			continue;
		}
		if (m_errorTypeNameSet.contains(typeName))
		{
			needDealTypeNameList.removeAt(0);
			continue;
		}
		
		
		const QString &typeData = m_typeNameTypeDataMap[typeName];
		
		// 0：其他；3：struct；5：enum；6：union
		int type = parseTypeWithTypeData(typeData);
		// 0：其他
		if (type == 0)
		{
			dealOtherTypeData(typeName, typeData);
		}
		// 5: enum
		else if (type == 5)
		{
			dealEnumTypeData(typeName, typeData);
		}
		// 3:struct, 6:union
		else
		{
			int flag = type;
			QString unknownFieldTypeName;
			dealStructUnionTypeData(unknownFieldTypeName, flag, typeName, typeData);
			if (!unknownFieldTypeName.isEmpty())
			{
				if (m_errorTypeNameSet.contains(unknownFieldTypeName))
				{
					m_errorTypeNameSet.insert(typeName);
				}
				else
				{
					needDealTypeNameList.prepend(unknownFieldTypeName);
				}				
			}
		}
	}

	// 处理m_structNoNameTypeDataSet，m_unionNoNameTypeDataSet，m_enumNoNameTypeDataSet
	{
		dealStructUnionNoNameTypeData(3);
		dealStructUnionNoNameTypeData(6);
		dealEnumNoNameTypeData();
	}

	// 更新全局变量类型名称（noName）
	{
		for (int i = 0; i < m_gvInfo.m_gvNameInfoList.size(); ++i)
		{
			VarNameInfo &nameInfo = m_gvInfo.m_gvNameInfoList[i];
			const QString &gvName = nameInfo.m_varName;
			if (nameInfo.m_varType == "struct")
			{
				const QString &typeData = m_gvNameTypeDataMap[gvName];
				if (m_structNoNameTypeDataTypeNameMap.contains(typeData))
				{
					nameInfo.m_varType = m_structNoNameTypeDataTypeNameMap[typeData];
				}
				else
				{
					m_gvInfo.m_gvNameInfoList.removeAt(i);
					i--;
				}
			}
			else if (nameInfo.m_varType == "union")
			{
				const QString &typeData = m_gvNameTypeDataMap[gvName];
				if (m_unionNoNameTypeDataTypeNameMap.contains(typeData))
				{
					nameInfo.m_varType = m_unionNoNameTypeDataTypeNameMap[typeData];
				}
				else
				{
					m_gvInfo.m_gvNameInfoList.removeAt(i);
					i--;
				}
			}
			else if (nameInfo.m_varType == "enum")
			{
				const QString &typeData = m_gvNameTypeDataMap[gvName];
				if (m_enumNoNameTypeDataTypeNameMap.contains(typeData))
				{
					nameInfo.m_varType = m_enumNoNameTypeDataTypeNameMap[typeData];
				}
				else
				{
					m_gvInfo.m_gvNameInfoList.removeAt(i);
					i--;
				}
			}
		}
	}
}

bool GdbParseVarTypeTool::dealOtherTypeData(const QString &typeName, const QString &typeData)
{
	/*
		Fun
		原始类型
	*/
	if (typeData.contains("(*)"))
	{
		VarTypeInfo typeInfo;
		typeInfo.m_typeName = typeName;
		typeInfo.m_flag = 4;
		typeInfo.m_isFun = 1;
		typeInfo.m_funPrototype = typeData;
		m_validTypeNameTypeInfoMap.insert(typeInfo.m_typeName, typeInfo);
	}
	else
	{
		if (isPrimitiveType(typeName))
		{
			VarTypeInfo typeInfo;
			typeInfo.m_typeName = typeName;
			typeInfo.m_flag = 0;
			m_validTypeNameTypeInfoMap.insert(typeInfo.m_typeName, typeInfo);
		}
		else
		{
			QString oriTypeName = typeData;
			if (!m_validTypeNameTypeInfoMap.contains(oriTypeName))
			{
				VarTypeInfo oriTypeInfo;
				oriTypeInfo.m_typeName = oriTypeName;
				oriTypeInfo.m_flag = 0;
				m_validTypeNameTypeInfoMap.insert(oriTypeInfo.m_typeName, oriTypeInfo);
			}
			// 获取原始类型
			VarTypeInfo oriTypeInfo = m_validTypeNameTypeInfoMap[oriTypeName];
			oriTypeInfo.m_childList.clear();

			VarTypeInfo typeInfo;
			typeInfo.m_typeName = typeName;
			// 构建类型（flag=1(typedef)）
			typeInfo.m_flag = 1;
			typeInfo.m_childList.append(oriTypeInfo);

			m_validTypeNameTypeInfoMap.insert(typeInfo.m_typeName, typeInfo);
		}
	}
	return true;
}

bool GdbParseVarTypeTool::dealEnumTypeData(const QString &typeName, const QString &typeData)
{
	QList<QString> enumLabelList;
	QList<QString> enumValueList;

	parseEnumLabelValueWithTypeData(typeData, enumLabelList, enumValueList);

	VarTypeInfo typeInfo;
	typeInfo.m_typeName = typeName;
	typeInfo.m_flag = 5;
	typeInfo.m_enumLabelList = enumLabelList;
	typeInfo.m_enumValueList = enumValueList;

	m_validTypeNameTypeInfoMap.insert(typeInfo.m_typeName, typeInfo);

	// 判断m_enumNoNameTypeDataSet
	if (m_enumNoNameTypeDataSet.contains(typeData))
	{
		m_enumNoNameTypeDataTypeNameMap.insert(typeData, typeName);
	}
	return true;
}

bool GdbParseVarTypeTool::dealStructUnionTypeData(QString &unknownFieldTypeName, int flag, const QString &typeName, const QString &typeData)
{
	QString log;
	bool ok;
	unknownFieldTypeName.clear();

	QString oriTypeName;
	int leftBracketIndex = typeData.indexOf("{");
	int rightBracketIndex = typeData.indexOf("}", leftBracketIndex);
	// 获取原始类型
	{
		oriTypeName = typeData.mid(0, leftBracketIndex).trimmed();
		if (oriTypeName == "struct" || oriTypeName == "union")
		{
			oriTypeName = typeName;
		}
	}

	// 原始类型是否已经存在
	if (typeName != oriTypeName)
	{
		if (m_validTypeNameTypeInfoMap.contains(oriTypeName))
		{
			VarTypeInfo oriTypeInfo = m_validTypeNameTypeInfoMap[oriTypeName];
			oriTypeInfo.m_childList.clear();

			// 构建类型（flag=1(typedef)）
			VarTypeInfo typeInfo;
			typeInfo.m_typeName = typeName;
			typeInfo.m_flag = 1;
			typeInfo.m_childList.append(oriTypeInfo);
			m_validTypeNameTypeInfoMap.insert(typeInfo.m_typeName, typeInfo);

			return true;
		}

		if (m_errorTypeNameSet.contains(oriTypeName))
		{
			log = QString("Parse type name error. Type name: %1. Data: %2").arg(typeName).arg(typeData);
			Log::warn(log);

			m_errorTypeNameSet.insert(typeName);
			return false;
		}
	}

	VarTypeInfo oriTypeInfo;
	oriTypeInfo.m_typeName = oriTypeName;
	oriTypeInfo.m_flag = flag;

	QList<QString> tempList = typeData.split("\n", QString::SkipEmptyParts);
	tempList.removeFirst();
	tempList.removeLast();

	bool hasUnknownField = false;
	bool error = false;
	// 遍历所有的字段域
	int nextStartBitField = 0;
	for (int i = 0; i < tempList.size(); ++i)
	{
		QString line = tempList[i];

		// 解析struct 字段域
		// <no data fields>
		if (line.contains("<no data fields>"))
		{
			break;
		}
		VarTypeInfo typeInfo;
		ok = parseVarTypeInfoWithStructUnionLine(line, nextStartBitField, typeInfo);
		if (!ok)
		{
			log = QString("Parse type name error. Type name: %1. Data: %2").arg(oriTypeName).arg(typeData);
			Log::warn(log);

			m_errorTypeNameSet.insert(oriTypeName);
			m_errorTypeNameSet.insert(typeName);
			error = true;
			break;
		}
		// 字段类型存在
		if (m_validTypeNameTypeInfoMap.contains(typeInfo.m_typeName))
		{
			VarTypeInfo tempOriTypeInfo = m_validTypeNameTypeInfoMap[typeInfo.m_typeName];
			typeInfo.m_flag = tempOriTypeInfo.m_flag;

			// 函数
			if (typeInfo.m_flag == 4)
			{
				typeInfo.m_isFun = 1;
				typeInfo.m_funPrototype = tempOriTypeInfo.m_funPrototype;
			}
		}
		// 字段类型不存在，但是是指针，并且与原始类型一致
		else if (typeInfo.m_pointerDim > 0 && typeInfo.m_typeName == oriTypeName)
		{
			typeInfo.m_flag = oriTypeInfo.m_flag;
		}
		// 其他类型
		else
		{
			unknownFieldTypeName = typeInfo.m_typeName;
			hasUnknownField = true;
			break;
		}

		// 更新nextStartBitField
		if (typeInfo.m_isBitField)
		{
			nextStartBitField = typeInfo.m_startBitField + typeInfo.m_bitFieldSize;
		}
		else
		{
			nextStartBitField = 0;
		}

		oriTypeInfo.m_childList.append(typeInfo);
	}

	// 有不知道的字段域类型
	if (hasUnknownField)
	{
		return true;
	}
	if (error)
	{
		return false;
	}

	// 插入原始类型
	m_validTypeNameTypeInfoMap.insert(oriTypeInfo.m_typeName, oriTypeInfo);

	// 如果类型与原始类型不一致，创建flag=1的类型
	if (typeName != oriTypeName)
	{
		VarTypeInfo oriTypeInfo = m_validTypeNameTypeInfoMap[oriTypeName];
		oriTypeInfo.m_childList.clear();

		// 构建类型（flag=1(typedef)）
		VarTypeInfo typeInfo;
		typeInfo.m_typeName = typeName;
		typeInfo.m_flag = 1;
		typeInfo.m_childList.append(oriTypeInfo);
		m_validTypeNameTypeInfoMap.insert(typeInfo.m_typeName, typeInfo);
	}

	if (flag == 3)
	{
		// 判断m_structNoNameTypeDataSet
		if (m_structNoNameTypeDataSet.contains(typeData))
		{
			m_structNoNameTypeDataTypeNameMap.insert(typeData, typeName);
		}
	}
	else
	{
		// 判断m_unionNoNameTypeDataSet
		if (m_unionNoNameTypeDataSet.contains(typeData))
		{
			m_unionNoNameTypeDataTypeNameMap.insert(typeData, typeName);
		}
	}
	return true;
}

void GdbParseVarTypeTool::dealStructUnionNoNameTypeData(int flag)
{
	QSet<QString> *set = &m_structNoNameTypeDataSet;
	QMap<QString, QString> *map = &m_structNoNameTypeDataTypeNameMap;
	QString typeLabel = QString("struct");

	if (flag == 6)
	{
		set = &m_unionNoNameTypeDataSet;
		map = &m_unionNoNameTypeDataTypeNameMap;
		typeLabel = QString("union");
	}

	auto iter = set->begin();
	int index = 1;
	bool ok;
	QString log;

	for (; iter != set->end(); )
	{
		const QString &noNameTypeData = *iter;
		if (map->contains(noNameTypeData))
		{
			++iter;
			continue;
		}

		// struct $1, union $1
		QString noNameTypeName = QString("%1 $%2").arg(typeLabel).arg(index);
		
		// get field type name list
		QList<QString> fieldTypeNameList;
		parseFieldTypeListWithTypeData(noNameTypeData, fieldTypeNameList);
		
		QList<QString> needDealTypeNameList = fieldTypeNameList;
		while (!needDealTypeNameList.isEmpty())
		{
			const QString &typeName = needDealTypeNameList.first();

			if (!m_typeNameTypeDataMap.contains(typeName))
			{
				m_errorTypeNameSet.insert(typeName);
				needDealTypeNameList.removeAt(0);
				continue;
			}

			if (m_validTypeNameTypeInfoMap.contains(typeName))
			{
				needDealTypeNameList.removeAt(0);
				continue;
			}
			if (m_errorTypeNameSet.contains(typeName))
			{
				needDealTypeNameList.removeAt(0);
				continue;
			}
			
			const QString &typeData = m_typeNameTypeDataMap[typeName];

			// 0：其他；3：struct；5：enum；6：union
			int type = parseTypeWithTypeData(typeData);
			// 0：其他
			if (type == 0)
			{
				dealOtherTypeData(typeName, typeData);
			}
			// 5: enum
			else if (type == 5)
			{				
				dealEnumTypeData(typeName, typeData);
			}
			// 3:struct, 6:union
			else
			{
				int tempFlag = type;
				QString unknownFieldTypeName;				
				dealStructUnionTypeData(unknownFieldTypeName, tempFlag, typeName, typeData);
				if (!unknownFieldTypeName.isEmpty())
				{
					needDealTypeNameList.prepend(unknownFieldTypeName);
				}
			}
		}

		QString unknownFieldTypeName;
		ok = dealStructUnionTypeData(unknownFieldTypeName, flag, noNameTypeName, noNameTypeData);
		if (!ok || !unknownFieldTypeName.isEmpty())
		{
			log = QString("Parse %1 no name failed. Data: %2").arg(typeLabel).arg(noNameTypeData);
			Log::warn(log);
			iter = set->erase(iter);
			map->remove(noNameTypeData);
		}
		else
		{
			iter++;
			map->insert(noNameTypeData, noNameTypeName);
			index++;
		}
	}
}

void GdbParseVarTypeTool::dealEnumNoNameTypeData()
{
	auto iter = m_enumNoNameTypeDataSet.begin();
	int index = 1;
	for (; iter != m_enumNoNameTypeDataSet.end(); ++iter)
	{
		const QString &typeData = *iter;
		if (m_enumNoNameTypeDataTypeNameMap.contains(typeData))
		{
			continue;
		}

		// enum $1
		QString typeName = QString("enum $%1").arg(index++);
		dealEnumTypeData(typeName, typeData);
	}
}

bool GdbParseVarTypeTool::parseGVNameInfo(const QString &gvName, const QByteArray &data, int &type, VarNameInfo &varNameInfo)
{
	/*
	ptype myFun
	type = void (*)(void)
	(gdb)

	ptype gpp_int
	type = int **
	(gdb)

	ptype gpp_int1
	type = int **[12][23]
	(gdb)

	ptype g_b
	type = struct B {
		A m_aArray[12];
		int m_int;
		double m_double;
	}
	(gdb)

	type = struct A {
		int m_intArray[10];
		int m_intArrayArray[10][11];
		unsigned char m_uchar;
		char m_char;
		short unsigned int m_ushort;
		short int m_short;
		unsigned int m_uint;
		int m_int;
		float m_float[2][3][4][5];
		double m_double;
	} **[2][3]
	(gdb)

	ptype sss
	No symbol "sss" in current context.
	(gdb)

	ptype g_e1_1
	type = enum E1 {E1_1 = 2, E1_2 = 4, E1_3, E1_4, E1_5, E1_6, E1_7, 
	E1_8, E1_9, E1_10, E1_11, E1_12, E1_13, E1_14, E1_15, E1_16, E1_17, E1_18, E1_19, E1_20}
	(gdb)
	
	(gdb) ptype g_e1_4
	type = enum E1 {E1_1 = 2, E1_2 = 4, E1_3, E1_4, E1_5, E1_6, E1_7, E1_8, E1_9, 
	E1_10, E1_11, E1_12, E1_13, E1_14, E1_15, E1_16, E1_17, 
	E1_18, E1_19,	E1_20} **[4][5]
	(gdb)

	(gdb) ptype g_e2
	type = enum {E2_2 = 2, E2_2 = 4} **[4][5]
	(gdb)

	(gdb) ptype g_u1
		type = union U1 {
		int a;
		int b;
		float c;
		}
	(gdb)

	const int g_constint;	// const int
	const volatile int *g_cv1[12][23];  // const volatile int *g_cv[12][23];
	const volatile int g_cv2[12][23];	// const volatile int g_cv[12][23];
	const volatile int **g_cv3;	// const volatile int **
	const A g_a1;	// const struct A
	volatile A g_a2;	// volatile struct A
	const volatile A g_a3;	// const volatile struct A
	const double g_constdouble;
	volatile int g_volint;	// volatile int
	volatile double g_voldouble;
	const volatile int g_constvolint;	// const volatile int
	volatile const int g_volconstint;	// const volatile int
	static int g_staticint; // int
	const static int g_conststaticint; // const int
	volatile static int g_volstaticint; // volatile int

	*/
	// type: 0(全局变量), 1(函数)
	type = 0;
	varNameInfo.m_varName = gvName;
	QList<QString> splits = QString(data).split("\n", QString::SkipEmptyParts);
	
	// 去掉首尾空格
	{
		for (int i = 0; i < splits.size(); ++i)
		{
			splits[i] = splits[i].trimmed();
		}
	}
	// 去掉最后一行 (gdb)
	splits.removeLast();
		
	bool success = false;
	// No symbol
	if (splits.size() == 1)
	{
		QString line = splits[0];
		if (line.contains("No symbol"))
		{
			return success;
		}
	}

	QList<QString> validList;
	for (int i = 0; i < splits.size(); ++i)
	{
		QString firstLine = splits[i].trimmed();
		if (!firstLine.startsWith("type ="))
		{
			return false;
		}

		if (firstLine.contains("no debug info"))
		{
			return false;
		}
		firstLine = firstLine.remove("type =").trimmed();

		/*
			是否是函数
			是否有{
				结构体、union、enum
					指针
					数组维度
			指针
			数组维度				
		*/

		// 是否是函数
		if (firstLine.contains("(*)"))
		{
			type = 1;

			validList.append(firstLine);
			m_gvNameTypeDataMap.insert(gvName, validList.join("\n"));
			return true;
		}

		// 结构体、union、enum
		if (firstLine.contains("{"))
		{
			int leftBracketIndex = firstLine.indexOf("{");
			QString varType = firstLine.mid(0, leftBracketIndex).trimmed();	
			varNameInfo.m_varType = removeConstVolatile(varType); // 有可能只有一个struct,union,enum,后续需要处理
								
			/*
				构体指针
				结构体数组维度
			*/
			QString lastLine = splits[splits.size() - 1].trimmed();
			if (!lastLine.contains("}"))
			{
				return false;
			}
			int rightBracketIndex = lastLine.indexOf("}");
			QString lastLineRight = lastLine.mid(rightBracketIndex + 1).trimmed();

			// 指针维度
			varNameInfo.m_pointerDim = lastLineRight.count("*");
			lastLineRight = lastLineRight.remove("*").trimmed();

			// 数组维度
			int leftIndex = -1;
			int rightIndex = -1;
			while (true)
			{
				leftIndex = lastLineRight.indexOf("[", rightIndex + 1);
				if (leftIndex < 0)
				{
					break;
				}
				rightIndex = lastLineRight.indexOf("]", leftIndex + 1);
				if (rightIndex < 0)
				{
					return false;
				}

				QString numStr = lastLineRight.mid(leftIndex + 1, rightIndex - leftIndex - 1);
				bool ok;
				int num = numStr.toUInt(&ok);
				if (!ok)
				{
					return false;
				}
				varNameInfo.m_arraySizeList.append(num);
			}

			varNameInfo.m_arrayDim = varNameInfo.m_arraySizeList.size();
			varNameInfo.fromArraySizeList();

			// 更新m_gvNameTypeDataMap（去掉指针、数组、type、const、volatile、每一行首尾的空格）
			// enum
			if(varNameInfo.m_varType == "enum" || varNameInfo.m_varType.startsWith("enum "))
			{					
				/*
					将gdb output 转成
					enum x {
					x1,x2=2,x3,x4,x5
					}
				*/
				QString temp = splits.join("");
				temp.remove(" ");
				int leftBracketIndex = temp.indexOf("{");
				int rightBracketIndex = temp.indexOf("}");
				
				validList.append(QString("%1 {").arg(varNameInfo.m_varType));
				validList.append(temp.mid(leftBracketIndex + 1, rightBracketIndex - leftBracketIndex - 1));
				validList.append(QString("}"));
			}
			else
			{
				validList.append(QString("%1 {").arg(varNameInfo.m_varType));
				for (int validIndex = i + 1; validIndex < splits.size() - 1; ++validIndex)
				{
					validList.append(splits[validIndex]);
				}
				validList.append(QString("}"));
			}
		}
		// 其他
		else
		{
			// 指针
			varNameInfo.m_pointerDim = firstLine.count("*");
			firstLine = firstLine.remove("*").trimmed();

			// 数组维度
			if (firstLine.contains("["))
			{
				int leftIndex = -1;
				int rightIndex = firstLine.indexOf("[") - 1;
				while (true)
				{
					leftIndex = firstLine.indexOf("[", rightIndex + 1);
					if (leftIndex < 0)
					{
						break;
					}
					rightIndex = firstLine.indexOf("]", leftIndex + 1);
					if (rightIndex < 0)
					{
						return false;
					}

					QString numStr = firstLine.mid(leftIndex + 1, rightIndex - leftIndex - 1);
					bool ok;
					int num = numStr.toUInt(&ok);
					if (!ok)
					{
						return false;
					}
					varNameInfo.m_arraySizeList.append(num);
				}

				varNameInfo.m_arrayDim = varNameInfo.m_arraySizeList.size();
				varNameInfo.fromArraySizeList();

				leftIndex = firstLine.indexOf("[");
				firstLine = firstLine.mid(0, leftIndex).trimmed();
			}

			// 变量类型
			varNameInfo.m_varType = removeConstVolatile(firstLine);
				
			// 更新m_gvNameTypeDataMap（去掉指针、数组、type、const、volatile、每一行首尾的空格）
			{
				QString validStr = QString("%1").arg(varNameInfo.m_varType);
				validList.append(validStr);
			}
		}

		success = true;
			
		// 更新m_gvNameTypeDataMap
		m_gvNameTypeDataMap.insert(gvName, validList.join("\n"));
		m_gvNameTypeNameMap.insert(gvName, varNameInfo.m_varType);
		break;
	}
	
	return success;
}

void GdbParseVarTypeTool::dealVarType(const QString &varType, const QByteArray &data)
{
	/*
		处理类型

			ptype uint32
		type = unsigned int
		(gdb)

		ptype A
		type = struct A {
			int m_intArray[10];
			int m_intArrayArray[10][11];
			unsigned char m_uchar;
			char m_char;
			short unsigned int m_ushort;
			short int m_short;
			unsigned int m_uint;
			int m_int;
			float m_float[2][3][4][5];
			double m_double;
		}

		ptype struct D
		type = struct D {
			int m_i1[1][2];
			int **m_ii1;
			C **m_c[3][4];
			UINT32 m_1 : 1;
			UINT32 m_2 : 30;
			int m_i2;
			UINT32 m_3 : 1;
			UINT32 m_4 : 5;
			double m_double;
			UINT32 m_5 : 30;
		}
		(gdb)

		ptype struct E
		type = struct E {
			<no data fields>
		}
		(gdb)

		(gdb) ptype enum E1
		type = enum E1 {E1_1 = 2, E1_2 = 4, E1_3, E1_4, E1_5, E1_6, E1_7, E1_8, E1_9, E1_10, E1_11, E1_12, E1_13, E1_14, E1_15, E1_16, E1_17, E1_18, E1_19, E1_20}
		(gdb)

		(gdb) ptype union U1
		type = union U1 {
			int a;
			int b;
			float c;
		}
		(gdb)

	*/

	//if (data.isEmpty())
	//{
	//	return;
	//}

	//QString log;
	//bool ok;

	//QList<QString> tempList = QString(data).split("\n", QString::SkipEmptyParts);
	//// 去掉首尾空格
	//{
	//	for (int i = 0; i < tempList.size(); ++i)
	//	{
	//		tempList[i] = tempList[i].trimmed();
	//	}
	//}	
	//// 去掉最后一行 (gdb)
	//tempList.removeLast();

	//// 找到"type = "开头的行，去掉之前的行
	//{
	//	int index = -1;
	//	for (int i = 0; i < tempList.size(); ++i)
	//	{
	//		if (tempList[i].startsWith("type = "))
	//		{
	//			index = i;
	//			break;
	//		}
	//	}

	//	for (int i = 0; i < index; ++i)
	//	{
	//		tempList.removeAt(0);
	//	}

	//	// 没有 "type = "
	//	if (index < 0)
	//	{
	//		log = QString("Parse var type error. Data: %1").arg(QString(data));
	//		Log::warn(log);

	//		m_errorVarTypeSet.insert(varType);
	//		return;
	//	}
	//}
	//
	//QString typeLine = tempList[0];

	//// 结构体、union
	//if (typeLine.endsWith("{"))
	//{
	//	QString oriVarType;
	//	// 获取原始类型
	//	{
	//		QList<QString> typeSplit = typeLine.split("=", QString::SkipEmptyParts);
	//		if (typeSplit.size() != 2)
	//		{
	//			log = QString("Parse var type error. data: %1").arg(QString(data));
	//			Log::warn(log);

	//			m_errorVarTypeSet.insert(varType);
	//			return;
	//		}
	//		QString temp = typeSplit[1];
	//		temp.remove("{");
	//		oriVarType = temp.trimmed();
	//	}

	//	// 原始类型是否已经存在
	//	if(varType != oriVarType)
	//	{
	//		if (m_validTypeNameTypeInfoMap.contains(oriVarType))
	//		{
	//			VarTypeInfo oriTypeInfo = m_validTypeNameTypeInfoMap[oriVarType];
	//			oriTypeInfo.m_childList.clear();

	//			// 构建类型（flag=1(typedef)）
	//			VarTypeInfo typeInfo;
	//			typeInfo.m_typeName = varType;
	//			typeInfo.m_flag = 1;
	//			typeInfo.m_childList.append(oriTypeInfo);
	//			m_validTypeNameTypeInfoMap.insert(varType, typeInfo);
	//			
	//			return;
	//		}

	//		if (m_errorVarTypeSet.contains(oriVarType))
	//		{
	//			log = QString("Parse var type error. data: %1").arg(QString(data));
	//			Log::warn(log);

	//			m_errorVarTypeSet.insert(varType);
	//			return;
	//		}
	//	}

	//	VarTypeInfo oriTypeInfo;
	//	oriTypeInfo.m_typeName = oriVarType;
	//	if (oriVarType.startsWith("struct "))
	//	{
	//		oriTypeInfo.m_flag = 3;
	//	}
	//	else // union
	//	{
	//		oriTypeInfo.m_flag = 6;
	//	}		

	//	bool hasUnknownField = false;
	//	// 遍历所有的字段域
	//	int nextStartBitField = 0;
	//	for (int i = 1; i < tempList.size(); ++i)
	//	{
	//		QString line = tempList[i];
	//		if (line.contains("}"))
	//		{
	//			break;
	//		}

	//		// 解析struct 字段域
	//		// <no data fields>
	//		if (line.contains("<no data fields>"))
	//		{
	//			break;
	//		}
	//		VarTypeInfo typeInfo;
	//		ok = parseVarTypeInfoWithStructUnionLine(line, nextStartBitField, typeInfo);
	//		if (!ok)
	//		{
	//			log = QString("Parse var type error. Data: %1").arg(QString(data));
	//			Log::warn(log);

	//			m_errorVarTypeSet.insert(varType);
	//			return;
	//		}
	//		// 字段类型存在
	//		if (m_validTypeNameTypeInfoMap.contains(typeInfo.m_typeName))
	//		{
	//			VarTypeInfo oriTypeInfo = m_validTypeNameTypeInfoMap[typeInfo.m_typeName];
	//			typeInfo.m_flag = oriTypeInfo.m_flag;

	//			// 函数
	//			if (typeInfo.m_flag == 4)
	//			{
	//				typeInfo.m_isFun = 1;
	//				typeInfo.m_funPrototype = oriTypeInfo.m_funPrototype;
	//			}
	//		}
	//		// 字段类型不存在，但是是指针，并且与原始类型一致
	//		else if (typeInfo.m_pointerDim > 0 && typeInfo.m_typeName == oriVarType)
	//		{
	//			typeInfo.m_flag = oriTypeInfo.m_flag;
	//		}
	//		// 其他类型
	//		else
	//		{
	//			m_needDealVarTypeList.prepend(typeInfo.m_typeName);
	//			hasUnknownField = true;
	//			break;
	//		}
	//		
	//		// 更新nextStartBitField
	//		if (typeInfo.m_isBitField)
	//		{
	//			nextStartBitField = typeInfo.m_startBitField + typeInfo.m_bitFieldSize;
	//		}
	//		else
	//		{
	//			nextStartBitField = 0;
	//		}
	//					
	//		oriTypeInfo.m_childList.append(typeInfo);
	//	}

	//	// 有不知道的字段域类型
	//	if (hasUnknownField)
	//	{
	//		return;
	//	}

	//	// 插入原始类型
	//	m_validTypeNameTypeInfoMap.insert(oriTypeInfo.m_typeName, oriTypeInfo);
	//	
	//	// 如果类型与原始类型不一致，创建flag=1的类型
	//	if(varType != oriVarType)
	//	{
	//		VarTypeInfo oriTypeInfo = m_validTypeNameTypeInfoMap[oriVarType];
	//		oriTypeInfo.m_childList.clear();

	//		// 构建类型（flag=1(typedef)）
	//		VarTypeInfo typeInfo;
	//		typeInfo.m_typeName = varType;
	//		typeInfo.m_flag = 1;
	//		typeInfo.m_childList.append(oriTypeInfo);
	//		m_validTypeNameTypeInfoMap.insert(varType, typeInfo);

	//		return;
	//	}
	//}
	//// enum
	//else if (typeLine.contains("{"))
	//{
	//	QString oriVarType;
	//	// 获取原始类型
	//	{
	//		QList<QString> typeSplit = typeLine.split("=", QString::SkipEmptyParts);
	//		if (typeSplit.size() != 2)
	//		{
	//			log = QString("Parse var type error. data: %1").arg(QString(data));
	//			Log::warn(log);

	//			m_errorVarTypeSet.insert(varType);
	//			return;
	//		}
	//		QString temp = typeSplit[1];
	//		temp.remove("{");
	//		oriVarType = temp.trimmed();
	//	}

	//	// 原始类型是否已经存在
	//	if (varType != oriVarType)
	//	{
	//		if (m_validTypeNameTypeInfoMap.contains(oriVarType))
	//		{
	//			VarTypeInfo oriTypeInfo = m_validTypeNameTypeInfoMap[oriVarType];
	//			oriTypeInfo.m_childList.clear();

	//			// 构建类型（flag=1(typedef)）
	//			VarTypeInfo typeInfo;
	//			typeInfo.m_typeName = varType;
	//			typeInfo.m_flag = 1;
	//			typeInfo.m_childList.append(oriTypeInfo);
	//			m_validTypeNameTypeInfoMap.insert(varType, typeInfo);

	//			return;
	//		}

	//		if (m_errorVarTypeSet.contains(oriVarType))
	//		{
	//			log = QString("Parse var type error. data: %1").arg(QString(data));
	//			Log::warn(log);

	//			m_errorVarTypeSet.insert(varType);
	//			return;
	//		}
	//	}

	//	VarTypeInfo oriTypeInfo;
	//	oriTypeInfo.m_typeName = oriVarType;
	//	oriTypeInfo.m_flag = 3;

	//	bool hasUnknownField = false;
	//	// 遍历所有的字段域
	//	int nextStartBitField = 0;
	//	for (int i = 1; i < tempList.size(); ++i)
	//	{
	//		QString line = tempList[i];
	//		if (line.contains("}"))
	//		{
	//			break;
	//		}

	//		// 解析struct 字段域
	//		// <no data fields>
	//		if (line.contains("<no data fields>"))
	//		{
	//			break;
	//		}
	//		VarTypeInfo typeInfo;
	//		ok = parseVarTypeInfoWithStructLine(line, nextStartBitField, typeInfo);
	//		if (!ok)
	//		{
	//			log = QString("Parse var type error. Data: %1").arg(QString(data));
	//			Log::warn(log);

	//			m_errorVarTypeSet.insert(varType);
	//			return;
	//		}
	//		// 更新nextStartBitField
	//		if (typeInfo.m_isBitField)
	//		{
	//			nextStartBitField = typeInfo.m_startBitField + typeInfo.m_bitFieldSize;
	//		}
	//		else
	//		{
	//			nextStartBitField = 0;
	//		}

	//		QString fieldTypeName = typeInfo.m_typeName;
	//		if (!m_validTypeNameTypeInfoMap.contains(fieldTypeName))
	//		{
	//			// 需要处理 结构体中带的指针
	//			/*
	//			type = struct G {
	//			double m_double;
	//			struct G *mp_g1;
	//			int m_int;
	//			}
	//			*/

	//			if (fieldTypeName.startsWith("struct ") && typeInfo.m_pointerDim)
	//			{

	//			}
	//			else
	//			{
	//				m_needDealVarTypeList.prepend(fieldTypeName);

	//				hasUnknownField = true;
	//			}
	//		}
	//		oriTypeInfo.m_childList.append(typeInfo);
	//	}

	//	// 有不知道的字段域类型
	//	if (hasUnknownField)
	//	{
	//		return;
	//	}

	//	// 插入原始类型
	//	m_validTypeNameTypeInfoMap.insert(oriTypeInfo.m_typeName, oriTypeInfo);

	//	// 如果类型与原始类型不一致，创建flag=1的类型
	//	if (varType != oriVarType)
	//	{
	//		VarTypeInfo oriTypeInfo = m_validTypeNameTypeInfoMap[oriVarType];
	//		oriTypeInfo.m_childList.clear();

	//		// 构建类型（flag=1(typedef)）
	//		VarTypeInfo typeInfo;
	//		typeInfo.m_typeName = varType;
	//		typeInfo.m_flag = 1;
	//		typeInfo.m_childList.append(oriTypeInfo);
	//		m_validTypeNameTypeInfoMap.insert(varType, typeInfo);

	//		return;
	//	}
	//}
	//// 其他：原始类型，函数
	//else
	//{
	//	if (tempList.size() != 1)
	//	{
	//		log = QString("Parse var type error. data: %1").arg(QString(data));
	//		Log::warn(log);

	//		m_errorVarTypeSet.insert(varType);
	//		return;
	//	}
	//	QList<QString> equalSplit = typeLine.split("=", QString::SkipEmptyParts);
	//	if (equalSplit.size() != 2)
	//	{
	//		log = QString("Parse var type error. Data: %1").arg(QString(data));
	//		Log::warn(log);

	//		m_errorVarTypeSet.insert(varType);
	//		return;
	//	}

	//	QString oriVarType = equalSplit[1].trimmed();
	//	// 原始类型
	//	if (isPrimitiveType(oriVarType))
	//	{
	//		if (!m_validTypeNameTypeInfoMap.contains(oriVarType))
	//		{
	//			VarTypeInfo varTypeInfo;
	//			varTypeInfo.m_typeName = oriVarType;
	//			varTypeInfo.m_flag = 0;
	//			m_validTypeNameTypeInfoMap.insert(oriVarType, varTypeInfo);
	//		}
	//		// 获取原始类型
	//		VarTypeInfo oriTypeInfo = m_validTypeNameTypeInfoMap[oriVarType];
	//		oriTypeInfo.m_childList.clear();

	//		// 构建类型（flag=1(typedef)）
	//		VarTypeInfo typeInfo;
	//		typeInfo.m_typeName = varType;
	//		typeInfo.m_flag = 1;
	//		typeInfo.m_childList.append(oriTypeInfo);
	//		m_validTypeNameTypeInfoMap.insert(varType, typeInfo);
	//	}
	//	// 非原始类型
	//	else
	//	{
	//		// 函数
	//		if (oriVarType.contains("(*)"))
	//		{
	//			VarTypeInfo typeInfo;
	//			typeInfo.m_typeName = varType;
	//			typeInfo.m_flag = 4;	// 函数
	//			typeInfo.m_isFun = 1;	// 是否是函数
	//			typeInfo.m_funPrototype = oriVarType;	// 函数原型
	//			m_validTypeNameTypeInfoMap.insert(varType, typeInfo);
	//		}
	//		// 非函数
	//		else
	//		{
	//			// 错误类型
	//			if (m_errorVarTypeSet.contains(oriVarType))
	//			{
	//				log = QString("Parse var type error. Type(%1) cannot parse. Data: %2").arg(oriVarType).arg(QString(data));
	//				Log::warn(log);

	//				m_errorVarTypeSet.insert(varType);
	//				return;
	//			}

	//			// 是否已经包含
	//			if (m_validTypeNameTypeInfoMap.contains(oriVarType))
	//			{
	//				VarTypeInfo oriTypeInfo = m_validTypeNameTypeInfoMap[oriVarType];
	//				oriTypeInfo.m_childList.clear();

	//				// 构建类型（flag=1(typedef)）
	//				VarTypeInfo typeInfo;
	//				typeInfo.m_typeName = varType;
	//				typeInfo.m_flag = 1;
	//				typeInfo.m_childList.append(oriTypeInfo);
	//				m_validTypeNameTypeInfoMap.insert(varType, typeInfo);

	//				return;
	//			}

	//			// 不能识别的类型，添加到m_needDealVarTypeList头，下次获取此类型
	//			m_needDealVarTypeList.prepend(oriVarType);
	//		}			
	//	}
	//}
}

bool GdbParseVarTypeTool::parseVarTypeInfoWithStructUnionLine(const QString &line, const int nextStartBitField, VarTypeInfo &typeInfo)
{
	/*
		C **m_c[3][4];
		int m_intArray[10];
		int m_intArrayArray[10][11];
		UINT32 m_1 : 1;
		UINT32 m_2 : 30;
		MyFun m_fun2;
		MyFun m_fun1[23];
		struct D *mp_d;
	*/

	/*
		是否是Bit域
		类型
		指针
		数组
	*/

	QString structLine = line;
	bool ok;

	// 去掉分号
	if (!line.endsWith(";"))
	{
		return false;
	}
	structLine.remove(";");
	structLine = structLine.trimmed();

	// 是否是Bit域
	if (structLine.contains(":"))
	{
		QList<QString> colonSplit = structLine.split(":", QString::SkipEmptyParts);
		if (colonSplit.size() != 2)
		{
			return false;
		}
		QString bitLenStr = colonSplit[1].trimmed();
		int bitLen = bitLenStr.toUInt(&ok);
		if (!ok)
		{
			return false;
		}

		QList<QString> spaceSplit = colonSplit[0].split(" ", QString::SkipEmptyParts);
		if (spaceSplit.size() < 2)
		{
			return false;
		}

		QString varName = spaceSplit.last();
		spaceSplit.removeLast();

		// 类型名称
		typeInfo.m_typeName = spaceSplit.join(" ");

		// 结构体变量名称
		typeInfo.m_varName = varName;

		// 默认原始类型
		typeInfo.m_flag = 0;
		if (m_validTypeNameTypeInfoMap.contains(typeInfo.m_typeName))
		{
			VarTypeInfo oriTypeInfo = m_validTypeNameTypeInfoMap[typeInfo.m_typeName];
			typeInfo.m_flag = oriTypeInfo.m_flag;
		}

		// bitField 
		typeInfo.m_isBitField = 1;
		typeInfo.m_startBitField = nextStartBitField;
		typeInfo.m_bitFieldSize = bitLen;
		if (nextStartBitField + bitLen > 32)
		{
			typeInfo.m_startBitField = 0;
		}

		return true;
	}

	// 不是bit域
	// 指针维度
	typeInfo.m_pointerDim = structLine.count("*");
	structLine = structLine.remove("*").trimmed();

	// 数组维度
	typeInfo.m_arrayDim = structLine.count("[");
	{
		int leftIndex = -1;
		int rightIndex = -1;
		while (true)
		{
			leftIndex = structLine.indexOf("[", rightIndex + 1);
			if (leftIndex < 0)
			{
				break;
			}
			rightIndex = structLine.indexOf("]", leftIndex + 1);
			if (rightIndex < 0)
			{
				return false;
			}

			QString numStr = structLine.mid(leftIndex + 1, rightIndex - leftIndex - 1);
			int num = numStr.toUInt(&ok);
			if (!ok)
			{
				return false;
			}
			typeInfo.m_arraySizeList.append(num);
		}

		typeInfo.fromArraySizeList();

		leftIndex = structLine.indexOf("[");
		structLine = structLine.mid(0, leftIndex);
	}
	
	// 变量名称
	QList<QString> spaceSplit = structLine.split(" ", QString::SkipEmptyParts);
	if (spaceSplit.size() < 2)
	{
		return false;
	}
	QString varName = spaceSplit.last();
	typeInfo.m_varName = varName;
	spaceSplit.removeLast();

	// 类型名称（函数、其他类型）
	// 类型名称
	typeInfo.m_typeName = spaceSplit.join(" ");

	// 默认原始类型
	typeInfo.m_flag = 0;
		
	return true;
}

QString GdbParseVarTypeTool::removeConstVolatile(const QString type)
{
	QList<QString> splits = type.split(" ", QString::SkipEmptyParts);
	splits.removeAll("const");
	splits.removeAll("volatile");
	return splits.join(" ");
}
