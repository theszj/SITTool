#pragma once

#include <QObject>
#include <QSet>
#include <QMap>
#include <QProcess>
#include <QByteArray>
#include <QProcessEnvironment>

#include "SITToolForward.h"
#include "SITToolTools.h"
#include "GVAddressInfo.h"


/*
	使用gdb，获取变量地址
		p &g_a.g_c[3]
*/
class GdbExtractAddressTool : public QObject
{
	Q_OBJECT

public:	
	GdbExtractAddressTool(QObject *parent = nullptr);
	~GdbExtractAddressTool();
		
	void setGdbPath(const QString &gdbPath) { m_gdbPath = gdbPath; }
	void setElfFilePath(const QString &elfFilePath) { m_elfFilePath = elfFilePath; }
	void setGVNameList(const QList<QString> &gvNameList) { m_gvNameList = gvNameList; }

	void start();

	/* S17：立即中止（与另外两个工具保持同一套语义：kill 进程，结果作废） */
	void abort();

	GVAddressInfo getGVAddressInfo() { return m_gvAddressInfo; }

signals:
	void signalProcFinished();

public slots:
	void slotProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
	void slotReadStandardError();
	void slotReadStandardOutput();

private:
	QProcess *mp_process;
	void initProcess();

	bool m_aborted = false;			// abort() 之后不再发完成信号

	GVAddressInfo m_gvAddressInfo;	// 全局变量信息
	QMap<QString, GVAddressItem> m_gvNameAddressItemMap;	// key: 变量名称, value: 对于的GVAddressItem
	QList<QString> m_gvNameList;	// 需要获取地址的变量地址
	int m_curGVNameIndex = -1;		// 当前处理的全局变量索引
	QByteArray m_gdbRemainOutput;	// gdb 输出
		
	QString m_gdbPath;		// gdb 路径
	QString m_elfFilePath;	// elf 文件路径

};
