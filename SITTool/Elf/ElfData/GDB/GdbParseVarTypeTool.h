#pragma once

#include <QObject>
#include <QSet>
#include <QProcess>
#include <QByteArray>
#include <QProcessEnvironment>
#include <QMap>
#include <QByteArray>

#include "SITToolForward.h"
#include "SITToolTools.h"
#include "../GlobalVarInfo.h"
#include "../../../data/PrimitiveTypeTool.h"

/*
	类型临时信息
*/
class VarTypeTemp
{
public:
	QString m_typeName;

	VarTypeInfo m_varTypeInfo;
	bool m_isValid = false;
};


/*
	调用gdb，获取变量类型

	{path}/gdb {path}/xxx.elf
	ptype x1
	ptype x2

	注意：当结构体很大是，则出现
		value of type `C' requires 2482212 bytes, which is more than max-value-size
*/
class GdbParseVarTypeTool : public QObject
{
	Q_OBJECT

	enum GdbParseTypeStage {GPTSNone, GPTSGlobalVar, GPTSType, GPTSFinished};

public:	
	GdbParseVarTypeTool(QObject *parent = nullptr);
	~GdbParseVarTypeTool();
		
	void setGdbPath(const QString &gdbPath) { m_gdbPath = gdbPath; }
	void setElfFilePath(const QString &elfFilePath) { m_elfFilePath = elfFilePath; }
	void setGVNameList(const QList<QString> &gvNameList) { m_gvNameList = gvNameList; }

	void start();

	/* S17：立即中止（用户解析途中关对话框）。kill 掉 gdb，不再把剩余变量跑完 */
	void abort();

	GVInfo getGVInfo() { return m_gvInfo; }

	/* 本次解析的统计（S15 / Q-03）：候选 → 成功拿类型 → 失败
	   "候选"是 SymbolTableInfo 筛完的符号数；失败的是 gdb 说 No symbol / no debug info 的。
	   三者对不上时，看失败名单就能知道是"没有调试信息"还是"名字被截断"。 */
	int requestCount() const { return m_requestCount; }
	int parsedCount() const { return m_parsedCount; }
	int failedCount() const { return m_failedNameList.size(); }
	const QList<QString> &failedNameList() const { return m_failedNameList; }

signals:
	void signalProcFinished();

public slots:
	void slotProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
	void slotReadStandardError();
	void slotReadStandardOutput();

private:
	QProcess *mp_process;
	void initProcess();

	GdbParseTypeStage m_stage;		// 阶段
	GVInfo m_gvInfo;				// 存储全局变量信息

	QList<QString> m_gvNameList;	// 全局变量列表
	int m_curGVNameIndex = -1;		// 当前处理的全局变量索引
	QByteArray m_gdbRemainOutput;	// gdb 输出

	bool m_aborted = false;			// abort() 之后：不再发完成信号、不再写 ptype

	/* 统计（S15）：候选数、成功数、失败名单（名单不设上限，实际只在个位数） */
	int m_requestCount = 0;
	int m_parsedCount = 0;
	int m_skippedFuncCount = 0;
	QList<QString> m_failedNameList;

	/*
		存储全局变量名称及gdb输出结果(处理后的，去掉指针、数组、type、const、volatile、每一行首尾的空格)
		key: gvName, value: 类型数据（gdb 输出）
		为了处理struct(union)没有名称的结果
			struct A {
			int a;
			int b : 1;
			struct A *c;
			}

			struct {
			int a;
			int b : 1;
			struct A *c;
			}

			union B {
			int a;
			uint32 b;
			}

			union {
			int a;
			uint32 b;
			}

			enum E1 {
			E1_1,E1_2=3,E1_3
			}
			enum {
			E1_1,E1_2=3
			}

			void (*)(void)
			int
			unsigned long
			double
	*/
	QMap<QString, QString> m_gvNameTypeDataMap;
	QMap<QString, QString> m_gvNameTypeNameMap;			// key: gvName, value: type name
	QMap<QString, QString> m_typeNameTypeDataMap;		// key: type name; value: type data

	QSet<QString> m_structNoNameTypeDataSet;			// 没有struct name的类型数据
	QMap<QString, QString> m_structNoNameTypeDataTypeNameMap;	// key: structNoNameTypeData, value: typeName
	QSet<QString> m_unionNoNameTypeDataSet;				// 没有union name的类型数据
	QMap<QString, QString> m_unionNoNameTypeDataTypeNameMap;	// key: unionNoNameTypeData, value: typeName
	QSet<QString> m_enumNoNameTypeDataSet;				// 没有enum name的类型数据
	QMap<QString, QString> m_enumNoNameTypeDataTypeNameMap;	// key: enumNoNameTypeData, value: typeName
	
	// 有效地变量类型map。key: 类型名称, value: 变量类型信息
	QMap<QString, VarTypeInfo> m_validTypeNameTypeInfoMap;
	
	void clearDatas();

	/*
		处理m_gvNameTypeDataMap	
			根据变量名称，获取变量类型
			是否只有struct
			是否只有union
	*/
	void dealGVNameTypeDataMap();
	// 0：其他；3：struct；5：enum；6：union
	int parseTypeWithTypeData(const QString &typeData); // 根据类型数据，解析类型
	bool parseFieldTypeListWithTypeData(const QString &typeData, QList<QString> &fieldList);
	bool parseEnumLabelValueWithTypeData(const QString &typeData, QList<QString> &enumLabelList, QList<QString> &enumValueList);

	// 根据m_typeNameTypeDataMap，初始化m_needGDBTypeNameList
	void initNeedGDBTypeNameList();
	bool parseTypeDataWithGDBOutput(const QByteArray &gdbData, QString &typeData);

	QList<QString> m_needGDBTypeNameList;
	void predealNeedGDBTypeNameList();
	
	QSet<QString> m_errorTypeNameSet;
	void dealAllTypeData(); // 处理所有类型数据
	bool dealOtherTypeData(const QString &typeName, const QString &typeData); // 处理其他类型typeData（函数，原始类型）
	bool dealEnumTypeData(const QString &typeName, const QString &typeData); // 处理enum类型typeData
	bool dealStructUnionTypeData(QString &unknownFieldTypeName, int flag, const QString &typeName, const QString &typeData); // 处理struct(3), union(6)类型typeData
		
	void dealStructUnionNoNameTypeData(int flag); // 3: struct no name, 6: union no name
	void dealEnumNoNameTypeData();

	// 解析全局变量名称信息; type: 0(全局变量), 1(函数)
	bool parseGVNameInfo(const QString &gvName, const QByteArray &data, int &type, VarNameInfo &varNameInfo);

	
	void dealVarType(const QString &varType, const QByteArray &data);	
	bool parseVarTypeInfoWithStructUnionLine(const QString &line, const int nextStartBitField, VarTypeInfo &typeInfo);
	
	QString removeConstVolatile(const QString type);
		
	QString m_gdbPath;				// readelf 路径
	QString m_elfFilePath;			// elf文件 路径
};
