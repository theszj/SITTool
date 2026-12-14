#include "ElfParseTool.h"
//#include "../base/BaseMessageBox.h"
#include "../../data/DataManager.h"
#include "../../SITTool.h"

#include <QMessageBox.h>

ElfParseTool::ElfParseTool(QObject *parent)
	: QObject(parent)
{
	initEventLoop();
	initReadelfTool();
	initGdbParseVarTypeTool();

	initGdbExtractAddressTool();
}

ElfParseTool::~ElfParseTool()
{

}

bool ElfParseTool::parseElfInfo(const QString &elfFilePath)
{
	m_elfFilePath = elfFilePath;
	m_cancelled = false;
	m_errorCode = EPE_None;
	m_errorText.clear();
	m_elfFileInfo = ElfFileInfo();

	bool ok;

	/*
		检测
			elf文件是否存在
		解析elf基本信息
		解析elf符号表
		解析变量类型
	*/

	if (!QFile::exists(elfFilePath))
	{
		m_errorCode = EPE_ElfMissing;
		m_errorText = QString::fromLocal8Bit("ELF 文件不存在：%1").arg(elfFilePath);
		return false;
	}
	
	// 解析elf基本信息
	m_elfFileInfo.m_baseInfo.parseFromFile(m_elfFilePath);

	// 解析elf符号表
	ok = parseSymbolTable(m_elfFilePath);
	if (!ok)
	{
		/* parseSymbolTable 只在 readelf 不存在或进程起不来时返回 false */
		m_errorCode = EPE_ReadelfMissing;
		m_errorText = QString::fromLocal8Bit("找不到或无法启动 readelf（configs/Setting/readelf.exe）");
		return ok;
	}

	/* 等待解析完符号表、变量类型信息 */
	if (m_cancelled)
	{
		m_errorCode = EPE_Cancelled;
		m_errorText = QString::fromLocal8Bit("已中止");
		return false;
	}

	mp_eventLoop->exec();

	if (m_cancelled)
	{
		m_errorCode = EPE_Cancelled;
		m_errorText = QString::fromLocal8Bit("已中止（未落盘）");
		return false;
	}
	if (m_errorCode != EPE_None)
	{
		return false;
	}

	return true;
}

void ElfParseTool::cancel()
{
	m_cancelled = true;

	/* 三个子工具各自 kill 自己的 QProcess。
	   注意：kill 之后 finished() 还会来，但它们都用 m_aborted 挡掉了，不会发出"完成"信号。 */
	if (mp_readelfTool != nullptr)
	{
		mp_readelfTool->abort();
	}
	if (mp_gdbParseVarTypeTool != nullptr)
	{
		mp_gdbParseVarTypeTool->abort();
	}
	if (mp_gdbExtractAddressTool != nullptr)
	{
		mp_gdbExtractAddressTool->abort();
	}

	/* 把正在等的事件循环捅一下，让 parseElfInfo 立刻返回（否则要等子进程超时） */
	if (mp_eventLoop != nullptr && mp_eventLoop->isRunning())
	{
		mp_eventLoop->exit(0);
	}
}

bool ElfParseTool::extractAddressInfo(const QString &elfFilePath, const QList<QString> &gvNameList)
{
	bool ok;
		
	if (!QFile::exists(elfFilePath))
	{		
		return false;
	}

	QString cmd;
#if defined(Q_OS_WIN)
	cmd = QString("%1/%2/%3").arg(ApplicationTools::getConfigPath()).arg("Setting").arg("gdb.exe");

	// gdb.exe是否存在
	if (!QFile::exists(cmd))
	{
		//DataManager::getInstance()->mp_SITTool->disconnectSITToolFocus();
		QString title = QString::fromLocal8Bit("Gdb不存在");
		QString message = QString::fromLocal8Bit("Gdb不存在。 GdbNotFound：%1").arg(cmd);
		Log::warn(message);
		QMessageBox box(QMessageBox::Warning, title, message);
		box.exec();
		/*BaseMessageBox box(QMessageBox::Warning, title, message);
		box.exec();
		DataManager::getInstance()->mp_SITTool->connectSITToolFocus();*/
		return false;
	}
#else
	cmd = "gdb";
#endif

	mp_gdbExtractAddressTool->setGdbPath(cmd);
	mp_gdbExtractAddressTool->setElfFilePath(elfFilePath);
	mp_gdbExtractAddressTool->setGVNameList(gvNameList);
	mp_gdbExtractAddressTool->start();

	// 等待解析完成
	mp_eventLoop->exec();

	return true;
}

