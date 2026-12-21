#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>		// timeBeginPeriod / timeEndPeriod (winmm.lib)

#include "UMSim_Convert.h"
#include <QtWidgets/QApplication>

#include "UMSimConvertForward.h"
#include "UMSimConvertTools.h"
#include "TargetSim/TsSelfTest.h"
#include "TargetSim/TsSimConfig.h"

#include <QDir>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void createDirs() 
{
	ApplicationTools::createLogPath();
	createICDBasePath();
	createICDConvertPath();
	createDataPath();
}
int main(int argc, char *argv[])
{
	/* TS19e: runtime debug options (sitdbg core is permanent; --legacy-engine removed).
	   --same-thread       run debug task on instance thread instead of own thread
	   --debug-task-thread run debug task in its own thread (default, kept compatible)
	   --pre-delay-us=N    busy wait N us after pre, to create a late pre
	   NOTE: this file has no BOM, so every addition here stays ASCII. */
	ts::RunOptions ro;
	for (int i = 1; i < argc; ++i)
	{
		if (strcmp(argv[i], "--same-thread") == 0)
		{
			ro.debugTaskThread = false;
		}
		else if (strcmp(argv[i], "--debug-task-thread") == 0)
		{
			ro.debugTaskThread = true;
		}
		else if (strncmp(argv[i], "--pre-delay-us=", 15) == 0)
		{
			ro.preDelayUs = (uint32_t)strtoul(argv[i] + 15, NULL, 10);
		}
		else if (strcmp(argv[i], "--pre-delay-us") == 0 && i + 1 < argc)
		{
			ro.preDelayUs = (uint32_t)strtoul(argv[++i], NULL, 10);
		}
	}
	ts::setRunOptions(ro);

	// --selftest: protocol self-test only; no window, no network (TS02).
	for (int i = 1; i < argc; ++i)
	{
		if (strcmp(argv[i], "--selftest") == 0)
		{
			return ts::runProtocolSelfTest(true) == 0 ? 0 : 1;
		}
		if (strcmp(argv[i], "--selftest-config") == 0)
		{
			const QString path = QDir::current().absoluteFilePath(QString::fromLatin1("configs/TargetSim.xml"));
			QString report;
			const bool ok = ts::TsSimConfig::runSelfTest(path, report);
			printf("%s\n", report.toLocal8Bit().constData());
			return ok ? 0 : 1;
		}
	}

	// TargetSim: request 1 ms timer resolution for the 10 ms control cycle.
	// Without this, QTimer(1ms) is clamped to ~15.6 ms on Windows.
	timeBeginPeriod(1);

	QApplication a(argc, argv);

	system("CHCP 65001");  // ������̨����ĳ�UTF-8��Ĭ����936GBK��

	// ���õ�ǰ����Ŀ¼
	QDir::setCurrent(ApplicationTools::getCurrentAppDir());

	/*
	1: init log
	2: init setting
	3: init language
	*/

	// ��ʼ����־ϵͳ
	// ע�⣺��־�ļ�λ��exe���ڵ�Ŀ¼/config/log4cplus.properties
	Log::setDefaultLoggerName(QStringLiteral("UMSim_Convert"));
	Log::initLog4cplus();

	if (ro.debugTaskThread)
	{
		Log::warn(QString::fromLatin1("TS19e: debug task runs in its own thread (default)"));
	}
	else
	{
		Log::warn(QString::fromLatin1("TS19e: debug task runs in same-thread mode (--same-thread)"));
	}

	createDirs();

	// init GXAMBITUAVSim setting
	initUMSimConvertSetting();

	// init awesomefont
	// ��Դ����Ҫ�������ã�:/Resources/fonts/fontawesome-4.7.0.ttf
	// ref: https://github.com/gamecreature/QtAwesome
	initAwesomeFont();

	// init language
	initLanguage();

	Log::info(QString("info"));
	Log::warn(QString("debug"));

	UMSim_Convert w;
	w.show();

	const int exitCode = a.exec();

	timeEndPeriod(1);
	return exitCode;
}
