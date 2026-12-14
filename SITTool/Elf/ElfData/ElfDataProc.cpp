#include "ElfDataProc.h"

ElfDataProc::ElfDataProc(QObject *parent /*= nullptr*/)
{
	
}

ElfDataProc::~ElfDataProc()
{	
}

void ElfDataProc::updateGVNameAndHashs()
{
	m_gvNameList.clear();
	m_gvNameVarInfoHash.clear();
	m_typeNameTypeInfoHash.clear();
	
	for (int i = 0; i < m_elfFileInfo.m_gvInfo.m_gvNameInfoList.size(); ++i)
	{
		const VarNameInfo &nameInfo = m_elfFileInfo.m_gvInfo.m_gvNameInfoList[i];
		m_gvNameList.append(nameInfo.m_varName);
		m_gvNameVarInfoHash.insert(nameInfo.m_varName, nameInfo);		
	}
	qSort(m_gvNameList.begin(), m_gvNameList.end());

	for (int i = 0; i < m_elfFileInfo.m_gvInfo.m_varTypeInfoList.size(); ++i)
	{
		const VarTypeInfo &typeInfo = m_elfFileInfo.m_gvInfo.m_varTypeInfoList[i];
		m_typeNameTypeInfoHash.insert(typeInfo.m_typeName, typeInfo);
	}
}

bool ElfDataProc::isStructWithMode(int mode)
{
	if (mode & 0x01)
	{
		return true;
	}
	return false;
}

bool ElfDataProc::isArrayWithMode(int mode)
{
	if ((mode >> 1 ) & 0x01)
	{
		return true;
	}
	return false;
}

bool ElfDataProc::isPointerWithMode(int mode)
{
	if ((mode >> 2) & 0x01)
	{
		return true;
	}
	return false;
}

void ElfDataProc::updateEditVarTreeModel()
{
	if (!mp_varNameTreeModel)
	{
		mp_varNameTreeModel = new QStandardItemModel();
	}
	mp_varNameTreeModel->clear();

	m_gvShowNameList.clear();
	m_gvNameTreeIndexMap.clear();
	m_gvNameModeMap.clear();

	// 初始化列数、标题头
	mp_varNameTreeModel->setColumnCount(2);
	QList<QString> headerList;
	headerList
		<< QString::fromLocal8Bit("名称")
		<< QString::fromLocal8Bit("类型")
		;
	mp_varNameTreeModel->setHorizontalHeaderLabels(headerList);

	// 初始化数据
	for (int i = 0; i < m_gvNameList.size(); ++i)
	{
		const QString &gvName = m_gvNameList[i];
		const VarNameInfo &varNameInfo = m_gvNameVarInfoHash[gvName];

		QString oriTypeName = getOriTypeName(varNameInfo.m_varType);
		const VarTypeInfo &oriTypeInfo = m_typeNameTypeInfoHash[oriTypeName];

		QString showGVName = gvName;
		if (varNameInfo.m_arrayDim)
		{
			for (int arrayIndex = 0; arrayIndex < varNameInfo.m_arraySizeList.size(); ++arrayIndex)
			{
				showGVName.append(QString("[%1]").arg(varNameInfo.m_arraySizeList[arrayIndex]));
			}
		}
		if (varNameInfo.m_pointerDim)
		{
			for (int pointerIndex = 0; pointerIndex < varNameInfo.m_pointerDim; ++pointerIndex)
			{
				showGVName.prepend("*");
			}
		}

		QStandardItem *gvNameItem = new QStandardItem(showGVName);
		QStandardItem *typeItem = new QStandardItem(oriTypeName);
		QList<QStandardItem *> rowItems;
		rowItems << gvNameItem << typeItem;
		mp_varNameTreeModel->appendRow(rowItems);

		m_gvNameTreeIndexMap.insert(gvName, i);
		m_gvShowNameList.append(showGVName);

		// Mode
		/* key: 全局变量名称; value: 全局变量对应的模式
			第0位：0（非结构体），1（结构体）
			第1位：0（非数组），1（数组）
			第2位：0（非指针），1（指针）
		*/
		bool isStruct = false;
		isVarNameStruct(gvName, isStruct);
		bool isArray = false;
		isVarNameArray(gvName, isArray);
		bool isPointer = false;
		//isVarNamePointer(gvName, isPointer);
		isGVNamePointer(gvName, isPointer);

		int mode = 0;
		if (isStruct)
		{
			mode = mode | 0x1;
		}
		if (isArray)
		{
			mode = mode | 0x2;
		}
		if (isPointer)
		{
			mode = mode | 0x4;
		}

		m_gvNameModeMap.insert(gvName, mode);

		if (oriTypeInfo.isStruct() && !isPointer)
		{
			initEditVarTreeModelItem(gvNameItem, oriTypeInfo);
		}
	}
}

