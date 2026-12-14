#include "ReadElfTool.h"

ReadElfTool::ReadElfTool(QObject *parent)
	: QObject(parent)
{
	initProcess();
}

ReadElfTool::~ReadElfTool()
{

}

void ReadElfTool::start()
{
	m_aborted = false;
	QString cmd = m_readelfPath;

#if defined(Q_OS_WIN)
	QFileInfo fileInfo(cmd);

	// 设置环境变量
	{
		QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
		QString cmdPath = fileInfo.absolutePath();
		env.insert("PATH", QString("%1;%2").arg(cmdPath).arg(env.value("PATH")));
		mp_process->setProcessEnvironment(env);
	}
#endif
	
	/*
		-s 加 -W（S15 / Q-03）：
		readelf 默认按 80 列排版，**符号名会被截到 25 个字符**。
		截断后的名字丢给 gdb `ptype` 必然 "No symbol ... in current context"，
		这个变量就被静默丢掉了 —— 名字越长越容易丢（实测 CPU1_CL.elf 有 214 个
		OBJECT 符号的名字超过 25 字符）。-W 关掉列宽限制，名字原样输出。
	*/
	QList<QString> args;
	args << "-sW" << m_elfFilePath;
	
	mp_process->start(cmd, args);
}

void ReadElfTool::slotProcessFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
	/* abort() 会 kill 进程，kill 之后 finished() 照样会来 —— 这时读到的是半截输出，
	   拿它去解析符号表只会得到一堆 "Parse symbol item error"，所以直接返回、不发信号。 */
	if (m_aborted)
	{
		return;
	}

	// 解析符号表信息
	QString output = mp_process->readAll();
	m_symbolTableInfo.m_fullFileName = m_elfFilePath;
	m_symbolTableInfo.parseFromReadelfResult(output);

	emit signalProcFinished();
}

void ReadElfTool::abort()
{
	/* 只 kill，不发 signalProcFinished —— 中止是"这次解析作废"，不是"解析完成"。
	   QProcess::kill() 之后仍会异步发 finished()，所以 slotProcessFinished 里要先看 m_aborted。 */
	m_aborted = true;
	if (mp_process != nullptr && mp_process->state() != QProcess::NotRunning)
	{
		mp_process->kill();
	}
}

void ReadElfTool::slotReadStandardError()
{
	QString log = mp_process->readAllStandardError();
	Log::warn(log);
}

void ReadElfTool::initProcess()
{
	mp_process = new QProcess(this);
	connect(mp_process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, &ReadElfTool::slotProcessFinished);
	connect(mp_process, &QProcess::readyReadStandardError, this, &ReadElfTool::slotReadStandardError);
}
