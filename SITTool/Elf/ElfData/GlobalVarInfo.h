#pragma once

#include <QString>
#include <QList>
#include <QFile>
#include <QDebug>

#include <QDomDocument>
#include <QDomElement>
#include <QDomText>
#include "../../SITToolForward.h"
#include "./data/GraphDataManager.h"

/*
	全局变量名称类型
*/
class GVNameType
{
public:
	GVNameType() {}
	GVNameType(const QString &varName, const QString &varType)
		:m_varName(varName), m_varType(varType)
	{}

	// 变量名称, a.b.c, a[1...3], a.b[1].c
	QString m_varName;	
	QString m_varType;	// 变量类型
	QString m_cpuFullName;	// CPU完整名称  FCC1CPU1
	QString m_cpuBaseName;	// CPU名称		CPU1
	QString m_elfBaseName;	// 所属elf文件
	double m_inputValue = 0;				//输入值
	ElfVarProtocolInfo m_elfVarProtocolInfo;	//elf文件详细信息
};

/*
	全局变量名称，类型，地址
		名称
		类型
		地址
*/
class GVNameTypeAddress
{
public:
	GVNameTypeAddress() {}
	GVNameTypeAddress(const QString &varName, const QString &varType, const QString &varAddress)
		:m_varName(varName), m_varType(varType), m_varAddress(varAddress)
	{}

	// 变量名称, a.b.c, a[1...3], a.b[1].c
	QString m_varName;	
	QString m_varType;	// 变量类型
	QString m_varAddress;	// 地址 0x10000
};

// 全局变量信息
// <VarName name="g_int" type="int" arraydim=0 arraysizestr="" pointerdim=0></VarName>
class VarNameInfo
{
public:
	VarNameInfo() {}
	VarNameInfo(const QString &varName, const QString &varType, const int arrayDim, const QString &arraySize, int pointerDim):
		m_varName(varName), m_varType(varType), m_arrayDim(arrayDim), m_arraySizeStr(arraySize), m_pointerDim(pointerDim) {}
	VarNameInfo(const QString &varName, const QString &varType, const int arrayDim, QList<int> &arraySizeList, int pointerDim) :
		m_varName(varName), m_varType(varType), m_arrayDim(arrayDim), m_arraySizeList(arraySizeList), m_pointerDim(pointerDim) {}

	// 变量名称与类型
	QString m_varName;			// 全局变量名称
	QString m_varType;			// 变量类型

	// 数组
	int m_arrayDim = 0;			// 数组维度（0：非数组、1：一维数组、2：二维数组）
	QString m_arraySizeStr;		// 数组大小(与","分割)（与m_arrayDim对应），m_arrayDim=3，则m_arraySize="3,4,5"（第一维：3；第二维：4；第三维：5）
	QList<int> m_arraySizeList;	// 数组大小列表（3,4,5）

	// 指针
	int m_pointerDim = 0;		// 指针维度。0：非指针、1：一维指针、2:二维指针

	bool toArraySizeList();		// 由m_arraySizeStr->m_arraySizeList
	bool fromArraySizeList();	// 由m_arraySizeList->m_arraySizeStr
};

// 类型信息
/*
	<VarType name="type4" varname="" flag=3 arraydim=0 arraysize="" pointerdim=0>
		<VarType name="int" varname="a" flag=0 arraydim=1 arraysize="4" pointerdim=0></VarType>
		<VarType name="type2" varname="b" flag=1 arraydim=2 arraysize="2,3" pointerdim=0></VarType>
		<VarType name="type3" varname="c" flag=2 arraydim=0 arraysize="" pointerdim=0></VarType>
	</VarType>

	<VarType pointerdim="0" isfun="0" varname="" arraysize="" name="A" flag="1" arraydim="0" funprototype="">
		<VarType pointerdim="0" isfun="0" varname="" arraysize="" name="struct A" flag="3" arraydim="0" funprototype=""/>
	</VarType>
*/
class VarTypeInfo
{
public:
	VarTypeInfo(){}
	VarTypeInfo(const QString &typeName, const QString &varName, int flag, int arrayDim, const QString &arraySizeStr, int pointerDim,
		int isBitField, int startBitField, int bitFieldSize, int isFun, const QString &funPrototype)
		:m_typeName(typeName), m_varName(varName), m_flag(flag), m_arrayDim(arrayDim), m_arraySizeStr(arraySizeStr), m_pointerDim(pointerDim), 
		m_isBitField(isBitField), m_startBitField(startBitField), m_bitFieldSize(bitFieldSize), m_isFun(isFun), m_funPrototype(funPrototype){}