void ElfDataProc::initEditVarTreeModelItem(QStandardItem *parentItem, const VarTypeInfo &typeInfo)
{
	if (!typeInfo.isStruct())
	{
		return;
	}
	for (int fieldIndex = 0; fieldIndex < typeInfo.m_childList.size(); ++fieldIndex)
	{
		const VarTypeInfo &childTypeInfo = typeInfo.m_childList[fieldIndex];
		QString oriTypeName = getOriTypeName(childTypeInfo.m_typeName);
		const VarTypeInfo &oriTypeInfo = m_typeNameTypeInfoHash[oriTypeName];

		QString showVarName = childTypeInfo.m_varName;
		if (childTypeInfo.m_arrayDim)
		{
			for (int arrayIndex = 0; arrayIndex < childTypeInfo.m_arraySizeList.size(); ++arrayIndex)
			{
				showVarName.append(QString("[%1]").arg(childTypeInfo.m_arraySizeList[arrayIndex]));
			}
		}
		int pointerDim = childTypeInfo.m_pointerDim;
		if (pointerDim)
		{
			for (int pointerIndex = 0; pointerIndex < childTypeInfo.m_pointerDim; ++pointerIndex)
			{
				showVarName.prepend("*");
			}
		}

		QStandardItem *childVarNameItem = new QStandardItem(showVarName);
		QStandardItem *childTypeNameItem = new QStandardItem(oriTypeName);
		QList<QStandardItem *> rowItems;
		rowItems << childVarNameItem << childTypeNameItem;
		parentItem->appendRow(rowItems);

		if (oriTypeInfo.isStruct() && pointerDim == 0)
		{
			initEditVarTreeModelItem(childVarNameItem, oriTypeInfo);
		}
	}
}

void ElfDataProc::resetEditVarTreeModelItem(QStandardItem *parentItem, const VarTypeInfo &typeInfo)
{
	if (!typeInfo.isStruct())
	{
		return;
	}
	for (int fieldIndex = 0; fieldIndex < typeInfo.m_childList.size(); ++fieldIndex)
	{
		const VarTypeInfo &childTypeInfo = typeInfo.m_childList[fieldIndex];
		QString oriTypeName = getOriTypeName(childTypeInfo.m_typeName);
		const VarTypeInfo &oriTypeInfo = m_typeNameTypeInfoHash[oriTypeName];

		QString showVarName = childTypeInfo.m_varName;
		if (childTypeInfo.m_arrayDim)
		{
			for (int arrayIndex = 0; arrayIndex < childTypeInfo.m_arraySizeList.size(); ++arrayIndex)
			{
				showVarName.append(QString("[%1]").arg(childTypeInfo.m_arraySizeList[arrayIndex]));
			}
		}
		if (childTypeInfo.m_pointerDim)
		{
			for (int pointerIndex = 0; pointerIndex < childTypeInfo.m_pointerDim; ++pointerIndex)
			{
				showVarName.prepend("*");
			}
		}

		QStandardItem *childVarNameItem = parentItem->child(fieldIndex);
		childVarNameItem->setText(showVarName);

		if (oriTypeInfo.isStruct())
		{
			resetEditVarTreeModelItem(childVarNameItem, oriTypeInfo);
		}
	}
}

QString ElfDataProc::getOriTypeName(const QString &typeName)
{
	/*
		递归遍历typedef
	*/

	QString result = typeName;
	if (!m_typeNameTypeInfoHash.contains(result))
	{
		return result;
	}
	
	// 只用遍历一次（类型决定的）
	//while (true)
	{
		const VarTypeInfo &typeInfo = m_typeNameTypeInfoHash[result];
		if (typeInfo.m_flag == 1)	// typedef
		{
			result = typeInfo.m_childList[0].m_typeName;
		}
	}

	return result;
}

QList<QString> ElfDataProc::getFieldNameListForStruct(const QString &typeName)
{
	/*
		获取原始类型
		遍历子类型
	*/
	QList<QString> result;
	QString oriTypeName = getOriTypeName(typeName);
	const VarTypeInfo &typeInfo = m_typeNameTypeInfoHash[oriTypeName];	
	for (int i = 0; i < typeInfo.m_childList.size(); ++i)
	{
		result.append(typeInfo.m_childList[i].m_varName);
	}
	return result;
}

QList<VarTypeInfo> ElfDataProc::getFieldInfoListForStruct(const QString &typeName)
{
	/*
		获取原始类型
		遍历子类型
	*/
	QList<VarTypeInfo> result;
	QString oriTypeName = getOriTypeName(typeName);
	const VarTypeInfo &typeInfo = m_typeNameTypeInfoHash[oriTypeName];
	for (int i = 0; i < typeInfo.m_childList.size(); ++i)
	{
		result.append(typeInfo.m_childList[i]);
	}
	return result;
}

QString ElfDataProc::getNoneSpaceVarName(const QString &varName)
{
	return varNameRemoveSpace(varName);
}

QString ElfDataProc::getNoneCastVarName(const QString &varName)
{
	return varNameRemoveCastType(getNoneSpaceVarName(varName));
}

QString ElfDataProc::getNoneArrayInfoVarName(const QString &varName)
{
	return varNameRemoveArrayInfo(getNoneCastVarName(varName));
}

bool ElfDataProc::isVarNameStruct(const QString &varName, bool &isStruct)
{
	/*
		判断变量名称，是否是结构体
	*/
	
	QString noneSpaceVarName = varNameRemoveSpace(varName);
	QString noneCastVarName = varNameRemoveCastType(noneSpaceVarName);
	QString noneArrayInfoVarName = varNameRemoveArrayInfo(noneCastVarName);

	QString typeName;
	bool ok = getTypeNameWithNoneArrayInfoVarName(noneArrayInfoVarName, typeName);
	if (!ok)
	{
		return false;
	}

	QString oriTypeName = getOriTypeName(typeName);
	if (!m_typeNameTypeInfoHash.contains(oriTypeName))
	{
		return false;
	}

	const VarTypeInfo &typeInfo = m_typeNameTypeInfoHash[oriTypeName];
	isStruct = typeInfo.isStruct();

	return true;
}