void ElfParseTool::slotReadElfFinished()
{
	bool ok;
	/*
		readelf解析完成
		解析变量类型信息
	*/
	if (m_cancelled)
	{
		mp_eventLoop->exit(0);
		return;
	}

	m_elfFileInfo.m_symbolTableInfo = mp_readelfTool->getSymbolTableInfo();

	// 解析变量类型信息
	/* S15：顺手把筛选统计打进日志 —— "符号 4178 → 候选 82"这一步过去是黑盒，
	   出问题只能靠猜。数字与 ElfSymbolFilter 的分支一一对应。 */
	ElfSymbolFilterStat symbolStat;
	QList<QString> gvNameList = m_elfFileInfo.m_symbolTableInfo.getGVNameList(&symbolStat);

	Log::info(QString::fromLocal8Bit(
		"ELF 符号筛选：条目 %1，候选变量 %2（跳过 非OBJECT %3 / 未落段 %4 / 宽度0 %5 / "
		"C++mangled %6 / 版本后缀 %7 / 带点 %8 / 工具链 %9 / 同名 %10）")
		.arg(symbolStat.total).arg(symbolStat.keep)
		.arg(symbolStat.notObject).arg(symbolStat.undefined).arg(symbolStat.zeroSize)
		.arg(symbolStat.cxxMangled).arg(symbolStat.versioned).arg(symbolStat.dottedName)
		.arg(symbolStat.toolchain).arg(symbolStat.duplicate));

	QString elfFile = m_elfFilePath;
	ok = parseGdbParseVarType(elfFile, gvNameList);

	/* gdb 起不来时（configs/Setting/gdb.exe 缺失）必须在这里退出等待循环：
	   否则信号永远不会来，parseElfInfo 里的 mp_eventLoop->exec() 会一直挂着 ——
	   这是原来就有的死等隐患，S17 一并修掉。 */
	if (!ok)
	{
		m_errorCode = EPE_GdbMissing;
		m_errorText = QString::fromLocal8Bit("找不到或无法启动 gdb（configs/Setting/gdb.exe）");
		mp_eventLoop->exit(0);
	}
}

void ElfParseTool::slotGdbParseVarTypeFinished()
{
	/*
		gdb 解析变量类型完成
	*/
	m_elfFileInfo.m_gvInfo = mp_gdbParseVarTypeTool->getGVInfo();

	// 退出循环
	mp_eventLoop->exit(0);
}

void ElfParseTool::slotGdbExtractAddressFinished()
{
	// 退出循环
	mp_eventLoop->exit(0);
}

void ElfParseTool::initEventLoop()
{
	mp_eventLoop = new QEventLoop(this);
}

void ElfParseTool::initReadelfTool()
{
	mp_readelfTool = new ReadElfTool(this);
	connect(mp_readelfTool, &ReadElfTool::signalProcFinished, this, &ElfParseTool::slotReadElfFinished);
}

bool ElfParseTool::parseSymbolTable(const QString &elfFilePath)
{
	/*
		获取readelf文件路径
	*/

	QString cmd;
#if defined(Q_OS_WIN)
	cmd = QString("%1/%2/%3").arg(ApplicationTools::getConfigPath()).arg("Setting").arg("readelf.exe");

	// readelf.exe是否存在
	if (!QFile::exists(cmd))
	{
		//DataManager::getInstance()->mp_SITTool->disconnectSITToolFocus();
		QString title = QString::fromLocal8Bit("Readelf不存在");
		QString message = QString::fromLocal8Bit("Readelf不存在。 Readelf NotFound：%1").arg(cmd);
		Log::warn(message);
		QMessageBox box(QMessageBox::Warning, title, message);
		box.exec();
		//BaseMessageBox box(QMessageBox::Warning, title, message);
		//box.exec();
		//DataManager::getInstance()->mp_SITTool->connectSITToolFocus();
		return false;
	}
#else
	cmd = "readelf";
#endif
	mp_readelfTool->setReadelfPath(cmd);
	mp_readelfTool->setElfFilePath(elfFilePath);
	mp_readelfTool->start();
	return true;
}

void ElfParseTool::initGdbParseVarTypeTool()
{
	mp_gdbParseVarTypeTool = new GdbParseVarTypeTool(this);
	connect(mp_gdbParseVarTypeTool, &GdbParseVarTypeTool::signalProcFinished, this, &ElfParseTool::slotGdbParseVarTypeFinished);
}

bool ElfParseTool::parseGdbParseVarType(const QString &elfFilePath, const QList<QString> &gvNameList)
{
	/*
		获取gdb路径
	*/

	QString cmd;
#if defined(Q_OS_WIN)
	cmd = QString("%1/%2/%3").arg(ApplicationTools::getConfigPath()).arg("Setting").arg("gdb.exe");

	// gdb.exe是否存在
	if (!QFile::exists(cmd))
	{
		//DataManager::getInstance()->mp_SITTool->disconnectSITToolFocus();
		QString title = QString::fromLocal8Bit("Gdb不存在");
		QString message = QString::fromLocal8Bit("Gdb不存在。Gdb NotFound：%1").arg(cmd);
		Log::warn(message);
		QMessageBox box(QMessageBox::Warning, title, message);
		box.exec();
		//DataManager::getInstance()->mp_SITTool->connectSITToolFocus();
		return false;
	}
#else
	cmd = "gdb";
#endif
	mp_gdbParseVarTypeTool->setGdbPath(cmd);
	mp_gdbParseVarTypeTool->setElfFilePath(elfFilePath);
	mp_gdbParseVarTypeTool->setGVNameList(gvNameList);
	mp_gdbParseVarTypeTool->start();
	return true;
}

void ElfParseTool::initGdbExtractAddressTool()
{
	mp_gdbExtractAddressTool = new GdbExtractAddressTool(this);
	connect(mp_gdbExtractAddressTool, &GdbExtractAddressTool::signalProcFinished, this, &ElfParseTool::slotGdbExtractAddressFinished);
}