	QString m_typeName;	// 类型名称

	// 变量名称（只有struct，union内才有）
	QString m_varName;

	/*
		0: 原始类型
			unsigned char, char, signed char
			unsigned short, short, signed short, short unsigned int, short int
			unsigned int, int, signed int
			unsigned long, long, signed long, long unsigned int, long int
			unsigned long long, long long, signed long long, long long unsigned int, long long int
			float
			double, long double
			void
		1：typedef定义的类：如typedef int int32, typedef struct A A
		2：unsigned int
		3：结构体（struct）
		4：function
		5: enum
		6: union
	*/
	int m_flag = -1;			// 标识
	bool isStruct() const { return m_flag == 3; }
	bool isEnum() const { return m_flag == 5; }
	bool isUnion() const { return m_flag == 6; }

	// 数组（只有struct，union内的成员变量才有）
	int m_arrayDim = 0;			// 数组维度（0：非数组、1：一维数组、2：二维数组）
	QString m_arraySizeStr;		// 数组大小(与","分割)（与m_arrayDim对应），m_arrayDim=3，则m_arraySize="3,4,5"（第一维：3；第二维：4；第三维：5）
	QList<int> m_arraySizeList;	// 数组大小列表（3,4,5）
		
	// 指针（只有struct，union内才有）
	int m_pointerDim = 0;		// 指针维度。0：非指针、1：一维指针、2:二维指针

	// 只有struct，union内的成员变量才有
	/* 
		bit 域
		unsigned int a : 1;
	*/
	int m_isBitField = 0;		// 是否是bit域（0：非；1：是）
	int m_startBitField = 0;	// 开始的bit 域
	int m_bitFieldSize = 0;		// bit 域大小
	
	// 只有struct，union内的成员变量才有
	// 是否是函数指针
	int m_isFun = 0;			// 是否是函数指针
	QString m_funPrototype;		// 函数原型

	// 只有enum才有, 在xml中，以逗号(,)分割
	QList<QString> m_enumLabelList;
	QList<QString> m_enumValueList;
	QString enumLabelListToString() const;
	void enumLabelListFromString(const QString &lableStr);
	QString enumValueListToString() const;
	void enumValueListFromString(const QString &valueStr);
	
	bool toArraySizeList();		// 由m_arraySizeStr->m_arraySizeList
	bool fromArraySizeList();	// 由m_arraySizeList->m_arraySizeStr

	QList<VarTypeInfo> m_childList;	// 根据flag，保存的子结构
};

// 递归生成QDomElement
QDomElement varTypeInfoToEle(QDomDocument &doc, const VarTypeInfo &typeInfo);
// 根据ele，递归生成VarTypeInfo
bool eleToVarTypeInfo(const QDomElement &ele, VarTypeInfo &typeInfo);


/*
	全局变量信息
		变量名称
		对应的变量类型
*/
class GVInfo
{
public:
	QList<VarNameInfo> m_gvNameInfoList;	// 全局变量名称列表
	QList<VarTypeInfo> m_varTypeInfoList;	// 类型名称列表
};

QDomElement gvInfoToEle(QDomDocument &doc, const GVInfo &gvInfo);
bool eleToGVInfo(const QDomElement &ele, GVInfo &gvInfo);

class GlobalVarInfoXMLManager {
public:
	GlobalVarInfoXMLManager() {}
	~GlobalVarInfoXMLManager() {}
	static bool parseFromXML(GVInfo &gvInfo, const QString &fullName);
	static bool saveToXML(const GVInfo &gvInfo, const QString &fullName);
};
