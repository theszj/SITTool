#pragma once

#include <QString>
#include <QObject>
#include <QList>
#include <QSet>
#include <QMap>
#include <QByteArray>

#include "SITToolForward.h"
#include "ElfFileInfo.h"
#include "../../data/PrimitiveTypeTool.h"

/*
	数组索引
		[1]
		[1...3]
*/
class ArrayIndexInfo
{
public:
	ArrayIndexInfo() : m_indexCount(0), m_isFirstEmpty(true), m_firstIndex(0), m_isSecondEmpty(true), m_secondIndex(0)
	{}

	int m_indexCount;		// 索引数量。1：一个；2:两个
	bool m_isFirstEmpty;	// 第1个为空
	int m_firstIndex;		// 第1个值
	bool m_isSecondEmpty;	// 第2个为空
	int m_secondIndex;		// 第2个值
};

/*
	Elf数据处理
		Elf文件信息
		关于Elf的操作

	一般步骤：结果a.b.c
		移除空格：varNameRemoveSpace
		移除强制类型转化：varNameRemoveCaseType
		移除数组信息：varNameRemoveArrayInfo
*/
class ElfDataProc : public QObject
{
	Q_OBJECT

public:
	ElfDataProc(QObject *parent = nullptr);
	~ElfDataProc();

	ElfFileInfo m_elfFileInfo;	// Elf文件信息
	QString getElfPath() { return m_elfFileInfo.m_baseInfo.m_filePath; }

	// 使用QHash存储，快速找到指定变量的类型
	QList<QString> m_gvNameList;	// 全局变量名称类别
	QHash<QString, VarNameInfo> m_gvNameVarInfoHash;	// key: 全局变量名称；value：VarNameInfo全局变量信息
	QHash<QString, VarTypeInfo> m_typeNameTypeInfoHash;	// key: 类型名称；value：	VarTypeInfo类型信息
	// 更新m_gvNameVarInfoMap， m_typeNameTypeInfoMap。当m_curElfFileInfo变化后，需要更新
	void updateGVNameAndHashs();

	// 编辑变量名的treeModel
	QStandardItemModel *mp_varNameTreeModel = nullptr;
	QList<QString> m_gvShowNameList;	// 全局变量树对象中，显示的名称

	/* key: 全局变量名称; value: 全局变量对应的模式
		第0位：0（非结构体），1（结构体）
		第1位：0（非数组），1（数组）
		第2位：0（非指针），1（指针）
	*/
	QHash<QString, int> m_gvNameModeMap;
	bool isStructWithMode(int mode);
	bool isArrayWithMode(int mode);
	bool isPointerWithMode(int mode);
	QHash<QString, int> m_gvNameTreeIndexMap;	// key: 全局变量名称; value: 对应的QStandardItem索引
	// 更新全局变量树对象，当m_curElfFileInfo变化后，需要更新
	void updateEditVarTreeModel();
	
	// 递归初始化item
	void initEditVarTreeModelItem(QStandardItem *parentItem, const VarTypeInfo &typeInfo);
	void resetEditVarTreeModelItem(QStandardItem *parentItem, const VarTypeInfo &typeInfo); // 重新设置对应的item值


	/* 根据类型，获取原始类型。只处理typedef的类型
		A -> struct A, uint32 -> unsigned int
		输入：类型名称
		return：原始类型名称
	*/
	QString getOriTypeName(const QString &typeName); 

	/* 根据结构体名称，获取此结构体字段名称
		A -> QList(m_a, m_b, m_c)
		输入：结构体类型名称
		return：此结构体字段名称
	*/
	QList<QString> getFieldNameListForStruct(const QString &typeName);

	/* 根据结构体名称，获取此结构体字段信息
		A->QList(VarTypeInfo(m_a), VarTypeInfo(m_b), VarTypeInfo(m_c))
		输入：结构体类型名称
		return：此结构体字段信息
	*/
	QList<VarTypeInfo> getFieldInfoListForStruct(const QString &typeName);

	QString getNoneSpaceVarName(const QString &varName);
	QString getNoneCastVarName(const QString &varName);
	QString getNoneArrayInfoVarName(const QString &varName);

	/* 根据变量名称，判断是否是结构体类型		
		输入：变量名称
		输出：isStruct是否是结构体
		return：
			true：正确
			false：错误
	*/
	bool isVarNameStruct(const QString &varName, bool &isStruct);