bool ElfDataProc::isVarNameArray(const QString &varName, bool &isArray)
{
	/*
		判断变量名称，是否是数组
	*/

	QString noneSpaceVarName = varNameRemoveSpace(varName);
	QString noneCastVarName = varNameRemoveCastType(noneSpaceVarName);
	QString noneArrayInfoVarName = varNameRemoveArrayInfo(noneCastVarName);

	int arrayDim;
	QList<int> arraySizeList;
	bool ok = getArraySizeListWithNoneArrayInfoVarName(noneArrayInfoVarName, arrayDim, arraySizeList);
	if (!ok)
	{
		return false;
	}

	isArray = arrayDim > 0;
	return true;
}

bool ElfDataProc::isVarNamePointer(const QString &varName, bool &isPointer)
{
	/*
		判断变量名称，是否是指针
	*/
	
	QString noneSpaceVarName = varNameRemoveSpace(varName);
	QString noneCastVarName = varNameRemoveCastType(noneSpaceVarName);
	QString noneArrayInfoVarName = varNameRemoveArrayInfo(noneCastVarName);

	QString typeName;
	bool ok = getTypeNameWithNoneArrayInfoVarName(noneArrayInfoVarName, typeName);
	if (!ok)
	{
		return false;
	}

	QString oriTypeName = getOriTypeName(typeName);
	if (!m_typeNameTypeInfoHash.contains(oriTypeName))
	{
		return false;
	}

	const VarTypeInfo &typeInfo = m_typeNameTypeInfoHash[oriTypeName];
	isPointer = typeInfo.m_pointerDim > 0;

	return true;
}

bool ElfDataProc::isGVNamePointer(const QString &gvName, bool &isPointer)
{
	isPointer = false;
	if (!m_gvNameVarInfoHash.contains(gvName))
	{
		return false;
	}
	const VarNameInfo &varInfo = m_gvNameVarInfoHash[gvName];
	isPointer = varInfo.m_pointerDim;
	return true;
}

bool ElfDataProc::getTypeWithVarName(const QString &varName, VarTypeInfo &typeInfo)
{
	/*
	xxx.yyy.zzz
		按照逗号分割barName
		去除 [
		依次查找
	*/

	QList<QString> splits = varName.split(".");
	for (int i = 0; i < splits.size(); ++i) // 去掉 [
	{
		QString &s = splits[i];
		int index = s.indexOf("[");
		if (index >= 0)
		{
			s = s.mid(0, index);
		}
	}

	// 依次查找
	VarTypeInfo tmpTypeInfo;
	QString parentTypeName;
	bool ok;
	for (int i = 0; i < splits.size(); ++i)
	{
		ok = getTypeWithVarName(splits[i], parentTypeName, tmpTypeInfo);
		if (!ok)
		{
			return false;
		}
		parentTypeName = tmpTypeInfo.m_typeName;
	}

	typeInfo = tmpTypeInfo;
	return true;
}

bool ElfDataProc::getTypeWithVarName(const QString &varName, const QString &parentTypeName, VarTypeInfo &typeInfo)
{
	/*
		input:
			varName: 变量名称
			parentTypeName：如果varName是结构体内的变量名称，则parentTypeName为结构体类型（struct xxx），否则parentTypeName为空
		output:
			typeInfo:输出的类型信息
		return：
			true：找到
			false：未找到
	*/

	// 是否是struct
	if (parentTypeName.isEmpty()) // 不是struct
	{
		if (!m_gvNameVarInfoHash.contains(varName))
		{
			return false;
		}
		const VarNameInfo &nameInfo = m_gvNameVarInfoHash[varName];
		if (!m_typeNameTypeInfoHash.contains(nameInfo.m_varType))
		{
			return false;
		}
		typeInfo = m_typeNameTypeInfoHash[nameInfo.m_varType];
	}
	else // 是struct
	{
		return getTypeWithStructVarName(varName, parentTypeName, typeInfo);
	}
	return true;
}

bool ElfDataProc::getTypeWithStructVarName(const QString &varName, const QString &structTypeName, VarTypeInfo &typeInfo)
{
	QString oriStructTypeName = getOriTypeName(structTypeName);
	if (!m_typeNameTypeInfoHash.contains(oriStructTypeName))
	{
		return false;
	}
	const VarTypeInfo &structTypeInfo = m_typeNameTypeInfoHash[oriStructTypeName];
	if (structTypeInfo.m_flag != 3) // 不是3（struct）
	{
		return false;
	}
	bool result = false;
	for (int i = 0; i < structTypeInfo.m_childList.size(); ++i)
	{
		const VarTypeInfo &childTypeInfo = structTypeInfo.m_childList[i];
		if (childTypeInfo.m_varName == varName)
		{
			typeInfo = childTypeInfo;
			result = true;
		}
	}
	return result;
}

bool ElfDataProc::getTypeNameWithNoneArrayInfoVarName(const QString &noneArrayInfoVarName, QString &typeName)
{
	QString temp = noneArrayInfoVarName;

	if (temp.isEmpty())
	{
		return false;
	}
	if (temp.startsWith("."))
	{
		return false;
	}
	if (temp.endsWith("."))
	{
		return false;
	}

	QList<QString> splits = temp.split(".", QString::SkipEmptyParts);

	QString gvName = splits[0];
	if (!m_gvNameVarInfoHash.contains(gvName))
	{
		return false;
	}
	const VarNameInfo &gvNameInfo = m_gvNameVarInfoHash[gvName];
	if (!m_typeNameTypeInfoHash.contains(gvNameInfo.m_varType))
	{
		return false;
	}

	VarTypeInfo gvTypeInfo = m_typeNameTypeInfoHash[gvNameInfo.m_varType];
	QString gvOriTypeName = getOriTypeName(gvTypeInfo.m_typeName);

	// 是全局变量名称
	if (splits.size() == 1)
	{
		typeName = gvNameInfo.m_varType;
		return true;
	}

	// 非全局变量，是结构体
	QString curOriTypeName = gvOriTypeName;
	for (int i = 1; i < splits.size(); ++i)
	{
		QString fieldName = splits[i];

		const VarTypeInfo &typeInfo = m_typeNameTypeInfoHash[curOriTypeName];
		if (!typeInfo.isStruct())
		{
			return false;
		}

		bool find = false;
		for (int childIndex = 0; childIndex < typeInfo.m_childList.size(); ++childIndex)
		{
			if (fieldName == typeInfo.m_childList[childIndex].m_varName)
			{
				find = true;
				typeName = typeInfo.m_childList[childIndex].m_typeName;
				curOriTypeName = getOriTypeName(typeName);
				break;
			}
		}
		if (!find) // 没有找到
		{
			return false;
		}

		// 获取当前类型，并判断是否是struct
		if (!m_typeNameTypeInfoHash.contains(curOriTypeName))
		{
			return false;
		}
	}

	return true;
}

