#pragma once

#include <QObject>
#include <QSet>
#include <QProcess>
#include <QByteArray>
#include <QProcessEnvironment>
#include <QEventLoop>
#include <QMessageBox>

#include "SITToolForward.h"
#include "SITToolTools.h"
#include "ElfFileInfo.h"

#include "ReadElfTool.h"
#include "GDB/GdbParseVarTypeTool.h"
#include "GDB/GdbExtractAddressTool.h"

/*
	ElfParseTool
	Elf解析工具
		解析符号表
		解析全局变量类型信息
		提取变量地址
*/
class ElfParseTool : public QObject
{
	Q_OBJECT

public:
	// Readelf
	enum ReadelfStage {RSNone, RSDoing, RSFinished};
	// Parse var type
	enum GdbParseTypeStage {GPTSNone, GPTSDoing, GPTSFinished};
	// Extract var address
	enum GdbExtractAddressState {GEASNone, GEASDoing, GEASFinished};

	/* 解析失败的原因（S17：让对话框能把"为什么失败"写进状态列，而不是只 return false） */
	enum ElfParseErrorCode
	{
		EPE_None = 0,
		EPE_ElfMissing,			// ELF 文件不存在
		EPE_ReadelfMissing,		// configs/Setting/readelf.exe 不存在
		EPE_GdbMissing,			// configs/Setting/gdb.exe 不存在
		EPE_Cancelled			// 被 cancel() 中止
	};

	ElfParseTool(QObject *parent = nullptr);
	~ElfParseTool();

	// 解析elf文件信息：基本信息、符号表、全局变量信息、变量类型等
	bool parseElfInfo(const QString &elfFilePath);	
	ElfFileInfo getElfFileInfo() { return m_elfFileInfo; }

	/* S17：中止正在进行的解析（用户在解析途中关掉对话框时调用）。
	   语义：kill 掉当前子进程、立即退出等待循环、parseElfInfo 返回 false，
	   本次结果**作废不落盘**（磁盘上要么是旧的完整 XML，要么没有）。 */
	void cancel();

	bool isCancelled() const { return m_cancelled; }
	QString lastErrorText() const { return m_errorText; }
	ElfParseErrorCode lastErrorCode() const { return m_errorCode; }
	
	bool extractAddressInfo(const QString &elfFilePath, const QList<QString> &gvNameList);
	GVAddressInfo getGVAddressInfo() { return mp_gdbExtractAddressTool->getGVAddressInfo(); }
	
public slots:
	// readelf
	void slotReadElfFinished();

	// gdb var type
	void slotGdbParseVarTypeFinished();

	// gdb extract address
	void slotGdbExtractAddressFinished();
	
private:
	QEventLoop *mp_eventLoop;
	void initEventLoop();

	QString m_elfFilePath;	// elf文件全路径	

	// read elf
	ReadElfTool *mp_readelfTool;
	void initReadelfTool();
	bool parseSymbolTable(const QString &elfFilePath); // 解析符号表

	// Parse var type
	GdbParseVarTypeTool *mp_gdbParseVarTypeTool;
	void initGdbParseVarTypeTool();
	bool parseGdbParseVarType(const QString &elfFilePath, const QList<QString> &gvNameList);

	// gdb 提取变量地址
	GdbExtractAddressTool *mp_gdbExtractAddressTool;
	void initGdbExtractAddressTool();	

	ElfFileInfo m_elfFileInfo; // Elf文件信息

	bool m_cancelled = false;
	ElfParseErrorCode m_errorCode = EPE_None;
	QString m_errorText;
};