	/* 根据变量名称，判断是否是数组
		输入：变量名称
		输出：isArray是否是数组
		return：
			true：正确
			false：错误
	*/
	bool isVarNameArray(const QString &varName, bool &isArray);
	
	/* 根据变量名称，判断是否是指针
		输入：变量名称
		输出：isPointer是否是指针
		return：
			true：正确
			false：错误
	*/
	bool isVarNamePointer(const QString &varName, bool &isPointer);

	/* 根据全局变量名称，判断是否是指针
		输入：全局变量名称
		输出：isPointer是否是指针
		return：
			true：正确
			false：错误
	*/
	bool isGVNamePointer(const QString &gvName, bool &isPointer);
	
	bool getTypeWithVarName(const QString &varName, VarTypeInfo &typeInfo); // 根据变量名称（xxx[].yyy.zzz），获取类型。	
	// 根据变量名称，获取类型名称（如果parentTypeName不为空，则表示从struct中获取）
	bool getTypeWithVarName(const QString &varName, const QString &parentTypeName, VarTypeInfo &typeInfo);	
	bool getTypeWithStructVarName(const QString &varName, const QString &structTypeName, VarTypeInfo &typeInfo);

	/* 可以检测，类型是否存在
		根据没有数组信息的变量，获取类型名称
		输入：noneArrayInfoVarName，	a, a.b, a.b.c
		输出：
			typeName：类型名称
		return：
			true：成功
			false：失败
	*/
	bool getTypeNameWithNoneArrayInfoVarName(const QString &noneArrayInfoVarName, QString &typeName); 

	/* 可以检测，类型是否存在
		根据没有数组信息的变量，获取类型名称
		输入：varName，	a[1], a[2].b, a.b.c
		输出：
			typeName：类型名称
		return：
			true：成功
			false：失败
	*/
	bool getTypeNameWithVarName(const QString &varName, QString &typeName);

	/*
		获取变量的维度以及每一维对应的大小
			输入：noneArrayInfoVarName，	没有数组信息的变量名称。a，a.b， a.b.c
			输出：
				arrayDim：当前变量维度（0：非数组）
				m_arraySizeList：每一个维度的大小
			return：
				true：成功
				false：失败
	*/
	bool getArraySizeListWithNoneArrayInfoVarName(const QString &noneArrayInfoVarName, int &arrayDim, QList<int> &m_arraySizeList);

	/*
		获取一个变量的最后一个字段名称。
			如果是全局变量，则返回变量名称（不带数组）、如果是结构体，则返回字段名称（不带数组）
		输入：noneArrayInfoVarName，	a->a, a.b.c->c
		输出：
			isStructField：是否是struct字段
			fieldName：struct 字段名称（isField=true）；全局变量名称（isField=false）
		return：
			true：成功
			false：失败
	*/
	bool getLastFieldNameWithNoneArrayInfoVarName(const QString &noneArrayInfoVarName, bool &isStructField, QString &fieldName);

	/* 根据变量名称，获取全局变量名称
		a->a, a[1]->a, a[1].b[1]->a
		输入：变量名称
		输出：全局变量名称
		return：
			true：正确
			false：错误
	*/
	bool getGVNameWithVarName(const QString &varName, QString &gvName);

	/* 变量名称，去掉多余的空格
		a[ 1]->a[1], *( unsigned   int*) a[1].b[3 ]->*(unsigned int*)a[1].b[3]
		*( unsigned   int *  ) a[1].b[3 ]->*(unsigned int*)a[1].b[3]
		输入：变量名
		输出：移除多余的空格
	*/
	QString varNameRemoveSpace(const QString &varName);

	/*
		将一个变量名，去掉数组信息
			a[]->a, a[1]->a, a[1...2].b[2...3]->a.b, a.b[1].c[3]->a.b.c
		输入
			变量名称
		return
			去掉数组信息的变量名称	
	*/
	QString varNameRemoveArrayInfo(const QString &varName);

	/*
		将一个变量名，去掉强制类型转化信息
			a[]->a[], *(int*)a[1]->a[1], *(unsigned int*)b[2][3]->b[2][3]
		输入
			变量名称
		return
			去掉强制类型转化信息的变量名称
	*/
	QString varNameRemoveCastType(const QString &varName);

	/* 变量名称是否是强制类型
		强制类型转化*(int*)a
			输入：变量名称
		return：true（是强制类型，*(int*)a[10]）、false（不是）
	*/
	bool isTypeCastWithVarName(const QString &varName);
	
