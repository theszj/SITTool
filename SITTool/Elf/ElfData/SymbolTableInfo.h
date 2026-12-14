#pragma once

#include <QString>
#include <QList>
#include <QFile>
#include <QDebug>
#include <QDateTime>

#include <QDomDocument>
#include <QDomElement>
#include <QDomText>

#include "SITToolForward.h"
#include "ElfSymbolFilter.h"

/*	
	符号项
	
Symbol table '.symtab' contains 97 entries:
	Num:    Value          Size Type    Bind   Vis      Ndx Name
	 0: 0000000000000000     0 NOTYPE  LOCAL  DEFAULT  UND	
	31: 0000000000000000     0 FILE    LOCAL  DEFAULT  ABS crtstuff.c
	32: 0000000000000570     0 FUNC    LOCAL  DEFAULT   14 deregister_tm_clones
	35: 0000000000201020     1 OBJECT  LOCAL  DEFAULT   24 completed.7698
	36: 0000000000200dc0     0 OBJECT  LOCAL  DEFAULT   20 __do_global_dtors_aux_fin
	51: 0000000000000800     2 FUNC    GLOBAL DEFAULT   14 __libc_csu_fini
	52: 0000000000201040     4 OBJECT  GLOBAL DEFAULT   24 g_float
	53: 0000000000000000     0 NOTYPE  WEAK   DEFAULT  UND _ITM_deregisterTMCloneTab
	54: 0000000000201000     0 NOTYPE  WEAK   DEFAULT   23 data_start	
*/
class SymbolItem
{
public:
	SymbolItem():
		m_number(-1), m_address(0), m_size(0)
	{}

	int m_number;	// 序号
	unsigned int m_address;	// 地址值
	int m_size;		// 大小

	// NOTYPE, SECTION, FILE, FUNC, OBJECT
	QString m_type;	// 类型
	bool isFunc() const { return m_type == QString("FUNC"); }
	bool isObject() const { return m_type == QString("OBJECT"); }

	// LOCAL, GLOBAL, WEAK, 
	QString m_bind;	// 
	bool isLocal() const { return m_bind == QString("LOCAL"); }
	bool isGlobal() const { return m_bind == QString("GLOBAL"); }
	
	// DEFAULT, HIDDEN, 
	QString m_vis;	//

	// 数字， ABS，UND
	QString m_ndx;	

	QString m_name;	// 名称
	
	bool isValid() const { return m_number >= 0; }

	/*
		解析一行数据
		28: 0000000000000000     0 SECTION LOCAL  DEFAULT   28
		44: 00000000000009cc     0 OBJECT  LOCAL  DEFAULT   18 __FRAME_END__
	*/
	bool fromString(const QString &line);
	QString toString() const;
};

/*
	整个符号表信息
*/
class SymbolTableInfo
{
public:
	QString m_fullFileName;	// 文件名称

	// 符号项列表
	QList<SymbolItem> m_symbolItemList;	

	/*
		获取"候选变量名"列表（S15 / Q-01·Q-03）

		口径见 ElfSymbolFilter.h：OBJECT + 有地址 + 有宽度 + 名字是 C 标识符 + 不重复。
		**GLOBAL 与 LOCAL 都收** —— 只要 GLOBAL 会把 `static int g_xxx;` 这类文件作用域变量
		整片漏掉（实测 CPU1_CL.elf：4178 个符号里 OBJECT 只有 518 个，其中 GLOBAL 90、
		LOCAL 104、WEAK 324；旧规则只拿到 90，gdb 再筛掉 8 个，最终只剩 82）。

		stat 非空时回填各分支计数（对话框顶部"符号 / 候选"两个数字就是它算的）。
	*/
	QList<QString> getGVNameList(ElfSymbolFilterStat *stat = nullptr) const;

	void clear();
	// 从readelf 结果中，解析符号表
	bool parseFromReadelfResult(const QString &result);
};

QDomElement symbolTableInfoToEle(QDomDocument &doc, const SymbolTableInfo &info);
bool eleToSymbolTableInfo(const QDomElement &ele, SymbolTableInfo &info);

/*
	XML管理器
*/
class SymbolTableInfoXMLManager {
public:
	SymbolTableInfoXMLManager() {}
	~SymbolTableInfoXMLManager() {}
	static bool parseFromXML(SymbolTableInfo &symbolTable, const QString &fullName);
	static bool saveToXML(const SymbolTableInfo &symbolTable, const QString &fullName);
};