bool ElfDataProc::getTypeNameWithVarName(const QString &varName, QString &typeName)
{
	QString noneSpaceVarName = varNameRemoveSpace(varName);
	QString noneCastVarName = varNameRemoveCastType(noneSpaceVarName);
	QString noneArrayInfoVarName = varNameRemoveArrayInfo(noneCastVarName);
	return getTypeNameWithNoneArrayInfoVarName(noneArrayInfoVarName, typeName);
}

bool ElfDataProc::getArraySizeListWithNoneArrayInfoVarName(const QString &noneArrayInfoVarName, int &arrayDim, QList<int> &m_arraySizeList)
{
	bool result;
	QString temp = noneArrayInfoVarName;

	// 全局变量
	if (!noneArrayInfoVarName.contains("."))
	{
		QString gvName = noneArrayInfoVarName;
		if (!m_gvNameVarInfoHash.contains(gvName))
		{
			return false;
		}
		const VarNameInfo &gvNameInfo = m_gvNameVarInfoHash[gvName];
		if (!m_typeNameTypeInfoHash.contains(gvNameInfo.m_varType))
		{
			return false;
		}

		arrayDim = gvNameInfo.m_arrayDim;
		m_arraySizeList = gvNameInfo.m_arraySizeList;

		return true;
	}

	// 非全局变量
	int lastDotIndex = temp.lastIndexOf(".");
	QString parentNoneArrayVarName = temp.mid(0, lastDotIndex);
	QString parentTypeName;
	bool ok = getTypeNameWithNoneArrayInfoVarName(parentNoneArrayVarName, parentTypeName);
	if (!ok)
	{
		return false;
	}

	QString parentOriTypeName = getOriTypeName(parentTypeName);

	QString lastFieldName = temp.mid(lastDotIndex + 1);
	const VarTypeInfo &typeInfo = m_typeNameTypeInfoHash[parentOriTypeName];
	if (!typeInfo.isStruct())
	{
		return false;
	}

	bool find = false;
	for (int childIndex = 0; childIndex < typeInfo.m_childList.size(); ++childIndex)
	{
		const VarTypeInfo &childTypeInfo = typeInfo.m_childList[childIndex];
		if (lastFieldName == childTypeInfo.m_varName)
		{
			find = true;
			arrayDim = childTypeInfo.m_arrayDim;
			m_arraySizeList = childTypeInfo.m_arraySizeList;
			break;
		}
	}

	return find;
}

bool ElfDataProc::getLastFieldNameWithNoneArrayInfoVarName(const QString &noneArrayInfoVarName, bool &isStructField, QString &fieldName)
{
	/*
		移除数组
		判断是否有"."
	*/

	isStructField = false;
	QString temp = noneArrayInfoVarName;

	if (temp.contains("."))	// 是结构体
	{
		isStructField = true;
		int lastIndex = temp.lastIndexOf(".");
		temp = temp.mid(lastIndex + 1);
	}

	fieldName = temp;	
	return true;
}

bool ElfDataProc::getGVNameWithVarName(const QString &varName, QString &gvName)
{
	QString noneSpaceVarName = varNameRemoveSpace(varName);
	QString noneCastVarName = varNameRemoveCastType(noneSpaceVarName);
	QString noneArrayInfoVarName = varNameRemoveArrayInfo(noneCastVarName);

	QList<QString> splits = noneArrayInfoVarName.split(".");
	if (splits.isEmpty())
	{
		return false;
	}
	gvName = splits[0];
	if (!m_gvNameVarInfoHash.contains(gvName))
	{
		return false;
	}
	return true;
}

