#pragma once

#include <QObject>
#include <QSet>
#include <QProcess>
#include <QByteArray>
#include <QProcessEnvironment>

#include "SITToolForward.h"
#include "SITToolTools.h"
#include "SymbolTableInfo.h"

/*
	调用readelf工具，提取全局变量信息
	返回结果：SymbolTableInfo

	{path}/readelf -s {path}/xx.elf
*/
class ReadElfTool : public QObject
{
	Q_OBJECT

public:	
	ReadElfTool(QObject *parent = nullptr);
	~ReadElfTool();
		
	void setReadelfPath(const QString &readElfPath) { m_readelfPath = readElfPath; }
	void setElfFilePath(const QString &elfFilePath) { m_elfFilePath = elfFilePath; }

	void start();
	SymbolTableInfo getSymbolTableInfo() { return m_symbolTableInfo; }

	/* S17：立即中止正在跑的 readelf（用户在解析途中关掉对话框）。
	   只杀进程，不清部分结果 —— 调用方会丢弃这次解析、不落盘。 */
	void abort();

signals:
	void signalProcFinished();

public slots:
	void slotProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
	void slotReadStandardError();

private:
	QProcess *mp_process;
	void initProcess();

	bool m_aborted = false;	// abort() 之后不再把半截输出当成解析结果

	SymbolTableInfo m_symbolTableInfo; // 存储的符号表信息
		
	QString m_elfFilePath;  // elf文件 路径
	QString m_readelfPath;	// readelf 路径
};
