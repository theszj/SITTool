#pragma once

#include <QString>
#include <QList>
#include <QFile>
#include <QDebug>
#include <QDateTime>
#include <QFileInfo>

#include <QDomDocument>
#include <QDomElement>
#include <QDomText>
#include "../../SITToolForward.h"
#include "SymbolTableInfo.h"
#include "GlobalVarInfo.h"


/*
	解析产物（configs/ElfFile/ParseXML/*.xml）的格式版本（S15）

	为什么要版本号：
	  ElfFileChoiceUI 判断缓存是否可用，原来只比"ELF 修改时间 + 路径"。解析规则一改
	  （比如这次的 readelf -sW、符号筛选放宽），旧缓存的时间戳照样对得上，于是永远
	  不会重建 —— 界面继续显示旧的 82 个变量，改代码等于没改。

	  规则每变一次就 +1；打开 ELF 对话框时版本不符即视为过期，删缓存重建。
	  2 = S15：readelf -sW（不截断名字）+ 候选含 LOCAL static + 分支计数
	  1 / 0 = S15 之前（没有该属性）
*/
const int CurrentElfParseVersion = 2;

/*
	Elf文件基本信息
		文件名称、文件path、文件大小、创建时间、修改时间
*/
class ElfFileBaseInfo
{
public:
	ElfFileBaseInfo() {}
	ElfFileBaseInfo(const QString &fileName, const QString &filePath, qint64 fileSize, 
		const QDateTime &createTime, const QDateTime &modifiedTime)
		: m_fileName(fileName), m_filePath(filePath), m_fileSize(fileSize), m_createTime(createTime), m_modifiedTime(modifiedTime)
	{}
	
	QString m_fileName;	// 文件名称
	QString m_filePath;	// 文件path
	qint64 m_fileSize;	// 文件大小

	// yyyy-MM-dd hh:mm:ss
	QDateTime m_createTime;		// 创建时间
	QDateTime m_modifiedTime;	// 修改时间

	int m_parserVersion = 0;	// 解析规则版本（见 CurrentElfParseVersion）；旧缓存读出来是 0

	void parseFromFile(const QString &filePath);
};

QDomElement baseInfoToEle(QDomDocument &doc, const ElfFileBaseInfo &baseInfo);
bool eleToBaseInfo(const QDomElement &ele, ElfFileBaseInfo &baseInfo);

/*
	Elf文件信息
		Elf文件基本信息
			文件名称、文件path、文件大小、创建时间、修改时间
		符号表信息
		全局变量信息
*/
class ElfFileInfo
{
public:
	QString m_cpu;	// Cpu分类
	int m_partitionId;	// 分区号(A,B,C:1,2,3,4,5; D:0)

	ElfFileBaseInfo m_baseInfo;	// 基本信息
	SymbolTableInfo m_symbolTableInfo;	// 符号表信息
	GVInfo m_gvInfo;			// 全局变量信息

	// 获取ElfFile（xxx.elf->xxx）
	const QString getElfFile() const;
};

// 根据通道，获取分区号。A, B, C, D
QList<QString> getPartitionIdStrList(const QString &channel);

class ElfFileInfoXMLManager {
public:
	ElfFileInfoXMLManager() {}
	~ElfFileInfoXMLManager() {}
	static bool parseFromXML(ElfFileInfo &fileInfo, const QString &fullName);
	static bool saveToXML(const ElfFileInfo &fileInfo, const QString &fullName);
};

/*
	解析产物（ParseXML/*.xml）的"抬头信息" —— 只读最前面那个 BaseInfo 元素，
	用流式解析，不建整棵 DOM（一份 CL.xml 有 600 KB、4178 个 SymbolItem，
	为了填一个状态列去全文解析不值当）。

	用途：ELF 对话框中"未解析 / 已解析 / 待重建"状态判定（S17 后续）。
*/
struct ElfXmlHeadInfo
{
	bool ok = false;				// 文件存在且能读出 BaseInfo
	int parserVersion = -1;			// 没有该属性 = -1（S15 之前的产物）
	QString modifiedTime;			// BaseInfo@modifiedtime（解析时 ELF 的修改时间）
	QString filePath;				// BaseInfo 文本（解析时 ELF 的绝对路径）
};

ElfXmlHeadInfo readElfXmlHead(const QString &xmlPath);