QString ElfDataProc::varNameRemoveSpace(const QString &varName)
{
	QList<QString> splits = varName.split(" ", QString::SkipEmptyParts);
	QString result;

	if (splits.isEmpty())	// 空
	{
		return result;
	}
	if (splits.size() == 1) // 只有一个
	{
		return splits[0];
	}

	// 有多个
	QString first = splits[0];
	if (first.startsWith("*")) // 是类型转化
	{
		int leftBracketIndex = -1;
		int rightBracketIndex = -1;

		// 找到"(", ")"
		for (int i = 0; i < splits.size(); ++i)
		{
			if (leftBracketIndex < 0 && splits[i].contains("("))
			{
				leftBracketIndex = i;
			}

			if (splits[i].contains(")"))
			{
				rightBracketIndex = i;
				break;
			}
		}

		// 没有找到 ()
		if (leftBracketIndex < 0 || rightBracketIndex < 0)
		{
			result = splits.join("");
			return result;
		}
		// ()索引一样
		if (leftBracketIndex == rightBracketIndex)
		{
			result = splits.join("");
			return result;
		}
		else // () 不一样，left一定在前
		{
			// [0, leftBracketIndex], (leftBracketIndex, rightBracketIndex), [rightBracketIndex, size)
			for (int i = 0; i <= leftBracketIndex; ++i)
			{
				result.append(splits[i]);
			}

			if (splits[leftBracketIndex].endsWith("(")) // left 以(结尾
			{
				for (int i = leftBracketIndex + 1; i < rightBracketIndex; ++i)
				{
					bool addSpace = true;
					if (i == leftBracketIndex + 1)
					{
						addSpace = false;
					}
					if (splits[i] == QString("*"))
					{
						addSpace = false;
					}

					if (addSpace)
					{
						result.append(" ");
					}
					result.append(splits[i]);
				}
			}
			else
			{
				for (int i = leftBracketIndex + 1; i < rightBracketIndex; ++i)
				{
					bool addSpace = true;
					if (splits[i] == QString("*"))
					{
						addSpace = false;
					}
					if (addSpace)
					{
						result.append(" ");
					}

					result.append(splits[i]);
				}
			}

			if (leftBracketIndex + 1 == rightBracketIndex)
			{
				result.append(" ");
			}

			for (int i = rightBracketIndex; i < splits.size(); ++i)
			{
				result.append(splits[i]);
			}
		}
	}
	else // 非类型转化
	{
		result = splits.join("");
	}

	return result;
}

QString ElfDataProc::varNameRemoveArrayInfo(const QString &varName)
{
	QString result = varNameRemoveSpace(varName);
	result = varNameRemoveCastType(result);
	while (true)
	{
		int leftIndex = result.indexOf("[");
		if (leftIndex < 0)
		{
			break;
		}

		int rightIndex = result.indexOf("]", leftIndex);
		if (rightIndex < 0)
		{
			result = result.mid(0, leftIndex);
		}
		else
		{
			result = result.remove(leftIndex, rightIndex - leftIndex + 1);
		}

	}
	return result;
}

QString ElfDataProc::varNameRemoveCastType(const QString &varName)
{
	QString removeSpaceVarName = varNameRemoveSpace(varName);

	bool isCaseType = isTypeCastWithVarName(removeSpaceVarName);
	QString result;
	if (isCaseType) // *(int*)a[1]
	{
		int right = removeSpaceVarName.indexOf("*)");
		result = removeSpaceVarName.mid(right + 2);
	}
	else
	{
		result = removeSpaceVarName;
	}

	return result;
}

bool ElfDataProc::isTypeCastWithVarName(const QString &varName)
{
	/*
		变量移除空格
		判断
	*/
	bool result = true;

	QString temp = varNameRemoveSpace(varName);
	// temp: *(unsigned long long*)xxx
	
	int left = temp.indexOf("*(");
	int right = temp.indexOf("*)", left);
	if (left != 0) // 必须以 *( 开头
	{
		return false;
	}
	if (right < 0)
	{
		return false;
	}

	if (temp.count("*") != 2) // 必须是两个*
	{
		return false;
	}

	return result;
}

bool ElfDataProc::getTypeCaseInfoWithVarName(const QString &varName, QString &oriTypeName, QString &castTypeName)
{
	int leftIndex = varName.indexOf("*(");
	int rightIndex = varName.indexOf("*)");

	castTypeName = varName.mid(leftIndex + 2, rightIndex - leftIndex - 2);
	QString removeCastVarName = varNameRemoveCastType(varName);
	QString noneArrayInfoVarName = varNameRemoveArrayInfo(removeCastVarName);

	return  getTypeNameWithNoneArrayInfoVarName(noneArrayInfoVarName, oriTypeName);
}

bool ElfDataProc::getArrayVarNameListWithNoneCaseVarName(const QString &varName, QList<QString> &arrayVarNameList)
{
	// varName，中数组索引，已经全是数字了。
	bool ok;
	int dotIndex = varName.indexOf("...");
	if (dotIndex < 0)
	{
		arrayVarNameList.append(varName);
		return true;
	}

	int leftBracketIndex = -1;
	int rightBracketIndex = varName.indexOf("]", dotIndex);
	for (int i = dotIndex; i >= 0; --i)
	{
		if (varName[i] == QChar('['))
		{
			leftBracketIndex = i;
			break;
		}
	}

	if (leftBracketIndex < 0 || rightBracketIndex < 0)
	{
		return false;
	}

	bool minOk;
	bool maxOk;
	int min = varName.mid(leftBracketIndex + 1, dotIndex - leftBracketIndex - 1).toInt(&minOk);
	int max = varName.mid(dotIndex + 3, rightBracketIndex - dotIndex - 3).toInt(&maxOk);
	if (!minOk || !maxOk)
	{
		return false;
	}

	QList<QString> tempVarNameList;
	QString tempVarName = varName;
	QString removeVarName = tempVarName.remove(leftBracketIndex + 1, rightBracketIndex - leftBracketIndex - 1);
	for (int i = min; i <= max; ++i)
	{
		QString temp = removeVarName;
		QString v = temp.insert(leftBracketIndex + 1, QString("%1").arg(i));
		tempVarNameList.append(v);
	}

	// 递归遍历
	for (int i = 0; i < tempVarNameList.size(); ++i)
	{
		ok = getArrayVarNameListWithNoneCaseVarName(tempVarNameList[i], arrayVarNameList);
		if (!ok)
		{
			return false;
		}
	}
	return true;
}

