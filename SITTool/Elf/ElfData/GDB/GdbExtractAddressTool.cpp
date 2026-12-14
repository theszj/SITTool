#include "GdbExtractAddressTool.h"

GdbExtractAddressTool::GdbExtractAddressTool(QObject *parent)
	: QObject(parent)
{
	initProcess();
}

GdbExtractAddressTool::~GdbExtractAddressTool()
{

}

void GdbExtractAddressTool::start()
{
	m_aborted = false;
	QString cmd = m_gdbPath;
	m_curGVNameIndex = -1;
	m_gvNameAddressItemMap.clear();

#if defined(Q_OS_WIN)
	QFileInfo fileInfo(cmd);

	// 设置环境变量
	{
		QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
		env.insert("PATH", QString("%1;%2").arg(fileInfo.absolutePath()).arg(env.value("PATH")));
		mp_process->setProcessEnvironment(env);
	}
#endif
	
	QList<QString> args;
	args << m_elfFilePath;
	
	mp_process->start(cmd, args);
}

void GdbExtractAddressTool::abort()
{
	m_aborted = true;
	if (mp_process != nullptr && mp_process->state() != QProcess::NotRunning)
	{
		mp_process->kill();
	}
}

void GdbExtractAddressTool::slotProcessFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
	if (m_aborted)
	{
		return;		// abort() 的 kill 也会走到这里：半截地址表不能当结果
	}

	// 获取列表
	m_gvAddressInfo.m_gvAddressItemList = m_gvNameAddressItemMap.values();

	// 发送信号，处理完成
	emit signalProcFinished();
}

void GdbExtractAddressTool::slotReadStandardError()
{
	QString log = mp_process->readAllStandardError();
	Log::warn(log);
}

void GdbExtractAddressTool::slotReadStandardOutput()
{
	QByteArray data = mp_process->readAllStandardOutput();
	m_gdbRemainOutput.append(data);
	QString temp = QString(m_gdbRemainOutput).trimmed();

	if (temp.endsWith("(gdb)"))
	{
		// 解析gdb输出
		if (m_curGVNameIndex >= 0 && m_curGVNameIndex < m_gvNameList.size())
		{
			/*
				p &g_a
			$1 = (int *) 0x140003010 <g_a>
			(gdb)
			*/

			/*
				p &g_aa
			No symbol "g_aa" in current context.
			(gdb)
			*/

			QList<QString> splits = temp.split("\n", QString::SkipEmptyParts);
			QString varName = m_gvNameList[m_curGVNameIndex];
			QString varAddress;
			for (int i = 0; i < splits.size(); ++i)
			{
				QString t = splits[i].trimmed();
				if (t.startsWith("$"))
				{
					QList<QString> tSplits = t.split(" ", QString::SkipEmptyParts);
					for (int j = 0; j < tSplits.size(); ++j)
					{
						if (tSplits[j].trimmed().startsWith("0x"))
						{
							// 0x10000
							varAddress = tSplits[j].trimmed();							
						}
					}
				}
			}
			if (!varName.isEmpty() && !varAddress.isEmpty())
			{
				GVAddressItem item(varName, varAddress);
				m_gvNameAddressItemMap.insert(varName, item);
			}
		}

		m_gdbRemainOutput.clear();
		m_curGVNameIndex++;

		// 已经获取完，需要发送"quit"指令
		if (m_curGVNameIndex >= m_gvNameList.size())
		{
			QByteArray cmd = "quit\n";
			mp_process->write(cmd);
			return;
		}

		// 生成获取全局变量的指令
		QString gvName = m_gvNameList[m_curGVNameIndex];
		QString cmd = QString("p &(%1)\n").arg(gvName);
		mp_process->write(cmd.toLocal8Bit());
	}
}

void GdbExtractAddressTool::initProcess()
{
	mp_process = new QProcess(this);
	connect(mp_process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, &GdbExtractAddressTool::slotProcessFinished);
	connect(mp_process, &QProcess::readyReadStandardError, this, &GdbExtractAddressTool::slotReadStandardError);
	connect(mp_process, &QProcess::readyReadStandardOutput, this, &GdbExtractAddressTool::slotReadStandardOutput);
}