	/* 根据变量名称，获取原始类型名称、强制转化类型名称（varName一定是强制转化变量名称）
		强制类型转化*(int*)a
		输入：变量名称
		输出：oriTypeName（原始类型名称），castTypeName（强制转化名称）
		return：true成功、false失败
	*/
	bool getTypeCaseInfoWithVarName(const QString &varName, QString &oriTypeName, QString &castTypeName);

	/* 将连续数组变量，转化为变量列表(注意，varName数组索引已经替换)
		a[1...2].b[2...3] -> QList(a[1].b[2], a[1].b[3], a[2].b[2], a[2].b[3])
		a[10...12]->QList(a[10], a[11], a[12])
		a[10]->a[10]
		输入：变量名称			
		输出：QList
		return：true成功、false失败
	*/
	bool getArrayVarNameListWithNoneCaseVarName(const QString &varName, QList<QString> &arrayVarNameList);

	/* 计算变量（宏替换、计算）
			a[A...A+1]->a[10...11], a[A*2].b[1...A]->a[20].b[1...10]
			a[(1+2)*2...A]->a[6...10]
		输入：变量名称
		输出：QList
		return：true成功、false失败
	*/
	bool calVarNameWithNoneCaseVarName(const QString &noneCaseVarName, QString &stdVarName);

	/* 根据索引，提取数组索引（一定是标准格式）
		[]->ArrayIndexInfo(1, false), [1...2]->ArrayIndexInfo(2, true, 1, true 2)
		输入：索引字符串
		输出：ArrayIndexInfo
		return：true成功、false失败
	*/
	bool extractArrayIndex(const QString &indexStr, ArrayIndexInfo &indexInfo);
	
	/* 提取数组变量信息(一定是标准格式)
		[1...2][2][...4]
		输入：索引字符串
		输出：QList(ArrayIndexInfo)
		return：true成功、false失败
	*/
	bool extractArrayIndexList(const QString &indexInfoStr, QList<ArrayIndexInfo> &indexInfoList);

	/* 值转化
			A->10, 12->12, 0x12->18
		输入：单个数组索引
		输出：值
		return：
			true：成功
			false：失败
	*/
	bool dataStrToNum(const QString &str, int &data);

	/* 计算数组索引
		A->10, (A+1)*2->22, (1+2)*3->9, 0x12->18
		输入：数组索引字符串
		输出：arrayIndex：数组索引
		return：
			true：成功
			false：失败
	*/
	bool calArrayIndex(const QString &arrayIndexStr, int &arrayIndex);

	// 变量检测状态
	enum VarCheckState {
		VCSSuccess, VCSVarNameEmpty, VCSVarTypeNotPrimType, VCSVarValueError,
		VCSArrayIndexEmpty, VCSArrayDimNegative, VCSArrayOverBound, VCSArrayDimNotMatch, VCSArrayFirstIndexGreaterSecondIndex, VCSVarNameError
	};
	const QString vcsToString(const VarCheckState vcs); // 变量检测转化成字符串
	
	/* 检测一个变量，数组是否正确（所有字段都是正确的）
		a[1...A].b[(1+2)*2].c[A...A+2]
		输出：fieldName：那个字段（struct）或者变量名有问题
		return：
			true（正确）
			false（错误）
	*/
	VarCheckState checkVarNameForArray(const QString &varName, QString &fieldName);

	// 进行变量check
	VarCheckState doVarCheck(const QString &iVarName, const QString &iVarType, const QString &iVarValue, QString &message);
			
};


class ElfBaseInfo
{
public:
	QString m_varName;		//全局变量名称
	QString m_varAddr;		//全局变量地址
	int m_varSize;			//全局变量大小
	QString m_varVis;		//全局变量可见性
	QString m_varType;		//全局变量类型
};

/*
	ELF文件，全局变量和地址的映射管理
*/
class ElfMapRelation
{
public:
	QList<ElfBaseInfo> m_elfBaseInfoList;			//elf文件的所有信息
	QMap<QString, QString> m_VarToGetAddrMap;		//变量名称找变量地址
	QMap<QString, QString> m_AddrToGetVarMap;		//变量地址找变量名称

	QMap<QString, int> m_VarToGetSizeMap;		//变量名称找大小
	QMap<QString, QString> m_VarToGetVisMap;		//变量名称找可见性

	QString getAddr(const QString &varName);		//找变量地址
	QString getVarName(const QString &varAddr);		//找变量名称
};