bool ElfDataProc::calVarNameWithNoneCaseVarName(const QString &noneCaseVarName, QString &stdVarName)
{
	bool ok;
	stdVarName = noneCaseVarName;

	QString temp = noneCaseVarName;
	int startSearchIndex = 0;

	int leftBracketIndex = temp.indexOf("[");
	int rightBracketIndex = temp.indexOf("]", leftBracketIndex);
	if (leftBracketIndex < 0 && rightBracketIndex < 0)
	{
		return true;
	}
	if (leftBracketIndex < 0 || rightBracketIndex < 0)
	{
		return false;
	}

	while (true)
	{
		leftBracketIndex = temp.indexOf("[", startSearchIndex);
		rightBracketIndex = temp.indexOf("]", startSearchIndex);
		if (leftBracketIndex < 0 && rightBracketIndex < 0)
		{
			return true;
		}
		if (leftBracketIndex < 0 || rightBracketIndex < 0)
		{
			return false;
		}
		if (rightBracketIndex < leftBracketIndex)
		{
			return false;
		}

		QString arrayIndexStr = temp.mid(leftBracketIndex + 1, rightBracketIndex - leftBracketIndex - 1);
		temp.remove(leftBracketIndex + 1, rightBracketIndex - leftBracketIndex - 1);
		int dotIndex = arrayIndexStr.indexOf("...");
		if (dotIndex < 0) // 不是范围
		{
			int index;
			ok = calArrayIndex(arrayIndexStr, index);
			if (!ok)
			{
				return false;
			}
			QString indexStr = QString("%1").arg(index);
			temp.insert(leftBracketIndex + 1, indexStr);
			startSearchIndex = leftBracketIndex + indexStr.size() + 2;
		}
		else
		{
			QString lStr = arrayIndexStr.mid(0, dotIndex);
			QString rStr = arrayIndexStr.mid(dotIndex + 3);
			int lIndex, rIndex;
			ok = calArrayIndex(lStr, lIndex);
			if (!ok)
			{
				return false;
			}
			ok = calArrayIndex(rStr, rIndex);
			if (!ok)
			{
				return false;
			}
			QString indexRange = QString("%1...%2").arg(lIndex).arg(rIndex);
			temp.insert(leftBracketIndex + 1, indexRange);
			startSearchIndex = leftBracketIndex + indexRange.size() + 2;
		}

		stdVarName = temp;
	}
	return true;
}

bool ElfDataProc::extractArrayIndex(const QString &indexStr, ArrayIndexInfo &indexInfo)
{
	bool ok;
	if (!indexStr.startsWith("[") || !indexStr.endsWith("]"))
	{
		return false;
	}

	QString str = indexStr.mid(1);
	str = str.mid(0, str.size() - 1);

	if (str.isEmpty())
	{
		indexInfo.m_indexCount = 1;
		indexInfo.m_isFirstEmpty = true;
		return true;
	}

	int dotIndex = str.indexOf("...");
	if (dotIndex < 0)
	{
		int data;

		indexInfo.m_indexCount = 1;
		if (str.isEmpty())
		{
			indexInfo.m_isFirstEmpty = true;
		}
		else
		{
			ok = dataStrToNum(str, data);
			if (!ok)
			{
				return false;
			}
			indexInfo.m_isFirstEmpty = false;
			indexInfo.m_firstIndex = data;
		}
	}
	else
	{
		indexInfo.m_indexCount = 2;
		QString lStr = str.mid(0, dotIndex);
		QString rStr = str.mid(dotIndex + 3);
		int lData, rData;

		if (lStr.isEmpty())
		{
			indexInfo.m_isFirstEmpty = true;
		}
		else
		{
			ok = dataStrToNum(lStr, lData);
			if (!ok)
			{
				return false;
			}
			indexInfo.m_isFirstEmpty = false;
			indexInfo.m_firstIndex = lData;
		}

		if (rStr.isEmpty())
		{
			indexInfo.m_isSecondEmpty = true;
		}
		else
		{
			ok = dataStrToNum(rStr, rData);
			if (!ok)
			{
				return false;
			}
			indexInfo.m_isSecondEmpty = false;
			indexInfo.m_secondIndex = rData;
		}
	}
	return true;
}

bool ElfDataProc::extractArrayIndexList(const QString &indexInfoStr, QList<ArrayIndexInfo> &indexInfoList)
{
	indexInfoList.clear();

	if (!indexInfoStr.startsWith("[") || !indexInfoStr.endsWith("]"))
	{
		return false;
	}
	// [][], [[]
	int leftCount = 0;
	int rightCount = 0;
	for (int i = 0; i < indexInfoStr.size(); ++i)
	{
		if (indexInfoStr[i] == QChar('['))
		{
			leftCount++;
		}
		else if (indexInfoStr[i] == QChar(']'))
		{
			rightCount++;
		}

		if (qAbs(leftCount - rightCount) >= 2)
		{
			return false;
		}
	}
	if (leftCount != rightCount)
	{
		return false;
	}

	/*
	[1...2][2][...4]
	*/
	int nextIndex = 0;
	while (true)
	{
		int leftIndex = indexInfoStr.indexOf("[", nextIndex);
		if (leftIndex < 0)
		{
			break;
		}

		int rightIndex = indexInfoStr.indexOf("]", leftIndex);
		QString indexStr = indexInfoStr.mid(leftIndex, rightIndex - leftIndex + 1);

		ArrayIndexInfo info;
		bool ok = extractArrayIndex(indexStr, info);
		if (!ok)
		{
			return false;
		}
		indexInfoList.append(info);

		nextIndex = rightIndex + 1;
	}
	return true;
}

bool ElfDataProc::dataStrToNum(const QString &str, int &data)
{
	bool ok;
	if (str.isEmpty())
	{
		return false;
	}
	if (str.size() >= 2)
	{
		if (str[0] == QChar('0'))
		{
			if (!str.startsWith("0x", Qt::CaseInsensitive))
			{
				return false;
			}
		}
	}

	// 转数字
	int base = 10;
	if (str.startsWith("0x", Qt::CaseInsensitive))
	{
		base = 16;
	}
	data = str.toInt(&ok, base);
	if (ok)
	{
		return true;
	}

	return false;
}

bool ElfDataProc::calArrayIndex(const QString &arrayIndexStr, int &arrayIndex)
{
	// 判断是否写了数组索引
	bool ok;
	if (arrayIndexStr.isEmpty())
	{
		return false;
	}

	// 解析数组
	QSet<QChar> operSet;
	operSet << QChar('(') << QChar(')') << QChar('+') << QChar('-') << QChar('*') << QChar('/');

	QString calArrayStr; // 提取需要计算的字符串（宏已经替换）
	int startParseIndex = -1;
	int endParseIndex = -2; // []
	for (int i = 0; i < arrayIndexStr.size(); ++i)
	{
		QChar c = arrayIndexStr[i];
		if (operSet.contains(c))
		{
			if (endParseIndex >= startParseIndex) // 需要处理
			{
				QString temp = arrayIndexStr.mid(startParseIndex, endParseIndex - startParseIndex + 1);
				int index;
				ok = dataStrToNum(temp, index);
				if (!ok)
				{
					return false;
				}
				calArrayStr.append(QString("(%1)").arg(index));
			}
			calArrayStr.append(c);

			startParseIndex = i + 1;
		}
		else
		{
			if (startParseIndex < 0)
			{
				startParseIndex = i;
			}
			endParseIndex = i;
		}
	}
	if (endParseIndex >= startParseIndex) // 需要处理
	{
		QString temp = arrayIndexStr.mid(startParseIndex, endParseIndex - startParseIndex + 1);
		int index;
		ok = dataStrToNum(temp, index);
		if (!ok)
		{
			return false;
		}
		calArrayStr.append(QString("(%1)").arg(index));
	}

	// 计算
	ok = ArithmeticFourOper::simplifyForInt(calArrayStr, arrayIndex);
	if (!ok)
	{
		return false;
	}

	return true;
}

const QString ElfDataProc::vcsToString(const VarCheckState vcs)
{
	QString result = QString::fromLocal8Bit("通过");
	switch (vcs)
	{
	case VCSSuccess:
		result = QString::fromLocal8Bit("通过");
		break;
	case VCSVarNameEmpty:
		result = QString::fromLocal8Bit("变量名为空");
		break;
	case VCSVarTypeNotPrimType:
		result = QString::fromLocal8Bit("类型不是原始类型");
		break;
	case VCSVarValueError:
		result = QString::fromLocal8Bit("值转化错误");
		break;
	case VCSArrayIndexEmpty:
		result = QString::fromLocal8Bit("数组索引为空");
		break;
	case VCSArrayDimNegative:
		result = QString::fromLocal8Bit("数组索引为负数");
		break;
	case VCSArrayOverBound:
		result = QString::fromLocal8Bit("数组越界");
		break;
	case VCSArrayDimNotMatch:
		result = QString::fromLocal8Bit("数组维度不匹配");
		break;
	case VCSArrayFirstIndexGreaterSecondIndex:
		result = QString::fromLocal8Bit("数组第一个索引大于第二个索引");
		break;
	case VCSVarNameError:
		result = QString::fromLocal8Bit("变量名称错误");
		break;
	default:
		break;
	}
	return result;
}

ElfDataProc::VarCheckState ElfDataProc::checkVarNameForArray(const QString &varName, QString &fieldName)
{
	VarCheckState result = VCSSuccess;
	bool ok;

	QString noneSpaceVarName = varNameRemoveSpace(varName);
	QString noneCaseVarName = varNameRemoveCastType(noneSpaceVarName);
	QString noneArrayInfoVarName = varNameRemoveArrayInfo(noneCaseVarName); // a.b.c.d
	QList<QString> fieldNameList = noneArrayInfoVarName.split(".", QString::SkipEmptyParts); // QList(a, b, c, d)

	QString stdVarName; // a[1...3].b[23].c.d[23...45]
	ok = calVarNameWithNoneCaseVarName(noneCaseVarName, stdVarName);

	int nextIndex = 0;
	QString curVarName;
	for (int i = 0; i < fieldNameList.size(); ++i)
	{
		QString curFieldName = fieldNameList[i];
		fieldName = curFieldName;
		QList<ArrayIndexInfo> arrayInfoList;
		QList<int> arraySizeList;

		// 一步一步组织变量, a, a.b, a.b.c
		if (i == 0) // gvName
		{
			curVarName.append(curFieldName);
		}
		else // struct field
		{
			curVarName.append(".");
			curVarName.append(curFieldName);
		}

		// 获取变量的数组每一维信息
		int arrayDim;
		ok = getArraySizeListWithNoneArrayInfoVarName(curVarName, arrayDim, arraySizeList);
		if (!ok)
		{
			return VCSVarNameError;
		}

		// 根据stdVarName，获取变量信息
		int fieldIndex = stdVarName.indexOf(curFieldName, nextIndex);
		if (fieldIndex < 0)
		{
			return VCSVarNameError;
		}
		nextIndex = fieldIndex + curFieldName.size();
		// 变量名称，非数组
		if (nextIndex == stdVarName.size()) // 非数组
		{

		}
		else if (nextIndex < stdVarName.size() && stdVarName[nextIndex] != QChar('['))
		{
			nextIndex++; //跳过.
		}
		else // 是数组
		{
			// [][]
			int startArrayIndex = fieldIndex + curFieldName.size();
			int leftBracketCount = 0;
			int endArrayIndex = startArrayIndex;
			for (int i = startArrayIndex; i < stdVarName.size(); ++i)
			{
				if (stdVarName[i] == QChar('['))
				{
					leftBracketCount++;
					endArrayIndex = i;
				}
				else if (stdVarName[i] == QChar(']'))
				{
					leftBracketCount--;
					endArrayIndex = i;
				}
				else
				{
					if (leftBracketCount > 0)
					{
						
					}
					else
					{
						break;
					}
				}
			}

			nextIndex = endArrayIndex + 1;
			QString arrayStr = stdVarName.mid(startArrayIndex, endArrayIndex - startArrayIndex + 1);
			ok = extractArrayIndexList(arrayStr, arrayInfoList);
		}

		// 比较。维度、负数、超过越界
		if (arrayInfoList.size() != arraySizeList.size())
		{
			return VCSArrayDimNotMatch;
		}

		for (int i = 0; i < arrayInfoList.size(); ++i)
		{
			int arraySize = arraySizeList[i];
			const ArrayIndexInfo &indexInfo = arrayInfoList[i];
			// 是否为空
			if (indexInfo.m_indexCount == 1)
			{
				if (indexInfo.m_isFirstEmpty)
				{
					return VCSArrayIndexEmpty;
				}
			}
			else if (indexInfo.m_indexCount == 2)
			{
				if (indexInfo.m_isFirstEmpty || indexInfo.m_isSecondEmpty)
				{
					return VCSArrayIndexEmpty;
				}
			}

			// 是否为负数
			if (indexInfo.m_indexCount == 1)
			{
				if (indexInfo.m_firstIndex < 0)
				{
					return VCSArrayDimNegative;
				}
			}
			else if (indexInfo.m_indexCount == 2)
			{
				if (indexInfo.m_firstIndex < 0 || indexInfo.m_secondIndex < 0)
				{
					return VCSArrayDimNegative;
				}
			}

			// 是否越界
			if (indexInfo.m_indexCount == 1)
			{
				if (indexInfo.m_firstIndex >= arraySize)
				{
					return VCSArrayOverBound;
				}
			}
			else if (indexInfo.m_indexCount == 2)
			{
				if (indexInfo.m_firstIndex >= arraySize || indexInfo.m_secondIndex >= arraySize)
				{
					return VCSArrayOverBound;
				}
			}

			// 第一个数，是否小于第二个数 
			if (indexInfo.m_indexCount == 2)
			{
				if (indexInfo.m_firstIndex > indexInfo.m_secondIndex)
				{
					return VCSArrayFirstIndexGreaterSecondIndex;
				}
			}
		}
	}

	return VCSSuccess;
}

ElfDataProc::VarCheckState ElfDataProc::doVarCheck(const QString &iVarName, const QString &iVarType, const QString &iVarValue, QString &message)
{
	VarCheckState result = VCSSuccess;
	bool ok;

	// 检测变量名
	{
		// 移除空格，强制类型转
		QString varName = varNameRemoveSpace(iVarName);
		varName = varNameRemoveCastType(varName);

		// 变量名称是否为空
		{
			if (varName.isEmpty())
			{
				result = VCSVarNameEmpty;
				QString vcsStr = vcsToString(result);
				message = QString::fromLocal8Bit("%1").arg(vcsStr);

				return result;
			}
		}

		// 检测变量名称是否是正确的类型
		{
			QString noneArrayInfoVarName = varNameRemoveArrayInfo(varName);
			QString typeName;
			ok = getTypeNameWithNoneArrayInfoVarName(noneArrayInfoVarName, typeName);
			if (!ok)
			{
				result = VCSVarNameError;

				QString vcsStr = vcsToString(result);
				message = QString::fromLocal8Bit("%1").arg(vcsStr);

				return result;
			}
		}

		// 检测变量的数组
		{
			QString fieldName;
			result = checkVarNameForArray(varName, fieldName);
			if (result != VCSSuccess)
			{
				QString vcsStr = vcsToString(result);
				message = QString::fromLocal8Bit("%1。字段：%2").arg(vcsStr).arg(fieldName);

				return result;
			}
		}

	}

	// 类型是否是原始类型
	{
		QString varType = iVarType.trimmed();
		bool isPri = isPrimitiveType(varType);
		if (!isPri)
		{
			result = VCSVarTypeNotPrimType;
			QString vcsStr = vcsToString(result);
			message = QString::fromLocal8Bit("%1。类型：%2").arg(vcsStr).arg(varType);

			return result;
		}
	}
	// 变量值是否正确
	{
		QString varType = iVarType.trimmed();
		QString varValue = iVarValue.trimmed();

		if (!varValue.isEmpty())
		{
			double value;
			ok = primitiveTypeConvert(varType, varValue, value);
			if (!ok)
			{
				result = VCSVarValueError;
				QString vcsStr = vcsToString(result);
				message = QString::fromLocal8Bit("%1。类型：%2，value：%3。").arg(vcsStr).arg(varType).arg(varValue);

				return result;
			}
		}
	}

	result = VCSSuccess;
	message = QString::fromLocal8Bit("变量名称正确");
	return result;
}

QString ElfMapRelation::getAddr(const QString &varName)
{
	if (m_VarToGetAddrMap.contains(varName))
	{
		return m_VarToGetAddrMap.value(varName);
	}
	else
	{
		return "";
	}
}

QString ElfMapRelation::getVarName(const QString &varAddr)
{
	if (m_AddrToGetVarMap.contains(varAddr))
	{
		return m_AddrToGetVarMap.value(varAddr);
	}
	else
	{
		return "";
	}
}
